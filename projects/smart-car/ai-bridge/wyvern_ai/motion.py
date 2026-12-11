"""把“前进 50 厘米”“右转 90 度”这类动作翻译成限时的 drive 指令。

小车没有编码器，距离和角度靠“标定速度 × 时间”估算，需要先跑一次 `wyvern-ai calibrate`。
动作执行时每 100ms 重发一次指令（顺带读回状态），所以：
  - 网关崩溃或断网时，小车最多再走 1 秒就自己停下；
  - 前方出现障碍被固件拦截时，这里能立即发现并结束动作。
"""

from __future__ import annotations

import json
import threading
from dataclasses import asdict, dataclass
from pathlib import Path

from .car import Car, CarError, CarStatus, Clock, RealClock

CHUNK_MS = 1000        # 每次发给小车的最长时长：网关失联时的最大滑行时间
POLL_S = 0.1           # 重发/检查间隔


@dataclass
class Calibration:
    """在 speed 档位下实测的直线速度和原地转向角速度。"""

    speed: int = 60
    cm_per_s: float = 30.0
    deg_per_s: float = 120.0

    @classmethod
    def load(cls, path: Path) -> "Calibration":
        if path.exists():
            data = json.loads(path.read_text(encoding="utf-8"))
            return cls(**{k: data[k] for k in ("speed", "cm_per_s", "deg_per_s") if k in data})
        return cls()

    def save(self, path: Path) -> None:
        path.write_text(json.dumps(asdict(self), ensure_ascii=False, indent=2) + "\n", encoding="utf-8")


@dataclass
class MotionResult:
    ok: bool
    reason: str            # done / blocked / aborted / error
    elapsed_ms: int
    status: CarStatus | None = None
    detail: str = ""

    def to_dict(self) -> dict:
        out = {"ok": self.ok, "result": self.reason, "elapsed_ms": self.elapsed_ms}
        if self.status:
            out["car"] = self.status.to_dict()
        if self.detail:
            out["detail"] = self.detail
        return out


class Motion:
    def __init__(self, car: Car, calib: Calibration | None = None, clock: Clock | None = None):
        self.car = car
        self.calib = calib or Calibration()
        self.clock = clock or RealClock()
        # 急停：网页“停车”按钮或 Ctrl+C 置位。置位后本轮所有动作都不再执行，
        # 直到下一句用户指令开始时由 Toolbox.new_turn() 清除。
        self.abort = threading.Event()

    # --- 高层动作 ---
    def move(self, distance_cm: float) -> MotionResult:
        """直行，正数前进、负数后退。"""
        ms = round(abs(distance_cm) / self.calib.cm_per_s * 1000)
        y = 100 if distance_cm >= 0 else -100
        return self.run(0, y, self.calib.speed, ms)

    def turn(self, degrees: float) -> MotionResult:
        """原地转向，正数右转（顺时针）、负数左转。"""
        ms = round(abs(degrees) / self.calib.deg_per_s * 1000)
        x = 100 if degrees >= 0 else -100
        return self.run(x, 0, self.calib.speed, ms)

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

    # --- 底层 ---
    def run(self, x: int, y: int, speed: int, total_ms: int) -> MotionResult:
        """按摇杆量 (x, y) 和速度档走 total_ms 毫秒。"""
        start = self.clock.now()
        forward = (y + x) + (y - x) > 0
        status: CarStatus | None = None
        try:
            while True:
                elapsed = round((self.clock.now() - start) * 1000)
                left = total_ms - elapsed
                if self.abort.is_set():
                    return MotionResult(False, "aborted", elapsed, self.car.stop(), "已被手动停车")
                if left <= 0:
                    break
                status = self.car.drive(x, y, speed, min(left, CHUNK_MS))
                if forward and status.blocked:
                    status = self.car.stop()
                    return MotionResult(False, "blocked", elapsed, status, "前方有障碍，已停车")
                self.clock.sleep(min(POLL_S, left / 1000))
            status = self.car.stop()
            return MotionResult(True, "done", total_ms, status)
        except CarError as e:
            elapsed = round((self.clock.now() - start) * 1000)
            return MotionResult(False, "error", elapsed, status, str(e))
