"""建图、绕障导航、记住地点、自动探索。

都建立在动作层（motion.py）之上：真车、模拟器、闭环或按时间估算的车都能用，精度取决于里程计。
地图和地点存在一个 JSON 文件里，网关重启后还在；坐标系见 mapping.py。

导航的做法：按当前地图规划一条绕开已知障碍的路线，每次只走一小段，走完读一次前方距离更新地图，
再重新规划；被挡住时（固件自己会停车）把障碍记进地图、有舵机就扫描一下，然后换条路。

位置校正：原地看一圈时，先把新读数和已有地图比对（mapping.OccupancyGrid.match），对得上就修正动作层的
位置估计，再把读数记进地图。码盘打滑、按时间估算的误差因此不会一直累积。
"""

from __future__ import annotations

import json
import math
from collections.abc import Callable
from dataclasses import dataclass, field
from pathlib import Path
from typing import TYPE_CHECKING

from .camera import Image
from .guard import open_private
from .mapping import OccupancyGrid, Point, ray_end
from .motion import Motion, MotionResult

if TYPE_CHECKING:
    from .mapping import Ray

CAR_RADIUS_CM = 10.0      # 车身外接圆半径（含一点余量）
LEG_CM = 80.0             # 每段最多走这么远就重新感知、重新规划
MAX_LEGS = 40
MAX_REPLANS = 8
MAX_RANGE_CM = 250.0      # 超声波远处不可靠，建图只用这个距离以内的读数
HOME_NAMES = {"home", "start", "origin", "起点", "原点", "出发点", "partenza", "casa"}
MAX_PLACES = 32
NEAR_CM = 35.0            # 目标点站不了车时，退而求其次停在这个距离以内

Budget = Callable[[float], "str | None"]


class MapError(ValueError):
    """地图文件不合法。"""


def _no_budget(_: float) -> str | None:
    return None


@dataclass
class NavResult:
    ok: bool
    result: str                     # done / blocked / unreachable / aborted / timeout / budget / error
    detail: str = ""
    legs: int = 0
    replans: int = 0
    elapsed_s: float = 0.0
    extra: dict = field(default_factory=dict)

    def to_dict(self) -> dict:
        out = {"ok": self.ok, "result": self.result, "legs": self.legs, "replans": self.replans,
               "elapsed_s": round(self.elapsed_s, 1)}
        if self.detail:
            out["detail"] = self.detail
        out.update(self.extra)
        return out


