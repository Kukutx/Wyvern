"""小车通信层：真车走 HTTP（固件的 /api/*），没有硬件时用内置模拟器（sim.py）。

两者接口相同，都返回 CarStatus / CarInfo。字段与固件 statusJson()、infoJson() 一一对应。
"""

from __future__ import annotations

import json
import time
import urllib.error
import urllib.parse
import urllib.request
from dataclasses import dataclass, field
from typing import Protocol

CLIENT_HEADER = "X-Wyvern"   # 固件要求会让车动的请求带这个头（防跨站），见 config.h CLIENT_HEADER


class CarError(RuntimeError):
    """连不上小车或小车返回错误。"""


class Unsupported(CarError):
    """小车没有启用对应的硬件模块（固件返回 501）。"""


@dataclass
class Goal:
    kind: str = ""        # move / turn
    state: str = ""       # run / done / blocked / timeout / stalled / cancel
    progress: float = 0.0  # 0..1


@dataclass
class CarStatus:
    left: int = 0                 # 左轮占空比 -255..255
    right: int = 0
    distance_cm: float | None = None   # 正前方距离；None = 没测到
    blocked: bool = False         # 是否因前方障碍拦截了前进
    remaining_ms: int = 0         # 当前手动指令剩余有效期
    ip: str = ""
    mode: str = "manual"          # manual / line
    goal: Goal | None = None      # 闭环动作（有码盘时）
    odometry: tuple[float, float, float] | None = None   # (x_cm, y_cm, heading_deg)
    battery_v: float | None = None
    battery_level: str = ""       # ok / low / critical / unknown
    line_state: str = ""          # run / done / lost / cancel
    line_sensors: int = 0         # bit2 左、bit1 中、bit0 右
    scanning: bool = False

    @classmethod
    def from_json(cls, data: dict) -> CarStatus:
        d = data.get("d", -1)
        goal = None
        if isinstance(data.get("goal"), dict):
            g = data["goal"]
            goal = Goal(str(g.get("k", "")), str(g.get("st", "")), float(g.get("p", 0)) / 1000)
        odo = data.get("odo")
        line = data.get("line") if isinstance(data.get("line"), dict) else {}
        return cls(
            left=int(data.get("l", 0)),
            right=int(data.get("r", 0)),
            distance_cm=None if d is None or d < 0 else float(d),
            blocked=bool(data.get("b", 0)),
            remaining_ms=int(data.get("rem", 0)),
            ip=str(data.get("ip", "")),
            mode=str(data.get("mode", "manual")),
            goal=goal,
            odometry=tuple(float(v) for v in odo) if isinstance(odo, list) and len(odo) == 3 else None,
            battery_v=float(data["bat"]) if "bat" in data else None,
            battery_level=str(data.get("batl", "")),
            line_state=str(line.get("st", "")),
            line_sensors=int(line.get("s", 0)),
            scanning=bool(data.get("scan", 0)),
        )

    def to_dict(self) -> dict:
        """给模型看的精简版。"""
        out: dict = {
            "distance_cm": None if self.distance_cm is None else round(self.distance_cm, 1),
            "blocked": self.blocked,
            "moving": self.left != 0 or self.right != 0,
        }
        if self.battery_v is not None:
            out["battery_v"] = round(self.battery_v, 2)
            out["battery"] = self.battery_level
        if self.mode != "manual":
            out["mode"] = self.mode
        return out


@dataclass
class CarInfo:
    """固件 /api/info。旧固件没有这个接口时用默认值（只有超声波）。"""

    fw: str = "unknown"
    sim: bool = False
    features: dict = field(default_factory=lambda: {"ultrasonic": True})
    limits: dict = field(default_factory=dict)
    geometry: dict = field(default_factory=dict)

    DEFAULT_LIMITS = {
        "api_max_ms": 5000, "failsafe_ms": 500, "obstacle_cm": 20, "sonar_max_cm": 400,
        "goal_lease_ms": 1500, "goal_max_cm": 500, "goal_max_deg": 1080, "line_max_ms": 60000,
        "servo_max_deg": 80,
    }

    @classmethod
    def from_json(cls, data: dict) -> CarInfo:
        return cls(
            fw=str(data.get("fw", "unknown")),
            sim=bool(data.get("sim", 0)),
            features={k: bool(v) for k, v in (data.get("features") or {}).items()},
            limits=dict(data.get("limits") or {}),
            geometry=dict(data.get("geometry") or {}),
        )

    def has(self, feature: str) -> bool:
        return bool(self.features.get(feature))

    def limit(self, key: str) -> int:
        return int(self.limits.get(key, self.DEFAULT_LIMITS[key]))


