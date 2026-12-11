"""动作层：把“前进 50 厘米”“右转 90 度”“去 (100, 50)”翻译成小车接口调用，并盯着执行结果。

按小车能力（/api/info）自动选择实现：
  - 有码盘：交给固件闭环（/api/move、/api/turn），距离和角度按轮子实际转数算，误差几个百分点；
  - 没有码盘：按“标定速度 × 时间”估算，发限时的 /api/drive 指令，需要先跑一次 `wyvern-ai calibrate`。

无论哪种方式，执行期间每 100ms 读一次状态（闭环模式下这同时是给固件续期），所以：
  - 网关崩溃或断网时，小车最多再走 1~1.5 秒就自己停下；
  - 前方出现障碍被固件拦截时，这里能立即发现并结束动作。

坐标约定与固件里程计一致：开机（或复位）位置为原点，车头朝 +y，x 向右，heading 为顺时针角度。
"""

from __future__ import annotations

import json
import math
import threading
from dataclasses import asdict, dataclass, field
from pathlib import Path

from .car import Car, CarError, CarInfo, CarStatus, Clock, RealClock, Unsupported

CHUNK_MS = 1000        # 计时模式下每次发给小车的最长时长：网关失联时的最大滑行时间
POLL_S = 0.1           # 重发/检查间隔
ARRIVE_CM = 3.0        # go_to 认为已到达的距离
ALIGN_DEG = 3.0        # go_to 小于这个角度差就不先转向


class CalibrationError(ValueError):
    """标定值不合法（文件损坏、手改错了、量出来是 0）。"""


def _positive(name: str, v: object, hi: float) -> float:
    if isinstance(v, bool) or not isinstance(v, int | float) or not math.isfinite(v) or not 0 < v <= hi:
        raise CalibrationError(f"{name} 应为 0..{hi:g} 之间的正数，现在是 {v!r}")
    return float(v)