class Navigator:
    def __init__(self, motion: Motion, path: Path | None = None, resolution_cm: float = 5.0,
                 size_cm: float = 1000.0, relocalize: bool = True):
        self.motion = motion
        self.path = path
        self.relocalize = relocalize        # 看一圈时用地图校正位置
        self.grid = OccupancyGrid(resolution_cm, size_cm)
        self.places: dict[str, tuple[float, float, float]] = {}
        self.last_path: list[Point] = []
        if path is not None and path.exists():
            self._load(path)

    # ------------------------------------------------------------------ 持久化
    def _load(self, path: Path) -> None:
        try:
            data = json.loads(path.read_text(encoding="utf-8"))
            if not isinstance(data, dict):
                raise MapError("内容应为 JSON 对象")
            self.grid = OccupancyGrid.from_dict(data["grid"])
            places = data.get("places", {})
            if not isinstance(places, dict):
                raise MapError("places 应为对象")
            self.places = {}
            for name, v in list(places.items())[:MAX_PLACES]:
                if not (isinstance(v, list) and len(v) == 3 and all(isinstance(c, int | float) for c in v)
                        and all(math.isfinite(c) for c in v)):
                    raise MapError(f"地点 {name!r} 的坐标无效")
                self.places[str(name)[:40]] = (float(v[0]), float(v[1]), float(v[2]))
        except (OSError, ValueError, KeyError, TypeError) as e:
            raise MapError(f"地图文件 {path} 无效：{e}。删掉它会从空地图重新开始") from e

    def save(self) -> None:
        if self.path is None:
            return
        data = {"version": 1, "grid": self.grid.to_dict(),
                "places": {k: [round(c, 1) for c in v] for k, v in self.places.items()}}
        tmp = self.path.with_name(self.path.name + ".tmp")
        with open_private(tmp) as f:             # 地点名和坐标，只给自己读
            f.write(json.dumps(data, ensure_ascii=False) + "\n")
        tmp.replace(self.path)

    def clear(self) -> None:
        """清空障碍信息，保留地点。"""
        self.grid = OccupancyGrid(self.grid.res, self.grid.n * self.grid.res)
        self.last_path = []
        self.save()

    # ------------------------------------------------------------------ 感知
    @property
    def can_sense(self) -> bool:
        return self.motion.info.has("ultrasonic")

    @property
    def can_scan(self) -> bool:
        info = self.motion.info
        return info.has("servo") and info.has("ultrasonic")

    def _max_range(self) -> float:
        return min(MAX_RANGE_CM, float(self.motion.info.limit("sonar_max_cm")))

    def _pose(self) -> tuple[float, float, float]:
        x, y, h = self.motion.pose()["xyh"]
        return float(x), float(y), float(h)

    def sense_front(self, distance_cm: float | None = None, read: bool = True) -> float | None:
        """把车头方向的一次读数记进地图。distance_cm 不给就现读一次。"""
        if not self.can_sense:
            return None
        if read:
            distance_cm = self.motion.car.status().distance_cm
        x, y, h = self._pose()
        self.grid.integrate_ray(x, y, h, distance_cm, self._max_range())
        return distance_cm

    def _scan_rays(self, start: int = -80, end: int = 80, step: int = 10) -> tuple[MotionResult, list[Ray]]:
        lim = int(self.motion.info.limit("servo_max_deg"))
        r = self.motion.scan(max(-lim, start), min(lim, end), step)
        if not r.ok:
            return r, []
        x, y, h = self._pose()
        return r, [(x, y, h + p["angle"], p["distance_cm"]) for p in r.extra.get("points", [])]

    def scan(self, start: int = -80, end: int = 80, step: int = 10) -> MotionResult:
        r, rays = self._scan_rays(start, end, step)
        self._fuse(rays, match=False)
        return r

    def _fuse(self, rays: list[Ray], match: bool = True) -> dict | None:
        """把读数记进地图。match 时先和已有地图比对，对得上就校正位置估计（读数随之一起校正）。"""
        fix = None
        if match and self.relocalize and rays:
            px, py, _ = self._pose()
            fix = self.grid.match(rays, (px, py), self._max_range(), max_cm=0.0)
            if fix is not None:
                dx, dy, dh = fix["dx"], fix["dy"], fix["dh"]
                self.motion.correct_pose(dx, dy, dh, (px, py))
                c, s = math.cos(math.radians(dh)), math.sin(math.radians(dh))
                rays = [(px + (x - px) * c + (y - py) * s + dx, py + (y - py) * c - (x - px) * s + dy, h + dh, d)
                        for x, y, h, d in rays]
        for x, y, h, d in rays:
            self.grid.integrate_ray(x, y, h, d, self._max_range())
        return fix

    def look_around(self, speed: int | None = None, budget: Budget = _no_budget) -> NavResult:
        """原地转一圈把四周记进地图。有舵机：扫 3 次、每次转 120°；只有固定超声波：每 30° 读一次。"""
        t0 = self.motion.clock.now()
        m = self.motion
        x, y, _ = self._pose()
        self.grid.clear_disk(x, y, CAR_RADIUS_CM * 0.8)
        if self.can_scan:
            steps, turn = 3, 120.0
        elif self.can_sense:
            steps, turn = 12, 30.0
        else:
            return NavResult(False, "error", "小车没有超声波，没法建图")
        readings = 0
        pending: list[Ray] = []         # 只有固定超声波时一圈的读数攒起来一起比对
        fixes: list[dict] = []

        def stop(ok: bool, result: str, detail: str = "") -> NavResult:
            if pending and (fix := self._fuse(pending, match=ok)):
                fixes.append(fix)
            self.save()
            extra: dict = {"readings": readings}
            if fixes:
                extra["pose_fixes"] = fixes
            return NavResult(ok, result, detail, elapsed_s=self.motion.clock.now() - t0, extra=extra)

        for _k in range(steps):
            if m.abort.is_set():
                return stop(False, "aborted", "已被手动停车")
            if self.can_scan:
                r, rays = self._scan_rays()
                if not r.ok:
                    return stop(False, r.reason, r.detail)
                readings += len(rays)
                if fix := self._fuse(rays):
                    fixes.append(fix)
            else:
                x, y, h = self._pose()
                pending.append((x, y, h, self.motion.car.status().distance_cm))
                readings += 1
            # 最后再转一次回到原来的朝向：一整圈，用户看到的就是“原地转了一圈”
            if err := budget(m.estimate_s("turn", turn, speed)):
                return stop(False, "budget", err)
            r = m.turn(turn, speed)
            if not r.ok:
                return stop(False, r.reason, r.detail)
        if self.can_scan and self.relocalize:
            # 转回原来的朝向后再扫一次：和第一次扫的是同一片，最容易对上，最后一次转向的误差也能修掉
            r, rays = self._scan_rays()
            if r.ok:
                readings += len(rays)
                if fix := self._fuse(rays):
                    fixes.append(fix)
        return stop(True, "done")

    # ------------------------------------------------------------------ 导航
    def navigate_to(self, x: float, y: float, speed: int | None = None, budget: Budget = _no_budget,
                    tolerance_cm: float = 5.0, max_legs: int = MAX_LEGS) -> NavResult:
        t0 = self.motion.clock.now()
        m = self.motion
        goal = (float(x), float(y))
        if self.grid.cell(*goal) is None:
            return NavResult(False, "unreachable", "目标超出地图范围")
        legs = replans = 0
        travelled = 0.0
        note = ""
        if self.can_sense:
            self.sense_front()

        def done(ok: bool, result: str, detail: str = "") -> NavResult:
            self.save()
            px, py, ph = self._pose()
            return NavResult(ok, result, detail, legs, replans, self.motion.clock.now() - t0, {
                "pose": {"x_cm": round(px, 1), "y_cm": round(py, 1), "heading_deg": round(ph, 1)},
                "remaining_cm": round(math.dist((px, py), goal), 1), "travelled_cm": round(travelled),
                "path": [[round(a), round(b)] for a, b in self.last_path]})

        while True:
            if m.abort.is_set():
                return done(False, "aborted", "已被手动停车")
            px, py, ph = self._pose()
            if math.dist((px, py), goal) <= max(tolerance_cm, 3.0):
                return done(True, "done", note)
            if legs >= max_legs:
                return done(False, "timeout", f"走了 {legs} 段还没到，先停下")
            path = self.grid.plan((px, py), goal, CAR_RADIUS_CM + 2, CAR_RADIUS_CM + 12, tolerance_cm)
            if path is None and tolerance_cm < NEAR_CM:
                # 目标点本身贴着障碍（比如“去杯子那儿”）：改成停在离它 NEAR_CM 以内能站的地方
                path = self.grid.plan((px, py), goal, CAR_RADIUS_CM + 2, CAR_RADIUS_CM + 12, NEAR_CM)
                if path is not None:
                    tolerance_cm = math.dist(path[-1], goal) + 3
                    note = "目标点离障碍太近，停在了旁边能站的地方"
            if path is None:
                return done(False, "unreachable", "按目前的地图找不到能走的路（目标在障碍上、离障碍太近或被围住）")
            self.last_path = path
            if len(path) < 2:              # 已经在目标格子里（差的不到一格）
                return done(True, "done", note)
            wx, wy = path[1]
            leg = math.dist((px, py), (wx, wy))
            if leg > LEG_CM:
                f = LEG_CM / leg
                wx, wy, leg = px + (wx - px) * f, py + (wy - py) * f, LEG_CM
            turn = abs(((math.degrees(math.atan2(wx - px, wy - py)) - ph) + 180) % 360 - 180)
            if err := budget(m.estimate_s("move", leg, speed) + m.estimate_s("turn", turn, speed)):
                return done(False, "budget", err)
            r = m.go_to(wx, wy, speed)
            legs += 1
            nx, ny, nh = self._pose()
            travelled += math.dist((px, py), (nx, ny))
            self.grid.clear_path((px, py), (nx, ny), CAR_RADIUS_CM * 0.8)
            front = r.status.distance_cm if r.status is not None else None
            if self.can_sense and r.status is not None:
                self.grid.integrate_ray(nx, ny, nh, front, self._max_range())
            if r.reason == "blocked":
                left = math.dist((nx, ny), goal)
                if left <= NEAR_CM:
                    return done(True, "done", f"前面有东西挡着，停在离目标 {left:.0f}cm 处")
                replans += 1
                ox, oy = ray_end(nx, ny, nh, front if front is not None else m.info.limit("obstacle_cm"))
                self.grid.mark_obstacle(ox, oy)
                if replans > MAX_REPLANS:
                    return done(False, "blocked", "绕了好几次还是被挡住，先停下")
                if self.can_scan:
                    s = self.scan(-60, 60, 15)
                    if not s.ok:
                        return done(False, s.reason, s.detail)
                continue
            if not r.ok:
                return done(False, r.reason, r.detail)

    # ------------------------------------------------------------------ 探索
    def explore(self, seconds: float, speed: int | None = None, budget: Budget = _no_budget) -> NavResult:
        """边界探索：去已知空地和未知区域的交界，看一圈，重复，直到没有交界或时间到。"""
        t0 = self.motion.clock.now()
        rounds = 0
        failed: list[Point] = []
        first = self.look_around(speed, budget)
        if not first.ok:
            return first
        while self.motion.clock.now() - t0 < seconds:
            px, py, _ = self._pose()
            targets = [p for p, _ in self.grid.frontiers()
                       if math.dist(p, (px, py)) > 25 and all(math.dist(p, f) > 30 for f in failed)]
            if not targets:
                return self._explored(True, "done", "附近没有没探过的地方了", rounds, t0)
            targets.sort(key=lambda p: math.dist(p, (px, py)))
            target = targets[0]
            nav = self.navigate_to(target[0], target[1], speed, budget, tolerance_cm=15.0, max_legs=6)
            if nav.result in ("aborted", "budget", "error"):
                return self._explored(False, nav.result, nav.detail, rounds, t0)
            if not nav.ok:
                failed.append(target)
                continue
            rounds += 1
            look = self.look_around(speed, budget)
            if not look.ok:
                return self._explored(False, look.result, look.detail, rounds, t0)
        return self._explored(True, "timeout", "时间到，可以再调用一次继续探索", rounds, t0)

    def _explored(self, ok: bool, result: str, detail: str, rounds: int, t0: float) -> NavResult:
        self.save()
        return NavResult(ok, result, detail, elapsed_s=self.motion.clock.now() - t0,
                         extra={"rounds": rounds, **self.grid.stats(), "frontiers_left": len(self.grid.frontiers())})

    # ------------------------------------------------------------------ 地点
    def find_place(self, name: str) -> tuple[str, tuple[float, float, float]] | None:
        key = name.strip()
        if key.lower() in HOME_NAMES and key not in self.places:
            return "起点", (0.0, 0.0, 0.0)
        if key in self.places:
            return key, self.places[key]
        low = {k.lower(): k for k in self.places}
        if key.lower() in low:
            k = low[key.lower()]
            return k, self.places[k]
        return None

    def remember(self, name: str) -> dict:
        name = name.strip()[:40]
        if not name:
            raise ValueError("地点名字不能为空")
        if name not in self.places and len(self.places) >= MAX_PLACES:
            raise ValueError(f"最多记 {MAX_PLACES} 个地点，先 forget_place 删掉不用的")
        x, y, h = self._pose()
        self.places[name] = (round(x, 1), round(y, 1), round(h, 1))
        self.save()
        return {"name": name, "x_cm": round(x, 1), "y_cm": round(y, 1), "heading_deg": round(h, 1)}

    def forget(self, name: str) -> bool:
        hit = self.find_place(name)
        if hit is None or hit[0] not in self.places:
            return False
        del self.places[hit[0]]
        self.save()
        return True

    def go_to_place(self, name: str, speed: int | None = None, budget: Budget = _no_budget) -> NavResult:
        hit = self.find_place(name)
        if hit is None:
            known = "、".join(self.places) or "（还没有）"
            return NavResult(False, "unknown_place", f"没有记过叫 {name!r} 的地点。已记住的：{known}")
        key, (x, y, h) = hit
        nav = self.navigate_to(x, y, speed, budget)
        nav.extra["place"] = key
        if not nav.ok:
            return nav
        delta = ((h - self._pose()[2]) + 180) % 360 - 180
        if abs(delta) > 5:
            if err := budget(self.motion.estimate_s("turn", delta, speed)):
                return NavResult(False, "budget", err, nav.legs, nav.replans, nav.elapsed_s, nav.extra)
            r = self.motion.turn(delta, speed)
            if not r.ok:
                return NavResult(False, r.reason, r.detail, nav.legs, nav.replans, nav.elapsed_s, nav.extra)
        return nav

    # ------------------------------------------------------------------ 给模型、网页看
    def summary(self) -> dict:
        x, y, h = self._pose()
        kb = self.grid.known_bounds()
        out: dict = {"pose": {"x_cm": round(x, 1), "y_cm": round(y, 1), "heading_deg": round(h, 1)},
                     **self.grid.stats(),
                     "places": {k: {"x_cm": v[0], "y_cm": v[1], "heading_deg": v[2]} for k, v in self.places.items()}}
        if kb:
            (x0, y0), (x1, y1) = self.grid.center(kb[0], kb[1]), self.grid.center(kb[2], kb[3])
            out["explored_box_cm"] = {"x": [round(x0), round(x1)], "y": [round(y0), round(y1)]}
        out["frontiers"] = [[round(p[0]), round(p[1])] for p, _ in self.grid.frontiers()[:5]]
        fx, fy, fh = self.motion.pose_fix
        if fx or fy or fh:
            out["pose_fix"] = {"dx_cm": round(fx, 1), "dy_cm": round(fy, 1), "deg": round((fh + 180) % 360 - 180, 1)}
        return out

    def image(self) -> Image:
        return Image("image/png", self.grid.render_png(self._pose(), self.last_path, self.places))

    def view(self) -> dict:
        """网页画地图用：栅格（base64，每格一个有符号字节）、地点、最近一次规划的路线。"""
        return {**self.grid.to_dict(), "places": {k: list(v) for k, v in self.places.items()},
                "path": [list(p) for p in self.last_path]}

