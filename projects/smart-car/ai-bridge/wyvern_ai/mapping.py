"""占用栅格地图 + A* 路径规划。

超声波每测一次是一条射线：射线经过的格子更可能是空的，测到的那一格更可能有东西（对数几率累加）。
坐标系就是里程计坐标系（起点为原点、起点车头 +y、右手 +x、单位 cm），所以地图只在
“没有动过 reset_pose，或者 reset_pose 前把车放回了起点”时有效。

规划时把障碍按车身半径膨胀：硬膨胀以内不能走，软膨胀以内能走但代价高（尽量离墙远一点），
没探过的格子能走但代价略高（乐观规划，走到跟前被挡住再重新规划）。
"""

from __future__ import annotations

import base64
import heapq
import itertools
import math
from array import array
from collections import deque
from collections.abc import Iterable, Iterator

from .camera import encode_png

FREE_HIT = -0.7       # 一次读数就足以把沿途记成空地；之后再被测到有东西，两次就翻回障碍
OCC_HIT = 0.9
CLAMP = 4.0
OCC_T = 0.6
FREE_T = -0.6
BEAM_DEG = 10.0       # HC-SR04 的有效波束约 15°，取窄一点，宁可少记空地

Point = tuple[float, float]


def _bresenham(i0: int, j0: int, i1: int, j1: int) -> Iterator[tuple[int, int]]:
    di, dj = abs(i1 - i0), -abs(j1 - j0)
    si, sj = (1 if i0 < i1 else -1), (1 if j0 < j1 else -1)
    err = di + dj
    while True:
        yield i0, j0
        if i0 == i1 and j0 == j1:
            return
        e2 = 2 * err
        if e2 >= dj:
            err += dj
            i0 += si
        if e2 <= di:
            err += di
            j0 += sj


def ray_end(x: float, y: float, heading_deg: float, dist: float) -> Point:
    h = math.radians(heading_deg)
    return x + dist * math.sin(h), y + dist * math.cos(h)