class Car(Protocol):
    def info(self) -> CarInfo: ...
    def drive(self, x: int, y: int, speed: int, ms: int, avoid: bool = True) -> CarStatus: ...
    def stop(self) -> CarStatus: ...
    def status(self) -> CarStatus: ...
    # 以下需要对应硬件模块；没有时抛 Unsupported
    def move(self, cm: float, speed: int) -> CarStatus: ...
    def turn(self, deg: float, speed: int) -> CarStatus: ...
    def line(self, speed: int, ms: int) -> CarStatus: ...
    def scan(self, start: int, end: int, step: int) -> CarStatus: ...
    def scan_result(self) -> tuple[bool, list[tuple[int, float | None]]]: ...
    def reset_pose(self) -> CarStatus: ...


class HttpCar:
    """通过固件的 HTTP 接口控制真车，或 Velxio 仿真里的车（传网关地址即可）。

    口令只放在 X-Token 请求头里，不进 URL，避免出现在错误信息和日志里。
    """

    def __init__(self, base_url: str, token: str = "", timeout: float = 2.0):
        self.base_url = base_url.rstrip("/")
        self.token = token
        self.timeout = timeout
        self._info: CarInfo | None = None

    def _get_json(self, path: str, params: dict | None = None) -> dict:
        url = f"{self.base_url}{path}"
        if params:
            url += "?" + urllib.parse.urlencode(params)
        headers = {CLIENT_HEADER: "1"}
        if self.token:
            headers["X-Token"] = self.token
        req = urllib.request.Request(url, headers=headers)
        try:
            with urllib.request.urlopen(req, timeout=self.timeout) as resp:
                return json.loads(resp.read().decode("utf-8"))
        except urllib.error.HTTPError as e:
            if e.code == 501:
                raise Unsupported(f"小车没有启用这个模块：{path}") from e
            raise CarError(f"小车返回 HTTP {e.code}：{path}") from e
        except (urllib.error.URLError, TimeoutError, OSError) as e:
            raise CarError(f"连不上小车 {self.base_url}：{e}") from e
        except json.JSONDecodeError as e:
            raise CarError(f"小车返回的不是 JSON：{path}") from e

    def _status(self, path: str, params: dict | None = None) -> CarStatus:
        return CarStatus.from_json(self._get_json(path, params))

    def info(self) -> CarInfo:
        if self._info is None:
            try:
                self._info = CarInfo.from_json(self._get_json("/api/info"))
            except CarError as e:
                if "HTTP 404" not in str(e):
                    raise
                self._info = CarInfo()   # 0.2 及更早的固件
        return self._info

    def drive(self, x: int, y: int, speed: int, ms: int, avoid: bool = True) -> CarStatus:
        return self._status(
            "/api/drive",
            {"x": int(x), "y": int(y), "speed": int(speed), "ms": int(ms), "avoid": 1 if avoid else 0},
        )

    def stop(self) -> CarStatus:
        return self._status("/api/stop")

    def status(self) -> CarStatus:
        return self._status("/api/status")

    def move(self, cm: float, speed: int) -> CarStatus:
        return self._status("/api/move", {"cm": round(cm, 1), "speed": int(speed)})

    def turn(self, deg: float, speed: int) -> CarStatus:
        return self._status("/api/turn", {"deg": round(deg, 1), "speed": int(speed)})

    def line(self, speed: int, ms: int) -> CarStatus:
        return self._status("/api/line", {"speed": int(speed), "ms": int(ms)})

    def scan(self, start: int, end: int, step: int) -> CarStatus:
        return self._status("/api/scan", {"from": int(start), "to": int(end), "step": int(step)})

    def scan_result(self) -> tuple[bool, list[tuple[int, float | None]]]:
        data = self._get_json("/api/scan/result")
        pts = [(int(a), None if c is None or c < 0 else float(c)) for a, c in data.get("pts", [])]
        return bool(data.get("busy", 0)), pts

    def reset_pose(self) -> CarStatus:
        return self._status("/api/pose/reset")


# ---------------------------------------------------------------------------
# 时钟：真实运行用 RealClock，测试用 FakeClock（sleep 只推进虚拟时间）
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
    def __init__(self) -> None:
        self.t = 0.0

    def now(self) -> float:
        return self.t

    def sleep(self, seconds: float) -> None:
        self.t += max(0.0, seconds)