@dataclass
class Calibration:
    """在 speed 档位下实测的直线速度和原地转向角速度。"""

    speed: int = 60
    cm_per_s: float = 30.0
    deg_per_s: float = 120.0

    def __post_init__(self) -> None:
        # 这些值是除数，也决定车实际走多远：0、负数、NaN 都会让“前进 50cm”变成别的动作
        speed = _positive("speed", self.speed, 100)
        if speed != int(speed):
            raise CalibrationError(f"speed 应为 1..100 的整数，现在是 {self.speed!r}")
        self.speed = int(speed)
        self.cm_per_s = _positive("cm_per_s", self.cm_per_s, 1000)
        self.deg_per_s = _positive("deg_per_s", self.deg_per_s, 7200)

    @classmethod
    def load(cls, path: Path) -> Calibration:
        if not path.exists():
            return cls()
        try:
            data = json.loads(path.read_text(encoding="utf-8"))
            if not isinstance(data, dict):
                raise CalibrationError("内容应为 JSON 对象")
            return cls(**{k: data[k] for k in ("speed", "cm_per_s", "deg_per_s") if k in data})
        except (OSError, ValueError) as e:      # 含 JSONDecodeError、UnicodeDecodeError、CalibrationError
            raise CalibrationError(
                f"标定文件 {path} 无效：{e}。请重新运行 wyvern-ai calibrate，或删掉这个文件改用默认值"
            ) from e

    def save(self, path: Path) -> None:
        """先写临时文件再替换，中途断电或 Ctrl+C 不会留下半个文件。"""
        tmp = path.with_name(path.name + ".tmp")
        tmp.write_text(json.dumps(asdict(self), ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        tmp.replace(path)


@dataclass
class MotionResult:
    ok: bool
    reason: str            # done / blocked / aborted / lost / timeout / stalled / cancelled / error
    elapsed_ms: int
    status: CarStatus | None = None
    detail: str = ""
    extra: dict = field(default_factory=dict)

    def to_dict(self) -> dict:
        out = {"ok": self.ok, "result": self.reason, "elapsed_ms": self.elapsed_ms, **self.extra}
        if self.status:
            out["car"] = self.status.to_dict()
        if self.detail:
            out["detail"] = self.detail
        return out


# 固件闭环动作的结束状态 → (结果, 给模型看的说明)
_GOAL_RESULTS = {
    "done": ("done", ""),
    "blocked": ("blocked", "前方有障碍，已停车"),
    "timeout": ("timeout", "超时没完成，可能打滑或被卡住"),
    "stalled": ("stalled", "轮子转不动，可能被卡住了"),
    "cancel": ("cancelled", "动作被取消（有人用手机接管，或网关续期中断）"),
}
_LINE_RESULTS = {
    "done": ("done", ""),
    "lost": ("lost", "找不到线了，已停车"),
    "cancel": ("cancelled", "循迹被取消（有人用手机接管，或网关续期中断）"),
}


def _wrap180(deg: float) -> float:
    return (deg + 180.0) % 360.0 - 180.0


class Motion:
    def __init__(self, car: Car, calib: Calibration | None = None, clock: Clock | None = None):
        self.car = car
        self.calib = calib or Calibration()
        self.clock = clock or RealClock()
        # 急停：网页“停车”按钮或 Ctrl+C 置位。置位后本轮所有动作都不再执行，
        # 直到下一句用户指令开始时由 Toolbox.new_turn() 清除。
        self.abort = threading.Event()
        self._info: CarInfo | None = None
        # 没有码盘时按指令推算的位置（x, y, heading）；用了 drive 这类无法推算的动作后标记为不可靠
        self._dr = [0.0, 0.0, 0.0]
        self._dr_reliable = True
        # 位置校正（navigation.py 用扫描和地图比对得出）：里程计/推算坐标 → 地图坐标，
        # 先绕原点顺时针转 _fix[2] 度，再平移 (_fix[0], _fix[1])
        self._fix = (0.0, 0.0, 0.0)

    # ------------------------------------------------------------------ 能力
    @property
    def info(self) -> CarInfo:
        """小车能力。连不上时先按最保守的默认值，不缓存，下次再试。"""
        if self._info is None:
            try:
                self._info = self.car.info()
            except (CarError, AttributeError):
                return CarInfo()
        return self._info

    @property
    def closed_loop(self) -> bool:
        return self.info.has("encoders")

    # ------------------------------------------------------------------ 高层动作
    def move(self, distance_cm: float, speed: int | None = None) -> MotionResult:
        """直行，正数前进、负数后退。"""
        speed = speed or self.calib.speed
        if self.closed_loop:
            r = self._goal(lambda: self.car.move(distance_cm, speed), self.firmware_timeout_s(abs(distance_cm), 5.0))
            r.extra["moved_cm"] = round(distance_cm * r.extra.pop("progress", 1.0), 1)
            return r
        ms = round(abs(distance_cm) / self._cm_per_s(speed) * 1000)
        r = self.run(0, 100 if distance_cm >= 0 else -100, speed, ms, track=False)
        moved = distance_cm * min(1.0, r.elapsed_ms / ms) if ms else 0.0
        self._dead_reckon(moved, 0.0)
        r.extra["moved_cm"] = round(moved, 1)
        return r

    def turn(self, degrees: float, speed: int | None = None) -> MotionResult:
        """原地转向，正数右转（顺时针）、负数左转。"""
        speed = speed or self.calib.speed
        if self.closed_loop:
            r = self._goal(lambda: self.car.turn(degrees, speed), self.firmware_timeout_s(abs(degrees), 25.0))
            r.extra["turned_deg"] = round(degrees * r.extra.pop("progress", 1.0), 1)
            return r
        ms = round(abs(degrees) / self._deg_per_s(speed) * 1000)
        r = self.run(100 if degrees >= 0 else -100, 0, speed, ms, track=False)
        turned = degrees * min(1.0, r.elapsed_ms / ms) if ms else 0.0
        self._dead_reckon(0.0, turned)
        r.extra["turned_deg"] = round(turned, 1)
        return r

    def go_to(self, x: float, y: float, speed: int | None = None) -> MotionResult:
        """先转向目标点再直行过去。坐标单位 cm，见模块说明。"""
        px, py, ph = self.pose()["xyh"]
        dx, dy = x - px, y - py
        dist = math.hypot(dx, dy)
        if dist < ARRIVE_CM:
            return MotionResult(True, "done", 0, extra={"distance_cm": round(dist, 1)})
        delta = _wrap180(math.degrees(math.atan2(dx, dy)) - ph)
        t0 = self.clock.now()
        if abs(delta) > ALIGN_DEG:
            r = self.turn(delta, speed)
            if not r.ok:
                return r
        r = self.move(dist, speed)
        r.elapsed_ms = self._ms(t0)
        r.extra.update({"turned_deg": round(delta, 1), "planned_cm": round(dist, 1)})
        return r

    def follow_line(self, seconds: float, speed: int | None = None) -> MotionResult:
        """沿地上的黑线走 seconds 秒，丢线、被拦截或被急停时提前结束。"""
        if not self.info.has("line"):
            raise Unsupported("小车没有装循迹传感器")
        speed = speed or 40
        ms = round(seconds * 1000)
        t0 = self.clock.now()
        try:
            st = self.car.line(speed, ms)
            while True:
                elapsed = self._ms(t0)
                if self.abort.is_set():
                    return MotionResult(False, "aborted", elapsed, self.car.stop(), "已被手动停车")
                if st.line_state and st.line_state != "run":
                    break
                if st.blocked:
                    return MotionResult(False, "blocked", elapsed, self.car.stop(), "前方有障碍，已停车")
                if elapsed > ms + 2000:
                    return MotionResult(False, "timeout", elapsed, self.car.stop(), "小车没有按时结束循迹，已停车")
                self.clock.sleep(POLL_S)
                st = self.car.status()
        except CarError as e:
            return self._error(t0, e)
        self._dr_reliable = False
        reason, detail = _LINE_RESULTS.get(st.line_state, ("error", f"未知状态 {st.line_state}"))
        return MotionResult(reason == "done", reason, self._ms(t0), st, detail)

    def scan(self, start: int = -60, end: int = 60, step: int = 20) -> MotionResult:
        """舵机带着超声波从 start 扫到 end（度，右为正），返回每个角度的距离。车保持不动。"""
        info = self.info
        if not (info.has("servo") and info.has("ultrasonic")):
            raise Unsupported("小车没有装舵机或超声波")
        t0 = self.clock.now()
        n = abs(end - start) // max(5, abs(step)) + 1
        deadline = t0 + 2.0 + n * 0.5
        try:
            self.car.scan(start, end, step)
            while True:
                if self.abort.is_set():
                    return MotionResult(False, "aborted", self._ms(t0), self.car.stop(), "已被手动停车")
                busy, pts = self.car.scan_result()
                if not busy:
                    break
                if self.clock.now() > deadline:
                    return MotionResult(False, "timeout", self._ms(t0), self.car.stop(), "扫描没有按时完成")
                self.clock.sleep(POLL_S)
        except CarError as e:
            return self._error(t0, e)
        points = [{"angle": a, "distance_cm": None if d is None else round(d, 1)} for a, d in pts]
        extra: dict = {"points": points}
        if points:
            far = 9999.0
            best = max(points, key=lambda p: far if p["distance_cm"] is None else p["distance_cm"])
            extra["most_open_angle"] = best["angle"]
            extra["open_angles"] = [p["angle"] for p in points if p["distance_cm"] is None or p["distance_cm"] > 100]
        return MotionResult(True, "done", self._ms(t0), extra=extra)

    def _to_map(self, x: float, y: float, h: float) -> tuple[float, float, float]:
        dx, dy, dh = self._fix
        if not (dx or dy or dh):
            return (x, y, h)
        c, s = math.cos(math.radians(dh)), math.sin(math.radians(dh))
        return (round(x * c + y * s + dx, 2), round(y * c - x * s + dy, 2), round((h + dh) % 360.0, 2))

    def correct_pose(self, dx: float, dy: float, dh: float, pivot: tuple[float, float]) -> None:
        """在当前位置估计上叠加一次校正：绕 pivot 顺时针转 dh 度，再平移 (dx, dy)。"""
        tx, ty, th = self._fix
        px, py = pivot
        c, s = math.cos(math.radians(dh)), math.sin(math.radians(dh))
        rx, ry = tx - px, ty - py
        self._fix = (rx * c + ry * s + px + dx, ry * c - rx * s + py + dy, (th + dh) % 360.0)

    @property
    def pose_fix(self) -> tuple[float, float, float]:
        """累计的位置校正 (dx, dy, 转角°)，reset_pose 后归零。"""
        return self._fix

    def pose(self) -> dict:
        """当前位置估计：有码盘用固件里程计，否则用按指令推算的值；再叠加地图比对得出的校正。"""
        st = None
        if self.closed_loop:
            try:
                st = self.car.status()
            except CarError:
                st = None
        if st and st.odometry:
            return {"xyh": self._to_map(*st.odometry), "source": "odometry", "reliable": True}
        return {"xyh": self._to_map(*self._dr), "source": "estimate", "reliable": self._dr_reliable}

    def reset_pose(self) -> None:
        """把当前位置设为原点、当前朝向设为 0°。"""
        self._fix = (0.0, 0.0, 0.0)
        if self.closed_loop:
            self.car.reset_pose()
        self._dr = [0.0, 0.0, 0.0]
        self._dr_reliable = True

    def mark_pose_unreliable(self) -> None:
        """外部（如网页手动驾驶）直接控制过小车：没有码盘时推算位置作废。"""
        if not self.closed_loop:
            self._dr_reliable = False

    def emergency_stop(self) -> CarStatus:
        """用户急停：立即停车，并取消本轮剩余动作。"""
        self.abort.set()
        return self.car.stop()

    def wait(self, seconds: float) -> bool:
        """停车等待；被急停打断返回 False。"""
        end = self.clock.now() + seconds
        while self.clock.now() < end:
            if self.abort.is_set():
                return False
            self.clock.sleep(min(POLL_S, end - self.clock.now()))
        return True

    # ------------------------------------------------------------------ 估算
    @staticmethod
    def firmware_timeout_s(amount: float, slowest: float) -> float:
        """固件给闭环动作定的超时（与 SmartCar.ino handleApiMove / handleApiTurn 一致）。"""
        return min(60.0, 2.0 + amount / slowest)

    def _cm_per_s(self, speed: int) -> float:
        return max(1.0, self.calib.cm_per_s * speed / self.calib.speed)

    def _deg_per_s(self, speed: int) -> float:
        return max(1.0, self.calib.deg_per_s * speed / self.calib.speed)

    def estimate_s(self, kind: str, amount: float, speed: int | None = None) -> float:
        """动作大约要多少秒，用于每轮的行驶时间上限。"""
        speed = speed or self.calib.speed
        if kind == "move":
            return abs(amount) / self._cm_per_s(speed)
        if kind == "turn":
            return abs(amount) / self._deg_per_s(speed)
        return float(amount)

    def _dead_reckon(self, moved_cm: float, turned_deg: float) -> None:
        x, y, h = self._dr
        h = (h + turned_deg) % 360.0
        x += moved_cm * math.sin(math.radians(h))
        y += moved_cm * math.cos(math.radians(h))
        self._dr = [round(x, 2), round(y, 2), round(h, 2)]

    # ------------------------------------------------------------------ 底层
    def _ms(self, t0: float) -> int:
        return round((self.clock.now() - t0) * 1000)

    def _error(self, t0: float, e: Exception, status: CarStatus | None = None) -> MotionResult:
        try:
            self.car.stop()
        except CarError:
            pass
        return MotionResult(False, "error", self._ms(t0), status, str(e))

    def _goal(self, start, timeout_s: float) -> MotionResult:
        """启动固件闭环动作，持续读状态（续期）直到结束。"""
        t0 = self.clock.now()
        st: CarStatus | None = None
        try:
            st = start()
            while True:
                if self.abort.is_set():
                    return MotionResult(False, "aborted", self._ms(t0), self.car.stop(), "已被手动停车")
                if st.goal is None or st.goal.state != "run":
                    break
                if self.clock.now() - t0 > timeout_s + 2.0:
                    return MotionResult(False, "timeout", self._ms(t0), self.car.stop(), "小车没有按时完成动作，已停车")
                self.clock.sleep(POLL_S)
                st = self.car.status()
        except CarError as e:
            return self._error(t0, e, st)
        state = st.goal.state if st.goal else "done"
        reason, detail = _GOAL_RESULTS.get(state, ("error", f"未知状态 {state}"))
        progress = st.goal.progress if st.goal else 1.0
        return MotionResult(reason == "done", reason, self._ms(t0), st, detail, {"progress": progress})

    def run(self, x: int, y: int, speed: int, total_ms: int, track: bool = True) -> MotionResult:
        """按摇杆量 (x, y) 和速度档走 total_ms 毫秒（计时模式，不需要码盘）。"""
        if track and (x or y):
            self._dr_reliable = False     # 任意摇杆量推算不准，位置估计作废
        start = self.clock.now()
        forward = (y + x) + (y - x) > 0
        status: CarStatus | None = None
        try:
            while True:
                elapsed = self._ms(start)
                left = total_ms - elapsed
                if self.abort.is_set():
                    return MotionResult(False, "aborted", elapsed, self.car.stop(), "已被手动停车")
                if left <= 0:
                    break
                status = self.car.drive(x, y, speed, min(left, CHUNK_MS))
                if self.abort.is_set():
                    # 急停可能发生在这次请求途中：drive 有可能比停车指令晚到小车，必须再停一次
                    return MotionResult(False, "aborted", self._ms(start), self.car.stop(), "已被手动停车")
                if forward and status.blocked:
                    status = self.car.stop()
                    return MotionResult(False, "blocked", elapsed, status, "前方有障碍，已停车")
                self.clock.sleep(min(POLL_S, left / 1000))
            status = self.car.stop()
            return MotionResult(True, "done", total_ms, status)
        except CarError as e:
            return self._error(start, e, status)
