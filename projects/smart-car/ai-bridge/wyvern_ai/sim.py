"""差速小车模拟器：不接硬件也能跑网关、测试和 AI 指令。

行为对齐固件（SmartCar.ino）：
  - 手动指令按 ms 过期停车；摇杆混控、避障拦截用 firmware_logic 里与固件逐行对应的实现
  - 闭环动作（move/turn）、循迹、扫描都需要调用方持续读状态续期，超时取消
  - 前方距离小于 obstacle_cm 时禁止净前进；电量过低拒绝行驶
  - 超声波沿车头方向测到最近墙面，量程 400cm

坐标：起点 (0, 0)，车头朝 +y；heading 为相对 +y 的顺时针角度（度）。
默认世界：3m × 3m 的房间，地上有一圈 80cm × 100cm 的黑线，车起步时正好压在线的右边上。
其他场景（客厅、迷宫、自定义 JSON）见 world.py，用 SimCar(world=...) 加载。
"""

from __future__ import annotations

import math
import threading
from dataclasses import dataclass, field

from . import firmware_logic as fw
from .car import CarInfo, CarStatus, Clock, Goal, RealClock, Unsupported
from .world import World, default_line

Segment = tuple[float, float, float, float]
Point = tuple[float, float]

# 以下常量与固件 config.h 一致，tests/test_firmware_parity.py 会逐项比对
MAX_DUTY = 200
MIN_DUTY = 60
JOY_DEADZONE = 8
LINE_LOST_MS = 1500
BAT_LOW_V = 6.8
BAT_CRITICAL_V = 6.4
SERVO_SETTLE_MS = 150
WHEEL_DIAMETER_MM = 65.0
TRACK_WIDTH_MM = 130.0
ENC_TICKS_PER_REV = 40


def room(width: float = 300.0, depth: float = 300.0) -> list[Segment]:
    """以小车起点为中心的矩形房间，四面墙。单位 cm。"""
    w, d = width / 2, depth / 2
    return [(-w, -d, w, -d), (w, -d, w, d), (w, d, -w, d), (-w, d, -w, -d)]


def _ray_hit(px: float, py: float, hx: float, hy: float, seg: Segment) -> float | None:
    x1, y1, x2, y2 = seg
    ex, ey = x2 - x1, y2 - y1
    den = hx * ey - hy * ex
    if abs(den) < 1e-9:
        return None
    t = ((x1 - px) * ey - (y1 - py) * ex) / den
    u = ((x1 - px) * hy - (y1 - py) * hx) / den
    return t if t >= 0 and 0 <= u <= 1 else None


def _dist_to_segment(px: float, py: float, a: Point, b: Point) -> float:
    ax, ay = a
    bx, by = b
    dx, dy = bx - ax, by - ay
    L2 = dx * dx + dy * dy
    t = 0.0 if L2 == 0 else max(0.0, min(1.0, ((px - ax) * dx + (py - ay) * dy) / L2))
    return math.hypot(px - (ax + t * dx), py - (ay + t * dy))


