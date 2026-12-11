"""占用栅格与路径规划。"""

import itertools
import math

import pytest

from wyvern_ai import vision
from wyvern_ai.camera import Image
from wyvern_ai.mapping import OccupancyGrid, _bresenham


def wall(g, x0, y0, x1, y1, step=2.0):
    n = max(1, round(math.dist((x0, y0), (x1, y1)) / step))
    for k in range(n + 1):
        g.mark_obstacle(x0 + (x1 - x0) * k / n, y0 + (y1 - y0) * k / n)
        g.mark_obstacle(x0 + (x1 - x0) * k / n, y0 + (y1 - y0) * k / n)


def test_bresenham_endpoints():
    pts = list(_bresenham(0, 0, 5, 2))
    assert pts[0] == (0, 0) and pts[-1] == (5, 2) and len(pts) == 6


def test_ray_marks_free_then_hit():
    g = OccupancyGrid()
    for _ in range(3):
        g.integrate_ray(0, 0, 0, 100, 250)          # 正前方 100cm 有东西
    assert g.is_free(*g.cell(0, 50))
    assert g.is_occupied(*g.cell(0, 100))
    assert not g.is_free(*g.cell(0, 130)) and not g.is_occupied(*g.cell(0, 130))


def test_no_echo_only_clears():
    g = OccupancyGrid()
    for _ in range(3):
        g.integrate_ray(0, 0, 90, None, 200)        # 右边 200cm 内没东西
    assert g.is_free(*g.cell(150, 0))
    assert g.stats()["obstacle_cells"] == 0


def test_plan_goes_around_wall():
    g = OccupancyGrid()
    wall(g, -60, 50, 60, 50)
    path = g.plan((0, 0), (0, 100))
    assert path is not None and path[0] == (0, 0) and path[-1] == (0, 100)
    # 拐点绕到了墙的一侧，路线上没有任何一点穿过墙
    assert max(abs(x) for x, _ in path) > 60
    for (ax, ay), (bx, by) in itertools.pairwise(path):
        for k in range(21):
            x, y = ax + (bx - ax) * k / 20, ay + (by - ay) * k / 20
            assert not g.is_occupied(*g.cell(x, y))


def test_plan_straight_when_free():
    assert OccupancyGrid().plan((0, 0), (100, 100)) == [(0, 0), (100, 100)]


def test_plan_fails_when_enclosed():
    g = OccupancyGrid()
    for a, b in (((-40, -40), (40, -40)), ((40, -40), (40, 40)), ((40, 40), (-40, 40)), ((-40, 40), (-40, -40))):
        wall(g, *a, *b)
    assert g.plan((0, 0), (200, 0)) is None


def test_goal_on_obstacle_uses_tolerance():
    g = OccupancyGrid()
    wall(g, -20, 100, 20, 100)
    assert g.plan((0, 0), (0, 100)) is None
    path = g.plan((0, 0), (0, 100), goal_tolerance_cm=35)
    assert path is not None and math.dist(path[-1], (0, 100)) <= 35


def test_start_next_to_wall_can_leave():
    g = OccupancyGrid()
    wall(g, -50, 8, 50, 8)                          # 墙就在车头前 8cm
    assert g.plan((0, 0), (0, -100)) is not None


def test_frontiers_after_one_scan():
    g = OccupancyGrid()
    for a in range(-80, 81, 10):
        g.integrate_ray(0, 0, a, None, 150)
    fr = g.frontiers()
    assert len(fr) > 2 and sum(1 for p, _ in fr if math.hypot(*p) > 100) >= 2
    assert all(g.is_free(*g.cell(*p)) for p, _ in fr)      # 目标点本身在已知空地上


def test_roundtrip_and_errors():
    g = OccupancyGrid(resolution_cm=10, size_cm=400)
    wall(g, 0, 50, 50, 50)
    g.integrate_ray(0, 0, 0, None, 100)
    again = OccupancyGrid.from_dict(g.to_dict())
    assert again.n == g.n and again.is_occupied(*again.cell(25, 50)) and again.is_free(*again.cell(0, 20))
    bad = g.to_dict()
    bad["cells"] = bad["cells"][:-8]
    with pytest.raises(ValueError, match="长度"):
        OccupancyGrid.from_dict(bad)
    with pytest.raises(ValueError, match="分辨率"):
        OccupancyGrid(resolution_cm=0.1)


def test_render_png_is_readable():
    g = OccupancyGrid()
    wall(g, -30, 60, 30, 60)
    png = g.render_png(pose=(0, 0, 0), path=[(0, 0), (50, 100)], places={"门口": (50, 100, 0)})
    frame = vision.decode(Image("image/png", png))
    assert frame.width > 30 and frame.height > 30
    assert vision.find_color(frame, "red") is not None        # 小车
    assert vision.find_color(frame, "green") is not None      # 地点
