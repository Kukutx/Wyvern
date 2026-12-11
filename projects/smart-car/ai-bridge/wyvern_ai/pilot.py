"""网页上的手动驾驶、地图路线、去记住的地点，以及地图快照。

和 AI 对话共用同一把锁：同一时间只有一方在控制小车。
- AI 在执行或路线在走时，手动驾驶被拒绝（busy）；
- 手动驾驶刚操作过（1 秒内）时，AI 指令和路线被拒绝（manual）。

坐标统一用运动模块的坐标（起点或上次 reset_pose 处为原点、车头为 +y、右为 +x，和 go_to 一致），
建图导航的栅格和地点也在这个坐标系里。模拟器的墙、家具、黑线是世界坐标，快照里换算过来再给页面。
"""

from __future__ import annotations

import base64
import json
import math
import threading
import time
from collections.abc import Callable
from dataclasses import dataclass, field

from .car import CarError, CarStatus
from .navigation import Navigator
from .runtime import Runtime
from .sim import SimCar
from .skills import MAX_NAV_CM, NavigationSkill
from .tools import MAX_GOTO_CM

MAX_PATH_POINTS = 20                        # 页面上一条路线最多的途经点
MAX_LEGS = MAX_PATH_POINTS * 2              # 没有导航时长路段拆开后的段数上限
HOP_CM = MAX_GOTO_CM * 0.8                  # 没有导航时，太长的路段自动插点，留出余量
COORD_LIMIT_CM = float(MAX_NAV_CM)
DRIVE_LEASE_MS = 400                        # 每条手动指令只管 0.4 秒，页面断了车会自己停
MANUAL_HOLD_S = 1.0
GRID_OCC = 18                               # 栅格量化值（-127..127）超过它算障碍、低于负值算空地


class PilotBusy(Exception):
    """有人正在控制小车。code 是 busy（AI 或路线在执行）或 manual（手动驾驶中）。"""

    def __init__(self, code: str, message: str):
        super().__init__(message)
        self.code = code


@dataclass
class TaskState:
    kind: str                   # path / place
    total: int
    done: int = 0
    state: str = "run"          # run / done / blocked / aborted / unreachable / failed
    detail: str = ""
    targets: list[list[float]] = field(default_factory=list)
    place: str = ""

    def to_dict(self) -> dict:
        return {"kind": self.kind, "total": self.total, "done": self.done, "state": self.state,
                "detail": self.detail, "targets": self.targets, "place": self.place}


def _num(v) -> float:
    if isinstance(v, bool) or not isinstance(v, (int, float)) or not math.isfinite(v):
        raise ValueError("坐标必须是有限的数字")
    if abs(v) > COORD_LIMIT_CM:
        raise ValueError(f"坐标超出 ±{COORD_LIMIT_CM:.0f}cm")
    return float(v)


def _rotate(dx: float, dy: float, deg: float) -> tuple[float, float]:
    """把向量顺时针转 deg 度（航向顺时针为正、0° 朝 +y 的约定）。"""
    r = math.radians(deg)
    c, s = math.cos(r), math.sin(r)
    return dx * c + dy * s, -dx * s + dy * c


def _deg(h: float) -> float:
    """航向归一到 [0, 360)，保留一位小数。"""
    return round(h % 360, 1) % 360


def _hex(rgb) -> str:
    return "#" + "".join(f"{max(0, min(255, int(c))):02x}" for c in rgb)