@dataclass
class SimCar:
    clock: Clock = field(default_factory=RealClock)
    walls: list[Segment] = field(default_factory=room)
    line_path: list[Point] = field(default_factory=default_line)
    # 给了场景（world.py）就用场景里的墙、家具、物体和黑线，覆盖 walls / line_path；摄像头按场景上色
    world: World | None = None
    max_cm_per_s: float = 50.0     # 占空比 MAX_DUTY、直行时的线速度
    max_deg_per_s: float = 200.0   # 占空比 MAX_DUTY、原地转时的角速度
    turn_slip: float = 0.0         # 转向时轮子打滑的比例：真实转角少这么多，码盘和推算都察觉不到（测位置校正用）
    features: dict = field(default_factory=lambda: {
        "ultrasonic": True, "encoders": True, "battery": True, "servo": True, "line": True, "ws": False})
    limits: dict = field(default_factory=lambda: dict(CarInfo.DEFAULT_LIMITS))
    battery_v: float = 8.1
    x: float = 0.0
    y: float = 0.0
    heading: float = 0.0

    # 循迹传感器相对车中心的位置（cm）：前方 6cm，左右间隔 1.5cm；线宽 2cm
    SENSOR_FWD = 6.0
    SENSOR_GAP = 1.5
    LINE_HALF_WIDTH = 1.0

    def __post_init__(self) -> None:
        if self.world is not None:
            self.walls = self.world.segments()
            self.line_path = list(self.world.line)
        self._lock = threading.RLock()
        self._last = self.clock.now()
        self._cmd = (0, 0, 0, True)       # 手动：x, y, speed, avoid
        self._until = 0.0
        self._lease = -1e9
        self._goal: dict | None = None    # kind, dir, target, done, speed, state
        self._line: dict | None = None    # speed, until, last_side, lost_since, state, sensors
        self._scan: dict | None = None    # angles, start, results
        self._wheels = (0, 0)             # 占空比
        self._blocked = False
        self._odo = [0.0, 0.0, 0.0]

    # ------------------------------------------------------------------ 传感器
    def _heading_vec(self, extra_deg: float = 0.0) -> tuple[float, float]:
        h = math.radians(self.heading + extra_deg)
        return math.sin(h), math.cos(h)

    def distance(self, angle: float = 0.0) -> float | None:
        """车头方向（或相对车头 angle 度）到最近墙面的距离，超出量程返回 None。"""
        hx, hy = self._heading_vec(angle)
        hits = [t for seg in self.walls if (t := _ray_hit(self.x, self.y, hx, hy, seg)) is not None]
        best = min(hits) if hits else None
        return best if best is not None and best <= self.limits["sonar_max_cm"] else None

    def _line_sensors(self) -> tuple[bool, bool, bool]:
        hx, hy = self._heading_vec()
        rx, ry = hy, -hx   # 车的右手方向
        if len(self.line_path) < 2:
            return False, False, False
        out = []
        for side in (-1, 0, 1):
            px = self.x + hx * self.SENSOR_FWD + rx * side * self.SENSOR_GAP
            py = self.y + hy * self.SENSOR_FWD + ry * side * self.SENSOR_GAP
            d = min(_dist_to_segment(px, py, a, b) for a, b in zip(self.line_path, self.line_path[1:], strict=False))
            out.append(d <= self.LINE_HALF_WIDTH)
        return out[0], out[1], out[2]

    # ------------------------------------------------------------------ 物理
    def _battery_level(self) -> str:
        if self.battery_v < BAT_CRITICAL_V:
            return "critical"
        return "low" if self.battery_v < BAT_LOW_V else "ok"

    def _target(self, t: float) -> tuple[tuple[int, int], bool]:
        """按固件的优先级算出本周期的目标占空比，返回 (wheels, avoid)。"""
        leased = t - self._lease < self.limits["goal_lease_ms"] / 1000
        if self._scan and t < self._scan["end"]:
            return (0, 0), True
        g = self._goal
        if g and g["state"] == "run":
            if not leased:
                g["state"] = "cancel"
            elif g["kind"] == "move" and g["dir"] > 0 and self._obstacle():
                g["state"] = "blocked"
            elif g["done"] >= g["target"]:
                g["state"] = "done"
            elif t >= g["deadline"]:
                g["state"] = "timeout"
            if g["state"] != "run":
                return (0, 0), True
            duty = max(MAX_DUTY * g["speed"] // 100, MIN_DUTY + 20)
            if g["kind"] == "move":
                return (g["dir"] * duty, g["dir"] * duty), True
            return (g["dir"] * duty, -g["dir"] * duty), True
        ln = self._line
        if ln and ln["state"] == "run":
            if not leased:
                ln["state"] = "cancel"
            elif t >= ln["until"]:
                ln["state"] = "done"
            else:
                left, center, right = self._line_sensors()
                ln["sensors"] = (left << 2) | (center << 1) | right
                x, y, ln["last_side"], lost = fw.line_steer(left, center, right, ln["last_side"])
                if lost:
                    ln["lost_since"] = ln["lost_since"] if ln["lost_since"] is not None else t
                    if t - ln["lost_since"] > LINE_LOST_MS / 1000 or (x == 0 and y == 0):
                        ln["state"] = "lost"
                else:
                    ln["lost_since"] = None
                if ln["state"] == "run":
                    return fw.mix(x, y, ln["speed"], 0, MAX_DUTY, MIN_DUTY), True
            return (0, 0), True
        if t < self._until:
            jx, jy, speed, avoid = self._cmd
            return fw.mix(jx, jy, speed, JOY_DEADZONE, MAX_DUTY, MIN_DUTY), avoid
        return (0, 0), True

    def _obstacle(self) -> bool:
        d = self.distance()
        return d is not None and d < self.limits["obstacle_cm"]

    def _idle(self, t: float) -> bool:
        """t 之后到下一次接口调用之前车都不会动（没有手动指令、闭环动作、循迹和扫描）。"""
        g, ln, sc = self._goal, self._line, self._scan
        return (t >= self._until and not (g and g["state"] == "run") and not (ln and ln["state"] == "run")
                and not (sc and t < sc["end"]))

    def _advance(self) -> None:
        now = self.clock.now()
        step = 0.01
        t = self._last
        while t < now - 1e-9:
            if self._idle(t):
                # 停着的时间直接跳过：网页开着放一小时，下次读状态不用逐 10ms 补算几十万步
                self._wheels, self._blocked = (0, 0), False
                break
            dt = min(step, now - t)
            (left, right), avoid = self._target(t)
            if self.features.get("battery") and self._battery_level() == "critical":
                left, right = 0, 0
            self._blocked = bool(left + right > 0 and avoid and self._obstacle())
            left, right = fw.block_forward(left, right, self._blocked)
            lp, rp = left / MAX_DUTY, right / MAX_DUTY
            v = (lp + rp) / 2 * self.max_cm_per_s
            w = (lp - rp) / 2 * self.max_deg_per_s
            self.heading = (self.heading + w * (1 - self.turn_slip) * dt) % 360
            self.x += v * dt * math.sin(math.radians(self.heading))
            self.y += v * dt * math.cos(math.radians(self.heading))
            # 里程计（相对上次复位）
            ho = math.radians(self._odo[2] + w * dt / 2)
            self._odo[0] += v * dt * math.sin(ho)
            self._odo[1] += v * dt * math.cos(ho)
            self._odo[2] = (self._odo[2] + w * dt) % 360
            g = self._goal
            if g and g["state"] == "run":
                g["done"] += abs(v) * dt if g["kind"] == "move" else abs(w) * dt
            if left or right:
                self.battery_v -= 0.0005 * dt
            self._wheels = (left, right)
            t += dt
        self._last = now

    # ------------------------------------------------------------------ 状态
    def _status(self) -> CarStatus:
        left, right = self._wheels
        g = self._goal
        goal = None
        if g:
            goal = Goal(g["kind"], g["state"], min(1.0, g["done"] / g["target"]) if g["target"] else 1.0)
        ln = self._line
        scanning = bool(self._scan and self.clock.now() < self._scan["end"])
        return CarStatus(
            left=left,
            right=right,
            distance_cm=None if scanning else self.distance(),
            blocked=self._blocked,
            remaining_ms=max(0, round((self._until - self.clock.now()) * 1000)),
            ip="sim",
            mode="line" if ln and ln["state"] == "run" else "manual",
            goal=goal,
            odometry=(round(self._odo[0], 1), round(self._odo[1], 1), round(self._odo[2], 1))
            if self.features.get("encoders") else None,
            battery_v=round(self.battery_v, 2) if self.features.get("battery") else None,
            battery_level=self._battery_level() if self.features.get("battery") else "",
            line_state=ln["state"] if ln else "",
            line_sensors=ln["sensors"] if ln else 0,
            scanning=scanning,
        )

    def _cancel_auto(self) -> None:
        if self._goal and self._goal["state"] == "run":
            self._goal["state"] = "cancel"
        if self._line and self._line["state"] == "run":
            self._line["state"] = "cancel"

    def _need(self, feature: str) -> None:
        if not self.features.get(feature):
            raise Unsupported(f"模拟器没有启用 {feature}")

    # ------------------------------------------------------------------ Car 接口
    def info(self) -> CarInfo:
        return CarInfo(fw="sim", sim=True, features=dict(self.features), limits=dict(self.limits),
                       geometry={"wheel_mm": WHEEL_DIAMETER_MM, "track_mm": TRACK_WIDTH_MM,
                                 "ticks_per_rev": ENC_TICKS_PER_REV})

    def drive(self, x: int, y: int, speed: int, ms: int, avoid: bool = True) -> CarStatus:
        with self._lock:
            self._advance()
            if x or y:
                self._cancel_auto()
            self._cmd = (max(-100, min(100, int(x))), max(-100, min(100, int(y))),
                         max(0, min(100, int(speed))), bool(avoid))
            self._until = self.clock.now() + max(0, min(self.limits["api_max_ms"], int(ms))) / 1000
            self._lease = self.clock.now()
            return self._status()

    def stop(self) -> CarStatus:
        with self._lock:
            self._advance()
            self._cancel_auto()
            self._until = self.clock.now()
            self._wheels = (0, 0)
            return self._status()

    def status(self) -> CarStatus:
        with self._lock:
            self._advance()
            self._lease = self.clock.now()   # 等同于网关带请求头读 /api/status
            return self._status()

    def _start_goal(self, kind: str, amount: float, speed: int) -> CarStatus:
        self._need("encoders")
        with self._lock:
            self._advance()
            self._cancel_auto()
            self._until = self.clock.now()
            # 超时与固件 handleApiMove / handleApiTurn 相同
            timeout = min(60.0, 2.0 + abs(amount) / (5.0 if kind == "move" else 25.0))
            self._goal = {"kind": kind, "dir": 1 if amount >= 0 else -1, "target": abs(amount), "done": 0.0,
                          "speed": max(20, min(100, int(speed))), "state": "run" if amount else "done",
                          "deadline": self.clock.now() + timeout}
            self._lease = self.clock.now()
            return self._status()

    def move(self, cm: float, speed: int) -> CarStatus:
        lim = self.limits["goal_max_cm"]
        return self._start_goal("move", max(-lim, min(lim, float(cm))), speed)

    def turn(self, deg: float, speed: int) -> CarStatus:
        lim = self.limits["goal_max_deg"]
        return self._start_goal("turn", max(-lim, min(lim, float(deg))), speed)

    def line(self, speed: int, ms: int) -> CarStatus:
        self._need("line")
        with self._lock:
            self._advance()
            self._cancel_auto()
            self._until = self.clock.now()
            ms = max(0, min(self.limits["line_max_ms"], int(ms)))
            self._line = {"speed": max(20, min(100, int(speed))), "until": self.clock.now() + ms / 1000,
                          "last_side": 0, "lost_since": None, "state": "run", "sensors": 0}
            self._lease = self.clock.now()
            return self._status()

    def scan(self, start: int, end: int, step: int) -> CarStatus:
        self._need("servo")
        lim = self.limits["servo_max_deg"]
        start, end = sorted((max(-lim, min(lim, int(start))), max(-lim, min(lim, int(end)))))
        step = max(5, min(90, abs(int(step))))
        with self._lock:
            self._advance()
            self._cancel_auto()
            self._until = self.clock.now()
            angles = list(range(start, end + 1, step))[:32]
            results = [(a, self.distance(a)) for a in angles]
            dur = SERVO_SETTLE_MS / 1000 * (len(angles) + 2)
            self._scan = {"end": self.clock.now() + dur, "results": results}
            return self._status()

    def scan_result(self) -> tuple[bool, list[tuple[int, float | None]]]:
        with self._lock:
            self._advance()
            if not self._scan:
                return False, []
            busy = self.clock.now() < self._scan["end"]
            return busy, [] if busy else list(self._scan["results"])

    def reset_pose(self) -> CarStatus:
        self._need("encoders")
        with self._lock:
            self._advance()
            self._odo = [0.0, 0.0, 0.0]
            return self._status()

    # ------------------------------------------------------------------ 调试
    def pose(self) -> dict:
        """世界坐标里的真实位置（网页和测试用；真车没有这个，只有里程计估算）。"""
        with self._lock:
            self._advance()
            return {"x": round(self.x, 1), "y": round(self.y, 1), "heading": round(self.heading, 1)}
