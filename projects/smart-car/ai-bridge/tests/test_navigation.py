"""建图导航、地点、探索：在模拟器场景里跑（FakeClock，瞬间完成）。"""

import json
import math

import pytest

from wyvern_ai import world
from wyvern_ai.motion import Calibration, Motion
from wyvern_ai.navigation import MapError, Navigator
from wyvern_ai.sim import SimCar

BASIC = {"ultrasonic": True, "encoders": False, "battery": False, "servo": False, "line": False, "ws": False}


def make(clock, name="living-room", features=None, path=None):
    car = SimCar(clock=clock, world=world.load(name), **({"features": dict(features)} if features else {}))
    m = Motion(car, Calibration(speed=60, cm_per_s=30.0, deg_per_s=120.0), clock)
    return car, m, Navigator(m, path)


def test_look_around_with_servo(clock):
    car, _m, nav = make(clock)
    r = nav.look_around()
    assert r.ok and r.extra["readings"] == 68          # 4 次扫描 × 17 个点：最后转回原朝向再扫一次用来校正
    assert nav.grid.stats()["free_m2"] > 3
    # 正前方 300cm 是北墙，超出建图距离：只记空地；正左方的西墙（200cm）记成障碍
    assert nav.grid.is_free(*nav.grid.cell(0, 150))
    assert any(nav.grid.is_occupied(*nav.grid.cell(-200, y)) for y in (-3, 1))
    assert car.pose()["heading"] % 360 == pytest.approx(0, abs=1)     # 转了一整圈回到原来的朝向


def test_look_around_fixed_sonar(clock):
    _car, _m, nav = make(clock, features=BASIC)
    r = nav.look_around()
    assert r.ok and r.extra["readings"] == 12


def test_no_sonar_cannot_map(clock):
    _car, _m, nav = make(clock, features={**BASIC, "ultrasonic": False})
    assert not nav.look_around().ok


def test_navigate_through_maze(clock):
    car, _m, nav = make(clock, "maze")
    nav.look_around()
    r = nav.navigate_to(195, 195)
    assert r.ok, r.to_dict()
    p = car.pose()
    assert math.dist((p["x"], p["y"]), (195, 195)) < 8
    assert r.replans >= 1                    # 路上被内墙挡过，重新规划过
    assert len(nav.last_path) >= 2


def test_navigate_timed_car(clock):
    # 没有码盘：按时间估算，照样能绕过茶几到对面
    car, _m, nav = make(clock, features={**BASIC, "servo": True})
    nav.look_around()
    r = nav.navigate_to(170, 195)
    assert r.ok, r.to_dict()
    p = car.pose()
    assert math.dist((p["x"], p["y"]), (170, 195)) < 25


def test_goal_next_to_obstacle_stops_nearby(clock):
    car, _m, nav = make(clock, "maze")
    nav.look_around()
    r = nav.navigate_to(212, 212)            # 杯子就在 (220, 220)
    assert r.ok and r.detail
    p = car.pose()
    assert math.dist((p["x"], p["y"]), (220, 220)) > 12


def test_unreachable_goal(clock):
    _car, _m, nav = make(clock)
    for x in range(-500, 500, 4):            # 在地图上画两道横贯整张图的墙，把目标封在另一边
        nav.grid.mark_obstacle(x, 80)
        nav.grid.mark_obstacle(x, 80)
    for y in range(-500, 500, 4):
        nav.grid.mark_obstacle(80, y)
        nav.grid.mark_obstacle(80, y)
    r = nav.navigate_to(200, 200)
    assert not r.ok and r.result == "unreachable"


def test_out_of_map(clock):
    _car, _m, nav = make(clock)
    assert nav.navigate_to(9000, 0).result == "unreachable"


def test_budget_stops_navigation(clock):
    _car, _m, nav = make(clock, "maze")
    used = []

    def budget(s):
        used.append(s)
        return "超过上限" if sum(used) > 5 else None

    r = nav.navigate_to(195, 195, budget=budget)
    assert not r.ok and r.result == "budget" and r.detail == "超过上限"


def test_abort_stops_navigation(clock):
    _car, m, nav = make(clock)
    m.abort.set()
    assert nav.navigate_to(100, 100).result == "aborted"
    assert nav.look_around().result == "aborted"


def test_places(clock, tmp_path):
    f = tmp_path / "map.json"
    car, m, nav = make(clock, path=f)
    nav.look_around()
    m.turn(-90)
    m.move(60)
    spot = nav.remember("门口")
    assert spot["x_cm"] == pytest.approx(-60, abs=3)
    r = nav.go_to_place("home")
    assert r.ok and r.extra["place"] == "起点"
    assert math.hypot(car.pose()["x"], car.pose()["y"]) < 5
    r = nav.go_to_place("门口")
    assert r.ok
    assert car.pose()["heading"] == pytest.approx(270, abs=6)      # 转回记住时的朝向
    assert nav.go_to_place("厨房").result == "unknown_place"
    # 存进文件，重新加载还在
    saved = json.loads(f.read_text(encoding="utf-8"))
    assert "门口" in saved["places"]
    again = Navigator(m, f)
    assert "门口" in again.places and again.grid.stats() == nav.grid.stats()
    assert again.forget("门口") and not again.forget("门口")


def test_place_limits(clock):
    _car, _m, nav = make(clock)
    with pytest.raises(ValueError, match="不能为空"):
        nav.remember("  ")
    for k in range(32):
        nav.remember(f"p{k}")
    with pytest.raises(ValueError, match="最多"):
        nav.remember("one-more")
    nav.remember("p3")                       # 覆盖已有的不受上限影响


@pytest.mark.parametrize("content", ["{", "[]", '{"grid": {"resolution_cm": 5, "size_cm": 1000, "cells": "AA=="}}',
                                     '{"grid": 1}'])
def test_corrupt_map_file(clock, tmp_path, content):
    f = tmp_path / "map.json"
    f.write_text(content, encoding="utf-8")
    with pytest.raises(MapError, match="删掉"):
        make(clock, path=f)


def test_bad_place_in_file(clock, tmp_path):
    _car, m, nav = make(clock, path=tmp_path / "m.json")
    nav.save()
    data = json.loads((tmp_path / "m.json").read_text(encoding="utf-8"))
    data["places"] = {"x": [0, "a", 0]}
    (tmp_path / "m.json").write_text(json.dumps(data), encoding="utf-8")
    with pytest.raises(MapError):
        Navigator(m, tmp_path / "m.json")


def test_explore_maps_the_room(clock):
    _car, _m, nav = make(clock)
    r = nav.explore(600)
    assert r.ok and r.extra["rounds"] >= 2
    assert r.extra["free_m2"] > 8           # 客厅 20m²，去掉家具和看不到的角落
    s = nav.summary()
    assert s["explored_box_cm"]["x"][0] < -150 and s["explored_box_cm"]["x"][1] > 200


def test_clear_keeps_places(clock):
    _car, _m, nav = make(clock)
    nav.look_around()
    nav.remember("这里")
    nav.clear()
    assert nav.grid.stats()["free_m2"] == 0 and "这里" in nav.places


def test_view_for_web(clock):
    _car, _m, nav = make(clock)
    nav.look_around()
    v = nav.view()
    assert {"cells", "resolution_cm", "size_cm", "places", "path"} <= set(v)