class Pilot:
    def __init__(self, rt: Runtime, lock: threading.Lock, clock: Callable[[], float] = time.monotonic):
        self.rt = rt
        self.lock = lock
        self.clock = clock
        self._manual_at = -math.inf
        self.task: str | None = None          # 持锁的一方：chat / path / place
        self.job: TaskState | None = None     # 最近一个网页发起的任务（执行中或刚结束）
        self._thread: threading.Thread | None = None

    # ------------------------------------------------------------------ 状态
    @property
    def nav(self) -> Navigator | None:
        """建图导航（有超声波时才能用来绕障）。"""
        for sk in self.rt.toolbox.skills:
            if isinstance(sk, NavigationSkill):
                return sk.nav
        return None

    def can_navigate(self) -> bool:
        nav = self.nav
        return nav is not None and nav.can_sense

    def manual_active(self) -> bool:
        return self.clock() - self._manual_at < MANUAL_HOLD_S

    def check_free_for_auto(self) -> None:
        """AI 指令或路线开始前调用：手动驾驶中就拒绝。"""
        if self.manual_active():
            raise PilotBusy("manual", "正在手动驾驶，松开方向键 1 秒后再试")

    def pose(self, st: CarStatus | None = None) -> dict:
        """当前位置（运动坐标）：x、y（cm）、heading（度），以及来源和是否可靠。"""
        if st is not None and st.odometry and self.rt.motion.closed_loop:
            # 直接用这次状态里的里程计（省一次请求），叠加地图比对得出的校正，和 motion.pose() 一致
            x, y, h = self.rt.motion._to_map(*st.odometry)
            return {"x": round(x, 1), "y": round(y, 1), "heading": _deg(h), "source": "odometry", "reliable": True}
        p = self.rt.motion.pose()
        x, y, h = p["xyh"]
        return {"x": round(x, 1), "y": round(y, 1), "heading": _deg(h),
                "source": p["source"], "reliable": bool(p["reliable"])}

    def _world_to_frame(self, car: SimCar) -> Callable[[float, float], list[float]]:
        """模拟器世界坐标 → 运动坐标（按当前真实位置和里程计位置求刚体变换）。"""
        w = car.pose()
        fx, fy, fh = self.rt.motion.pose()["xyh"]
        theta = w["heading"] - fh

        def convert(x: float, y: float) -> list[float]:
            dx, dy = _rotate(x - w["x"], y - w["y"], -theta)
            return [round(fx + dx, 1), round(fy + dy, 1)]

        return convert

    # ------------------------------------------------------------------ 地图快照
    def map_view(self) -> dict:
        """页面画地图用：栅格（只截探过的范围）、地点、导航路线；模拟器另给墙、家具、黑线和物体。"""
        out: dict = {"navigation": self.can_navigate(), "grid": None, "places": [], "nav_path": []}
        nav = self.nav
        if nav is not None:
            out["places"] = [{"name": k, "x": round(v[0], 1), "y": round(v[1], 1), "heading": _deg(v[2])}
                             for k, v in nav.places.items()]
            out["nav_path"] = [[round(a, 1), round(b, 1)] for a, b in nav.last_path]
            g = nav.grid
            kb = g.known_bounds() if nav.can_sense else None
            if kb:
                i0, j0, i1, j1 = kb
                w, h = i1 - i0 + 1, j1 - j0 + 1
                q = bytearray(w * h)
                for j in range(h):
                    for i in range(w):
                        q[j * w + i] = max(-127, min(127, round(g.value(i0 + i, j0 + j) * 30))) & 0xFF
                x0, y0 = g.center(i0, j0)
                out["grid"] = {"res": g.res, "x0": round(x0 - g.res / 2, 2), "y0": round(y0 - g.res / 2, 2),
                               "w": w, "h": h, "occ": GRID_OCC, "cells": base64.b64encode(bytes(q)).decode("ascii")}
        car = self.rt.car
        if isinstance(car, SimCar):
            conv = self._world_to_frame(car)
            if car.world is not None:
                surfaces = [(s.seg, _hex(s.color), s.name) for s in car.world.surfaces()]
                objects = []
                for o in car.world.objects():
                    x, y = conv(o["x"], o["y"])
                    objects.append({**o, "x": x, "y": y, "color": _hex(o["color"])})
            else:
                surfaces = [(seg, "", "") for seg in car.walls]
                objects = []
            out["world"] = {
                "surfaces": [[*conv(x1, y1), *conv(x2, y2), color, name] for (x1, y1, x2, y2), color, name in surfaces],
                "line": [conv(x, y) for x, y in car.line_path],
                "objects": objects,
            }
        return out

    # ------------------------------------------------------------------ 手动驾驶
    def drive(self, x: int, y: int, speed: int) -> CarStatus:
        """手动驾驶一小段（DRIVE_LEASE_MS）。x=y=0 表示松手停车。"""
        # 发指令期间拿着锁：AI 指令和路线不会在检查之后、发出之前插进来抢电机
        if not self.lock.acquire(blocking=False):
            raise PilotBusy("busy", "AI 或地图路线正在控制小车，先急停或等它结束")
        try:
            if x == 0 and y == 0:
                self._manual_at = -math.inf
                return self.rt.car.stop()
            st = self.rt.car.drive(x, y, speed, DRIVE_LEASE_MS, avoid=True)
            self._manual_at = self.clock()
            self.rt.motion.mark_pose_unreliable()
            return st
        finally:
            self.lock.release()

    # ------------------------------------------------------------------ 路线、地点
    def plan(self, points: list, navigate: bool) -> list[tuple[float, float]]:
        """校验途经点。导航会自己规划绕障路线；没有导航时太长的路段自动插点。"""
        if not isinstance(points, list) or not points:
            raise ValueError("至少需要一个途经点")
        if len(points) > MAX_PATH_POINTS:
            raise ValueError(f"途经点最多 {MAX_PATH_POINTS} 个")
        pts: list[tuple[float, float]] = []
        for p in points:
            if not isinstance(p, (list, tuple)) or len(p) != 2:
                raise ValueError("途经点格式是 [x, y]")
            pts.append((_num(p[0]), _num(p[1])))
        if navigate:
            return pts
        start = self.pose()
        out: list[tuple[float, float]] = []
        px, py = start["x"], start["y"]
        for x, y in pts:
            n = max(1, math.ceil(math.hypot(x - px, y - py) / HOP_CM))
            out += [(px + (x - px) * i / n, py + (y - py) * i / n) for i in range(1, n + 1)]
            px, py = x, y
        if len(out) > MAX_LEGS:
            raise ValueError(f"路线太长：拆分后有 {len(out)} 段，最多 {MAX_LEGS} 段")
        return out

    def start_path(self, points: list, speed: int | None = None) -> TaskState:
        """在后台按路线依次走到每个点（能建图就用 navigate_to 绕障，否则 go_to）。"""
        self.check_free_for_auto()
        navigate = self.can_navigate()
        planned = self.plan(points, navigate)
        tool = "navigate_to" if navigate else "go_to"
        extra = {"speed": max(20, min(100, int(speed)))} if speed else {}
        calls = [(tool, {"x": round(x, 1), "y": round(y, 1), **extra}) for x, y in planned]
        state = TaskState("path", len(calls), targets=[[round(x, 1), round(y, 1)] for x, y in planned])
        return self._start(state, calls)

    def start_place(self, name: str, speed: int | None = None) -> TaskState:
        """在后台回到记住的地点（go_to_place，会转回当时的朝向）。"""
        self.check_free_for_auto()
        nav = self.nav
        found = nav.find_place(name) if nav is not None and isinstance(name, str) and name.strip() else None
        if found is None:
            raise ValueError("没有这个地点")
        label, (x, y, _) = found
        extra = {"speed": max(20, min(100, int(speed)))} if speed else {}
        state = TaskState("place", 1, targets=[[round(x, 1), round(y, 1)]], place=label)
        return self._start(state, [("go_to_place", {"name": label, **extra})])

    def _start(self, state: TaskState, calls: list[tuple[str, dict]]) -> TaskState:
        if not self.lock.acquire(blocking=False):
            raise PilotBusy("busy", "AI 或地图路线正在控制小车")
        try:
            self.check_free_for_auto()       # 拿到锁之后再确认一次，手动驾驶不会在中间插进来
        except PilotBusy:
            self.lock.release()
            raise
        # 在返回 202 之前开新一轮（会清掉上一次的急停标记）；之后收到的急停都会让路线停下
        self.rt.toolbox.new_turn()
        self.task = state.kind
        self.job = state
        self._thread = threading.Thread(target=self._run, args=(state, calls), daemon=True)
        self._thread.start()
        return state

    def _run(self, state: TaskState, calls: list[tuple[str, dict]]) -> None:
        tb = self.rt.toolbox
        try:
            for name, args in calls:
                if self.rt.motion.abort.is_set():      # 刚开始或两段之间按了急停
                    state.state = "aborted"
                    return
                # 路线是用户在地图上亲手画的：单轮的行驶时长、调用次数上限按每一段算，不按整条路线算
                tb.calls = 0
                tb.motion_s = 0.0
                res = json.loads(tb.call(name, args).text)
                if not res.get("ok"):
                    reason = res.get("result") or ("aborted" if self.rt.motion.abort.is_set() else "failed")
                    state.state = reason if reason in ("blocked", "aborted", "unreachable") else "failed"
                    state.detail = str(res.get("detail") or res.get("error") or "")
                    return
                state.done += 1
            state.state = "done"
        except Exception as e:  # noqa: BLE001 — 后台线程里任何异常都要停车并记录，不能让锁一直占着
            state.state = "failed"
            state.detail = f"{type(e).__name__}: {e}"
            try:
                self.rt.car.stop()
            except CarError:
                pass
        finally:
            self.task = None
            self.lock.release()

    def wait(self, timeout: float = 10.0) -> None:
        """测试用：等后台任务结束。"""
        if self._thread is not None:
            self._thread.join(timeout)
