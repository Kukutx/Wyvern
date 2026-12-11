"""小车通信层：真车走 HTTP（固件的 /api/*），没有硬件时用内置模拟器。

两者接口相同：drive / stop / status，都返回 CarStatus。
"""

from __future__ import annotations

import json
import math
import threading
import time
import urllib.error
import urllib.parse
import urllib.request
from dataclasses import dataclass, field
from typing import Protocol


class CarError(RuntimeError):
    """连不上小车或小车返回错误。"""


@dataclass
class CarStatus:
    left: int = 0                 # 左轮占空比 -255..255
    right: int = 0
    distance_cm: float | None = None   # 超声波距离；None = 没测到
    blocked: bool = False         # 是否因前方障碍拦截了前进
    remaining_ms: int = 0         # 当前指令剩余有效期
    ip: str = ""

    @classmethod
    def from_json(cls, data: dict) -> "CarStatus":
        d = data.get("d", -1)
        return cls(
            left=int(data.get("l", 0)),
            right=int(data.get("r", 0)),
            distance_cm=None if d is None or d < 0 else float(d),
            blocked=bool(data.get("b", 0)),
            remaining_ms=int(data.get("rem", 0)),
            ip=str(data.get("ip", "")),
        )

    def to_dict(self) -> dict:
        return {
            "left": self.left,
            "right": self.right,
            "distance_cm": None if self.distance_cm is None else round(self.distance_cm, 1),
            "blocked": self.blocked,
            "moving": self.left != 0 or self.right != 0,
        }


class Car(Protocol):
    def drive(self, x: int, y: int, speed: int, ms: int, avoid: bool = True) -> CarStatus: ...
    def stop(self) -> CarStatus: ...
    def status(self) -> CarStatus: ...


class HttpCar:
    """通过固件的 HTTP 接口控制真车，或 Velxio 仿真里的车（传网关地址即可）。"""

    def __init__(self, base_url: str, token: str = "", timeout: float = 2.0):
        self.base_url = base_url.rstrip("/")
        self.token = token
        self.timeout = timeout

    def _get(self, path: str, params: dict | None = None) -> CarStatus:
        params = dict(params or {})
        if self.token:
            params["token"] = self.token
        url = f"{self.base_url}{path}"
        if params:
            url += "?" + urllib.parse.urlencode(params)
        try:
            with urllib.request.urlopen(url, timeout=self.timeout) as resp:
                return CarStatus.from_json(json.loads(resp.read().decode("utf-8")))
        except urllib.error.HTTPError as e:
            raise CarError(f"小车返回 HTTP {e.code}：{url}") from e
        except (urllib.error.URLError, TimeoutError, OSError) as e:
            raise CarError(f"连不上小车 {self.base_url}：{e}") from e
        except json.JSONDecodeError as e:
            raise CarError(f"小车返回的不是 JSON：{url}") from e

    def drive(self, x: int, y: int, speed: int, ms: int, avoid: bool = True) -> CarStatus:
        return self._get(
            "/api/drive",
            {"x": int(x), "y": int(y), "speed": int(speed), "ms": int(ms), "avoid": 1 if avoid else 0},
        )

    def stop(self) -> CarStatus:
        return self._get("/api/stop")

    def status(self) -> CarStatus:
        return self._get("/api/status")


# ---------------------------------------------------------------------------
# 模拟器
# ---------------------------------------------------------------------------


class Clock(Protocol):
    def now(self) -> float: ...
    def sleep(self, seconds: float) -> None: ...


class RealClock:
    def now(self) -> float:
        return time.monotonic()

    def sleep(self, seconds: float) -> None:
        time.sleep(seconds)


class FakeClock:
    """测试用：sleep 立即返回，只推进虚拟时间。"""

    def __init__(self) -> None:
        self.t = 0.0

    def now(self) -> float:
        return self.t

    def sleep(self, seconds: float) -> None:
        self.t += max(0.0, seconds)


Segment = tuple[float, float, float, float]


def room(width: float = 300.0, depth: float = 300.0) -> list[Segment]:
    """以小车起点为中心的矩形房间，四面墙。单位 cm。"""
    w, d = width / 2, depth / 2
    return [(-w, -d, w, -d), (w, -d, w, d), (w, d, -w, d), (-w, d, -w, -d)]