class OccupancyGrid:
    """以原点为中心的正方形栅格。默认 5cm 一格、10m × 10m。"""

    def __init__(self, resolution_cm: float = 5.0, size_cm: float = 1000.0):
        if not (1.0 <= resolution_cm <= 50.0 and 100.0 <= size_cm <= 5000.0):
            raise ValueError("地图分辨率应在 1..50cm，边长 1..50m")
        self.res = float(resolution_cm)
        self.n = int(size_cm / resolution_cm)
        self.half = self.n // 2
        self.lo = array("f", bytes(4 * self.n * self.n))

    # ------------------------------------------------------------------ 坐标
    def cell(self, x: float, y: float) -> tuple[int, int] | None:
        i, j = math.floor(x / self.res) + self.half, math.floor(y / self.res) + self.half
        return (i, j) if 0 <= i < self.n and 0 <= j < self.n else None

    def center(self, i: int, j: int) -> Point:
        return ((i - self.half + 0.5) * self.res, (j - self.half + 0.5) * self.res)

    def _clamp_cell(self, x: float, y: float) -> tuple[int, int]:
        i, j = math.floor(x / self.res) + self.half, math.floor(y / self.res) + self.half
        return max(0, min(self.n - 1, i)), max(0, min(self.n - 1, j))

    def value(self, i: int, j: int) -> float:
        return self.lo[j * self.n + i]

    def is_occupied(self, i: int, j: int) -> bool:
        return self.lo[j * self.n + i] > OCC_T

    def is_free(self, i: int, j: int) -> bool:
        return self.lo[j * self.n + i] < FREE_T

    def _add(self, i: int, j: int, d: float) -> None:
        k = j * self.n + i
        v = self.lo[k]
        if d < 0 and v > OCC_T:
            d /= 3          # 已经确认的障碍不轻易被擦掉：细小的东西（杯腿、球）常被斜着擦过的射线误判成空地
        self.lo[k] = max(-CLAMP, min(CLAMP, v + d))

    # ------------------------------------------------------------------ 更新
    def integrate_ray(self, x: float, y: float, heading_deg: float, dist: float | None, max_range: float,
                      beam_deg: float = BEAM_DEG) -> None:
        """从 (x, y) 沿 heading 方向测到 dist（None 表示 max_range 以内没东西）。

        超声波是一个锥形波束：两侧各补一条短一点的射线只记空地，扫描时相邻读数之间就不会留缝。"""
        hit = dist is not None and dist < max_range
        length = min(dist if dist is not None else max_range, max_range)
        start = self._clamp_cell(x, y)
        if beam_deg > 0:
            for side in (-beam_deg / 2, beam_deg / 2):
                sx, sy = ray_end(x, y, heading_deg + side, length * 0.9 - self.res)
                for i, j in list(_bresenham(*start, *self._clamp_cell(sx, sy)))[:-1]:
                    self._add(i, j, FREE_HIT / 2)
        ex, ey = ray_end(x, y, heading_deg, length)
        end = self._clamp_cell(ex, ey)
        cells = list(_bresenham(*start, *end))
        for i, j in cells[:-1] if hit else cells:
            self._add(i, j, FREE_HIT)
        if hit:
            self._add(*end, OCC_HIT)

    def integrate_scan(self, pose: tuple[float, float, float], points: Iterable[tuple[float, float | None]],
                       max_range: float) -> int:
        """pose = (x, y, heading)，points = [(相对车头的角度, 距离或 None)]。返回用到的读数个数。"""
        x, y, h = pose
        n = 0
        for angle, dist in points:
            self.integrate_ray(x, y, h + angle, dist, max_range)
            n += 1
        return n

    def clear_disk(self, x: float, y: float, r: float) -> None:
        """车身占过的地方肯定是空的。"""
        c = self.cell(x, y)
        if c is None:
            return
        k = math.ceil(r / self.res)
        for dj in range(-k, k + 1):
            for di in range(-k, k + 1):
                i, j = c[0] + di, c[1] + dj
                if 0 <= i < self.n and 0 <= j < self.n and (di * di + dj * dj) * self.res ** 2 <= r * r:
                    self._add(i, j, FREE_HIT * 2)

    def clear_path(self, a: Point, b: Point, r: float) -> None:
        steps = max(1, math.ceil(math.dist(a, b) / self.res))
        for s in range(steps + 1):
            t = s / steps
            self.clear_disk(a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, r)

    def mark_obstacle(self, x: float, y: float) -> None:
        if (c := self.cell(x, y)) is not None:
            self._add(*c, OCC_HIT * 2)

    # ------------------------------------------------------------------ 统计
    def known_bounds(self) -> tuple[int, int, int, int] | None:
        """探过的格子的范围（i0, j0, i1, j1，含），没有返回 None。"""
        i0 = j0 = self.n
        i1 = j1 = -1
        n = self.n
        for k, v in enumerate(self.lo):
            if v > OCC_T or v < FREE_T:
                i, j = k % n, k // n
                i0, i1, j0, j1 = min(i0, i), max(i1, i), min(j0, j), max(j1, j)
        return None if i1 < 0 else (i0, j0, i1, j1)

    def stats(self) -> dict:
        free = sum(1 for v in self.lo if v < FREE_T)
        occ = sum(1 for v in self.lo if v > OCC_T)
        area = self.res * self.res / 10000
        return {"free_m2": round(free * area, 2), "obstacle_cells": occ}

    # ------------------------------------------------------------------ 规划
    def cost_map(self, hard_cm: float, soft_cm: float) -> tuple[bytearray, bytearray]:
        """返回 (blocked, soft)：blocked=1 不能走；soft=1 离障碍近，代价高。"""
        n = self.n
        blocked, soft = bytearray(n * n), bytearray(n * n)
        kh, ks = math.ceil(hard_cm / self.res), math.ceil(soft_cm / self.res)
        disk = [(di, dj, di * di + dj * dj <= kh * kh) for dj in range(-ks, ks + 1) for di in range(-ks, ks + 1)
                if di * di + dj * dj <= ks * ks]
        for k, v in enumerate(self.lo):
            if v <= OCC_T:
                continue
            i, j = k % n, k // n
            for di, dj, hard in disk:
                a, b = i + di, j + dj
                if 0 <= a < n and 0 <= b < n:
                    if hard:
                        blocked[b * n + a] = 1
                    soft[b * n + a] = 1
        return blocked, soft

    def plan(self, start: Point, goal: Point, hard_cm: float = 12.0, soft_cm: float = 22.0,
             goal_tolerance_cm: float = 0.0) -> list[Point] | None:
        """A*，8 邻接。返回从起点到终点的拐点列表（含起点和终点），找不到返回 None。"""
        n = self.n
        s, g = self.cell(*start), self.cell(*goal)
        if s is None or g is None:
            return None
        blocked, soft = self.cost_map(hard_cm, soft_cm)
        # 车本来就停在这里：起点附近不算挡住，否则贴墙停着就出不来
        k = math.ceil(hard_cm / self.res)
        for dj in range(-k, k + 1):
            for di in range(-k, k + 1):
                a, b = s[0] + di, s[1] + dj
                if 0 <= a < n and 0 <= b < n and not self.is_occupied(a, b):
                    blocked[b * n + a] = 0
        tol = max(0, math.floor(goal_tolerance_cm / self.res))
        goal_cells = {g} if not tol else {
            (g[0] + di, g[1] + dj) for dj in range(-tol, tol + 1) for di in range(-tol, tol + 1)
            if di * di + dj * dj <= tol * tol}
        goal_cells = {c for c in goal_cells if 0 <= c[0] < n and 0 <= c[1] < n and not blocked[c[1] * n + c[0]]}
        if not goal_cells:
            return None

        def h(i: int, j: int) -> float:
            return math.hypot(i - g[0], j - g[1])

        si = s[1] * n + s[0]
        dist = {si: 0.0}
        prev: dict[int, int] = {}
        heap = [(h(*s), 0.0, si)]
        moves = [(1, 0, 1.0), (-1, 0, 1.0), (0, 1, 1.0), (0, -1, 1.0),
                 (1, 1, math.sqrt(2)), (1, -1, math.sqrt(2)), (-1, 1, math.sqrt(2)), (-1, -1, math.sqrt(2))]
        found = None
        while heap:
            _, d, k0 = heapq.heappop(heap)
            if d > dist.get(k0, math.inf):
                continue
            i, j = k0 % n, k0 // n
            if (i, j) in goal_cells:
                found = k0
                break
            for di, dj, step in moves:
                a, b = i + di, j + dj
                if not (0 <= a < n and 0 <= b < n):
                    continue
                k1 = b * n + a
                if blocked[k1]:
                    continue
                if di and dj and (blocked[j * n + a] or blocked[b * n + i]):
                    continue        # 不从两个障碍格的对角缝里钻过去
                v = self.lo[k1]
                c = step * (1.0 + (4.0 if soft[k1] else 0.0) + (0.5 if FREE_T <= v <= OCC_T else 0.0))
                nd = d + c
                if nd < dist.get(k1, math.inf):
                    dist[k1] = nd
                    prev[k1] = k0
                    heapq.heappush(heap, (nd + h(a, b), nd, k1))
        if found is None:
            return None
        cells = [found]
        while cells[-1] != si:
            cells.append(prev[cells[-1]])
        cells.reverse()
        pts = [self.center(k % n, k // n) for k in cells]
        pts[0] = start
        if found == g[1] * n + g[0]:
            pts[-1] = goal
        return self._simplify(pts, blocked, soft)

    def _line_ok(self, a: Point, b: Point, blocked: bytearray, soft: bytearray) -> bool:
        ca, cb = self._clamp_cell(*a), self._clamp_cell(*b)
        for i, j in _bresenham(*ca, *cb):
            k = j * self.n + i
            if blocked[k] or (soft[k] and (i, j) not in (ca, cb)):
                return False
        return True

    def _simplify(self, pts: list[Point], blocked: bytearray, soft: bytearray) -> list[Point]:
        """贪心拉直：能直线到达的拐点之间的点都去掉。"""
        out = [pts[0]]
        i = 0
        while i < len(pts) - 1:
            j = len(pts) - 1
            while j > i + 1 and not self._line_ok(pts[i], pts[j], blocked, soft):
                j -= 1
            out.append(pts[j])
            i = j
        return out

    def frontiers(self, min_cells: int = 3) -> list[tuple[Point, int]]:
        """已知空地和未知区域的交界，按连通块聚成目标点：[(中心, 格数)]，大的在前。"""
        n = self.n
        lo = self.lo
        is_f = bytearray(n * n)
        for k, v in enumerate(lo):
            if v >= FREE_T:
                continue
            i, j = k % n, k // n
            for a, b in ((i + 1, j), (i - 1, j), (i, j + 1), (i, j - 1)):
                if 0 <= a < n and 0 <= b < n and FREE_T <= lo[b * n + a] <= OCC_T:
                    is_f[k] = 1
                    break
        out = []
        seen = bytearray(n * n)
        for k in range(n * n):
            if not is_f[k] or seen[k]:
                continue
            seen[k] = 1
            queue, blob = deque([k]), []
            while queue:
                c = queue.popleft()
                blob.append(c)
                i, j = c % n, c // n
                for a in (i - 1, i, i + 1):
                    for b in (j - 1, j, j + 1):
                        if 0 <= a < n and 0 <= b < n and is_f[b * n + a] and not seen[b * n + a]:
                            seen[b * n + a] = 1
                            queue.append(b * n + a)
            if len(blob) < min_cells:
                continue
            # 一圈扫描留下的边界常是一条长弧：按遍历顺序切成约 1m 一段，每段取中间那格当目标（本身在空地上）
            chunk = max(min_cells, round(100 / self.res))
            for a in range(0, len(blob), chunk):
                part = blob[a:a + chunk]
                if len(part) >= min_cells:
                    mid = part[len(part) // 2]
                    out.append((self.center(mid % n, mid // n), len(part)))
        out.sort(key=lambda t: -t[1])
        return out

    # ------------------------------------------------------------------ 序列化
    def to_dict(self) -> dict:
        q = bytes((max(-127, min(127, round(v * 30))) & 0xFF) for v in self.lo)
        return {"resolution_cm": self.res, "size_cm": self.n * self.res,
                "cells": base64.b64encode(q).decode("ascii")}

    @classmethod
    def from_dict(cls, d: dict) -> OccupancyGrid:
        g = cls(float(d["resolution_cm"]), float(d["size_cm"]))
        raw = base64.b64decode(d["cells"], validate=True)
        if len(raw) != g.n * g.n:
            raise ValueError("地图数据长度不对")
        g.lo = array("f", ((b - 256 if b > 127 else b) / 30 for b in raw))
        return g

    # ------------------------------------------------------------------ 画图
    def render_png(self, pose: tuple[float, float, float] | None = None, path: list[Point] | None = None,
                   places: dict[str, tuple[float, float, float]] | None = None, scale: int = 3,
                   margin_cm: float = 40.0) -> bytes:
        """俯视图：白=空地，黑=障碍，灰=没探过；蓝线=规划路径，红点+短线=小车和朝向，绿点=记住的地点。
        图像上方是 +y（起点车头方向），右边是 +x。"""
        pts = [(pose[0], pose[1])] if pose else []
        pts += list(path or []) + [(p[0], p[1]) for p in (places or {}).values()] + [(0.0, 0.0)]
        kb = self.known_bounds()
        cells = [self._clamp_cell(x, y) for x, y in pts]
        if kb:
            cells += [(kb[0], kb[1]), (kb[2], kb[3])]
        m = math.ceil(margin_cm / self.res)
        i0 = max(0, min(c[0] for c in cells) - m)
        i1 = min(self.n - 1, max(c[0] for c in cells) + m)
        j0 = max(0, min(c[1] for c in cells) - m)
        j1 = min(self.n - 1, max(c[1] for c in cells) + m)
        w, h = (i1 - i0 + 1) * scale, (j1 - j0 + 1) * scale
        img = bytearray(w * h * 3)

        def put(px: int, py: int, rgb: tuple[int, int, int]) -> None:
            if 0 <= px < w and 0 <= py < h:
                o = (py * w + px) * 3
                img[o:o + 3] = bytes(rgb)

        def to_px(x: float, y: float) -> tuple[int, int]:
            return (round((x / self.res + self.half - i0) * scale),
                    round((j1 + 1 - (y / self.res + self.half)) * scale))

        for j in range(j0, j1 + 1):
            for i in range(i0, i1 + 1):
                v = self.lo[j * self.n + i]
                c = (20, 20, 20) if v > OCC_T else (250, 250, 250) if v < FREE_T else (170, 170, 170)
                if (i - self.half) % round(100 / self.res) == 0 or (j - self.half) % round(100 / self.res) == 0:
                    c = (max(0, c[0] - 18), max(0, c[1] - 18), max(0, c[2] - 18))     # 1m 网格线
                for dy in range(scale):
                    for dx in range(scale):
                        put((i - i0) * scale + dx, (j1 - j) * scale + dy, c)

        def dot(x: float, y: float, r: int, rgb: tuple[int, int, int]) -> None:
            cx, cy = to_px(x, y)
            for dy in range(-r, r + 1):
                for dx in range(-r, r + 1):
                    if dx * dx + dy * dy <= r * r:
                        put(cx + dx, cy + dy, rgb)

        def seg(a: Point, b: Point, rgb: tuple[int, int, int]) -> None:
            n = max(1, round(math.dist(to_px(*a), to_px(*b))))
            for s in range(n + 1):
                t = s / n
                dot(a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, 0, rgb)

        dot(0, 0, 2, (240, 150, 0))
        if path:
            for a, b in itertools.pairwise(path):
                seg(a, b, (40, 90, 220))
        for x, y, _ in (places or {}).values():
            dot(x, y, 3, (30, 160, 60))
        if pose:
            x, y, hd = pose
            seg((x, y), ray_end(x, y, hd, 15), (210, 30, 30))
            dot(x, y, 3, (210, 30, 30))
        rows = [bytes(img[r * w * 3:(r + 1) * w * 3]) for r in range(h)]
        return encode_png(w, h, rows)
