"""仿真场景：内置场景、JSON 自定义、超声波和摄像头看到场景里的东西。"""

import json

import pytest

from wyvern_ai import vision, world
from wyvern_ai.camera import SimCamera
from wyvern_ai.sim import SimCar


@pytest.mark.parametrize("name", list(world.BUILTIN))
def test_builtin_worlds_are_valid(name):
    w = world.load(name)
    assert w.name == name and w.description
    assert len(w.segments()) >= 4
    again = world.World.from_dict(json.loads(json.dumps(w.to_dict())))
    assert again.segments() == w.segments() and again.line == w.line


def test_default_sim_world_unchanged():
    # 不给场景时与以前一样：3m 空房间，正前方墙 150cm，起点压在线上
    s = SimCar()
    assert s.distance() == pytest.approx(150.0)
    assert s._line_sensors()[1]


def test_sonar_sees_furniture(clock):
    s = SimCar(clock=clock, world=world.load("maze"))
    assert s.distance() == pytest.approx(57.0)      # 迷宫第一道内墙在 y=57


def test_world_without_line_has_no_line_signal(clock):
    s = SimCar(clock=clock, world=world.load("maze"))
    assert s._line_sensors() == (False, False, False)


def test_camera_sees_coloured_objects(clock):
    s = SimCar(clock=clock, world=world.load("living-room"))
    frame = vision.decode(SimCamera(s).capture())
    blue = vision.find_color(frame, "blue")
    assert blue is not None and blue.bearing_deg == pytest.approx(-28, abs=2)
    assert blue.distance_cm == pytest.approx(165, abs=15)
    assert vision.find_color(frame, "red") is None      # 红杯子被茶几挡住


def test_low_objects_do_not_hide_wall_behind(clock):
    # 球只有 16cm 高：正对着球时，球上方还能看到后面的沙发
    s = SimCar(clock=clock, world=world.load("living-room"))
    s.heading = 360 - 28
    frame = vision.decode(SimCamera(s).capture())
    det = vision.find_color(frame, "blue")
    assert det is not None and det.bbox[1] > 0.3


def test_load_custom_file(tmp_path):
    w = world.load("room").to_dict()
    w["cylinders"] = [{"x": 50, "y": 50, "r": 5, "color": [200, 30, 30], "name": "杯子"}]
    f = tmp_path / "w.json"
    f.write_text(json.dumps(w), encoding="utf-8")
    loaded = world.load(str(f))
    assert loaded.objects()[0]["name"] == "杯子"


@pytest.mark.parametrize(("patch", "msg"), [
    ({"room": [10, 10, 100, 100]}, "起点"),
    ({"boxes": [{"x": 0, "y": 0, "w": 10, "d": 10, "color": [1, 2, 3]}]}, "压住了起点"),
    ({"cylinders": [{"x": 50, "y": 50, "r": 5, "color": [300, 0, 0]}]}, "颜色"),
    ({"boxes": [{"x": 50, "y": 50, "w": "x", "d": 10, "color": [1, 2, 3]}]}, "数字"),
    ({"wall_colors": [[1, 2, 3]]}, "4 个颜色"),
])
def test_invalid_world_file(tmp_path, patch, msg):
    w = {**world.load("room").to_dict(), **patch}
    f = tmp_path / "bad.json"
    f.write_text(json.dumps(w), encoding="utf-8")
    with pytest.raises(ValueError, match=msg):
        world.load(str(f))


def test_unknown_world_name():
    with pytest.raises(ValueError, match="living-room"):
        world.load("nope")