@dataclass
class SimCar:
    """差速小车的运动学模拟，行为对齐固件：

    - 摇杆混控：左 = y + x，右 = y - x，归一化后乘速度档
    - 指令按 ms 过期自动停车
    - 前方距离小于 obstacle_cm 时禁止净前进（后退、原地转向不受影响）
    - 超声波：沿车头方向测到最近墙面的距离，量程 400cm

    坐标：起点 (0, 0)，车头朝 +y；heading 为相对 +y 的顺时针角度（度）。
    """

    clock: Clock = field(default_factory=RealClock)
    walls: list[Segment] = field(default_factory=room)
    max_cm_per_s: float = 50.0     # 速度档 100、直行时的线速度
    max_deg_per_s: float = 200.0   # 速度档 100、原地转时的角速度
    obstacle_cm: float = 20.0
    x: float = 0.0
    y: float = 0.0
    heading: float = 0.0

    def __post_init__(self) -> None:
        self._lock = threading.Lock()
        self._cmd = (0, 0, 0, True)   # x, y, speed, avoid
        self._until = 0.0
        self._last = self.clock.now()
        self._wheels = (0.0, 0.0)
        self._blocked = False

    # --- 物理 ---
    def _wheel_pct(self) -> tuple[float, float]:
        jx, jy, speed, _ = self._cmd
        left, right = jy + jx, jy - jx
        m = max(abs(left), abs(right), 100)
        return left / m * speed / 100, right / m * speed / 100

    def distance(self) -> float | None:
        """车头方向到最近墙面的距离（cm），超出 400cm 返回 None。"""
        hx, hy = math.sin(math.radians(self.heading)), math.cos(math.radians(self.heading))
        best = None
        for x1, y1, x2, y2 in self.walls:
            ex, ey = x2 - x1, y2 - y1
            den = hx * ey - hy * ex
            if abs(den) < 1e-9:
                continue
            t = ((x1 - self.x) * ey - (y1 - self.y) * ex) / den
            u = ((x1 - self.x) * hy - (y1 - self.y) * hx) / den
            if t >= 0 and 0 <= u <= 1 and (best is None or t < best):
                best = t
        return best if best is not None and best <= 400 else None

    def _advance(self) -> None:
        now = self.clock.now()
        step = 0.01
        t = self._last
        while t < now - 1e-9:
            dt = min(step, now - t)
            active = t < self._until
            left, right = self._wheel_pct() if active else (0.0, 0.0)
            d = self.distance()
            avoid = self._cmd[3]
            self._blocked = bool(avoid and d is not None and d < self.obstacle_cm and left + right > 0)
            if self._blocked:
                left, right = min(left, 0.0), min(right, 0.0)
            v = (left + right) / 2 * self.max_cm_per_s
            w = (left - right) / 2 * self.max_deg_per_s
            self.heading = (self.heading + w * dt) % 360
            self.x += v * dt * math.sin(math.radians(self.heading))
            self.y += v * dt * math.cos(math.radians(self.heading))
            self._wheels = (left, right)
            t += dt
        self._last = now
        if now >= self._until:
            self._wheels = (0.0, 0.0)

    def _status(self) -> CarStatus:
        left, right = self._wheels
        return CarStatus(
            left=round(left * 255),
            right=round(right * 255),
            distance_cm=self.distance(),
            blocked=self._blocked,
            remaining_ms=max(0, round((self._until - self.clock.now()) * 1000)),
            ip="sim",
        )

    # --- Car 接口 ---
    def drive(self, x: int, y: int, speed: int, ms: int, avoid: bool = True) -> CarStatus:
        with self._lock:
            self._advance()
            self._cmd = (
                max(-100, min(100, int(x))),
                max(-100, min(100, int(y))),
                max(0, min(100, int(speed))),
                bool(avoid),
            )
            self._until = self.clock.now() + max(0, min(5000, int(ms))) / 1000
            return self._status()

    def stop(self) -> CarStatus:
        with self._lock:
            self._advance()
            self._until = self.clock.now()
            self._wheels = (0.0, 0.0)
            return self._status()

    def status(self) -> CarStatus:
        with self._lock:
            self._advance()
            return self._status()

    def pose(self) -> dict:
        with self._lock:
            self._advance()
            return {"x": round(self.x, 1), "y": round(self.y, 1), "heading": round(self.heading, 1)}
