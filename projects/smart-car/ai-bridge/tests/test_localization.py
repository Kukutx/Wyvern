"""位置校正：扫描和地图比对，修正码盘打滑、按时间估算带来的朝向误差。"""

import math

import pytest

from wyvern_ai import world
from wyvern_ai.mapping import OccupancyGrid
from wyvern_ai.motion import Calibration, Motion
from wyvern_ai.navigation import Navigator
from wyvern_ai.sim import SimCar

FULL = {"ultrasonic": True, "encoders": True, "battery": False, "servo": True, "line": False, "ws": False}
CALIB = Calibration(speed=60, cm_per_s=30.0, deg_per_s=120.0)


def heading_error(car, m):
    _x, _y, h = m.pose()["xyh"]
    return (h - car.pose()["heading"] + 180) % 360 - 180


def tour(clock, slip, relocalize, scene="living-room", features=FULL):
    car = SimCar(clock=clock, world=world.load(scene), features=dict(features), turn_slip=slip)
    m = Motion(car, CALIB, clock)
    nav = Navigator(m, relocalize=relocalize)
    worst = 0.0
    nav.look_around()
    for move, turn in [(60, 90), (0, -135), (50, 45), (0, 180), (40, 0)]:
        if turn:
            m.turn(turn)
        if move:
            m.move(move)
        nav.look_around()
        worst = max(worst, abs(heading_error(car, m)))
    return worst, nav


def test_motion_pose_fix_composes_and_resets(clock):
    car = SimCar(clock=clock, features=dict(FULL))
    m = Motion(car, CALIB, clock)
    m.move(100)                                   # 里程计 (0, 100, 0)
    m.correct_pose(0, 0, 90, (0, 0))              # 绕原点顺时针转 90°：车头 +y 变成 +x
    x, y, h = m.pose()["xyh"]
    assert (x, y, h) == pytest.approx((100, 0, 90), abs=0.5)
    m.correct_pose(5, -5, -90, (100, 0))          # 绕车的位置转回来，再平移
    x, y, h = m.pose()["xyh"]
    assert (x, y, h % 360) == pytest.approx((105, -5, 0), abs=0.5)
    m.reset_pose()
    assert m.pose_fix == (0.0, 0.0, 0.0)


def test_match_recovers_rotation_and_shift():
    # 一个 4m × 3m 的房间，墙按 5cm 一个点画满
    grid = OccupancyGrid()
    walls = [((-200, -100), (200, -100)), ((200, -100), (200, 200)),
             ((200, 200), (-200, 200)), ((-200, 200), (-200, -100))]
    for (x0, y0), (x1, y1) in walls:
        steps = int(math.dist((x0, y0), (x1, y1)) / 5)
        for k in range(steps + 1):
            grid.mark_obstacle(x0 + (x1 - x0) * k / steps, y0 + (y1 - y0) * k / steps)
    car = SimCar(features=dict(FULL), walls=[(a[0], a[1], b[0], b[1]) for a, b in walls])
    true = (12.0, 30.0, 0.0)
    car.x, car.y, car.heading = true
    # 车以为自己在 (17, 25)、朝向 6°：同样的读数从错的位置画出去
    belief = (17.0, 25.0, 6.0)
    rays = [(belief[0], belief[1], belief[2] + a, car.distance(a)) for a in range(-180, 180, 12)]
    fix = grid.match(rays, belief[:2], 400.0)
    assert fix is not None
    assert fix["dh"] == pytest.approx(-6, abs=1) and fix["hits"] == 30
    m = Motion(SimCar(features={**FULL, "encoders": False}), CALIB)
    m._dr = list(belief)                          # 没有码盘时用推算位置：直接设成“以为的位置”
    m.correct_pose(fix["dx"], fix["dy"], fix["dh"], belief[:2])
    x, y, h = m.pose()["xyh"]
    assert math.dist((x, y), true[:2]) < 6
    assert abs((h - true[2] + 180) % 360 - 180) <= 1


def test_match_declines_without_evidence():
    grid = OccupancyGrid()
    assert grid.match([(0, 0, a, 100.0) for a in range(0, 360, 30)], (0, 0), 250.0) is None   # 地图是空的
    for k in range(40):
        grid.mark_obstacle(-100 + k * 5, 150)
    assert grid.match([(0, 0, 0, 150.0), (0, 0, 10, 152.0)], (0, 0), 250.0) is None          # 读数太少
    assert grid.match([(0, 0, a, None) for a in range(0, 360, 10)], (0, 0), 250.0) is None    # 都没测到东西


def test_no_correction_when_odometry_is_right(clock):
    worst, nav = tour(clock, slip=0.0, relocalize=True)
    assert worst == pytest.approx(0, abs=0.5)
    assert nav.motion.pose_fix == (0.0, 0.0, 0.0)
    assert "pose_fix" not in nav.summary()


@pytest.mark.parametrize("scene", ["living-room", "maze"])
def test_slipping_wheels_are_corrected(clock, scene):
    drift, _ = tour(clock, slip=0.03, relocalize=False, scene=scene)
    worst, nav = tour(type(clock)(), slip=0.03, relocalize=True, scene=scene)
    assert drift > 40                              # 不校正：转了七圈多，朝向误差越积越大
    assert worst < 20                              # 校正后每看一圈就拉回来
    assert "pose_fix" in nav.summary()


def test_look_around_reports_fixes(clock):
    car = SimCar(clock=clock, world=world.load("living-room"), features=dict(FULL), turn_slip=0.03)
    nav = Navigator(Motion(car, CALIB, clock))
    r = nav.look_around()
    assert r.ok and r.extra["pose_fixes"]
    fix = r.extra["pose_fixes"][-1]
    assert fix["score"] > fix["before"] and fix["hits"] >= 8
