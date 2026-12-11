"""组合能力接进工具箱：按能力出现、参数校验、每轮上限、事件描述。"""

import json

import pytest

from wyvern_ai import world
from wyvern_ai.camera import SimCamera
from wyvern_ai.car import FakeClock
from wyvern_ai.motion import Calibration, Motion
from wyvern_ai.navigation import Navigator
from wyvern_ai.runtime import Settings, build, describe_event, sim_toolbox
from wyvern_ai.sim import SimCar
from wyvern_ai.skills import NavigationSkill, VisionSkill
from wyvern_ai.tools import Toolbox, ToolEvent
from wyvern_ai.vision import Eye

BASIC = {"ultrasonic": True, "encoders": False, "battery": False, "servo": False, "line": False, "ws": False}


def call(box, tool, **args):
    return json.loads(box.call(tool, args).text)


def names(box):
    return {s["name"] for s in box.specs}


@pytest.fixture
def box():
    return sim_toolbox("living-room", FakeClock())[1]


def test_specs_follow_capabilities(clock):
    full = sim_toolbox("room", clock)[1]
    assert {"look_around", "navigate_to", "explore", "get_map", "remember_place", "go_to_place",
            "find_object", "approach_object"} <= names(full)
    # 没有超声波、没有摄像头：只剩地点
    car = SimCar(clock=clock, features={**BASIC, "ultrasonic": False})
    m = Motion(car, Calibration(), clock)
    bare = Toolbox(m, skills=[NavigationSkill(Navigator(m))])
    extra = names(bare) - {"move", "turn", "go_to", "drive", "stop", "get_status", "get_pose", "reset_pose", "wait"}
    assert extra == {"remember_place", "go_to_place", "forget_place"}


def test_skill_specs_are_strict_compatible(box):
    for spec in box.specs:
        p = spec["parameters"]
        assert p["type"] == "object" and p["additionalProperties"] is False
        assert set(p["required"]) == set(p["properties"]), spec["name"]


def test_navigate_and_places_through_toolbox(box):
    assert call(box, "look_around", speed=60)["ok"]
    r = call(box, "navigate_to", x=170, y=195, speed=60)
    assert r["ok"] and r["result"] == "done"
    assert call(box, "remember_place", name="茶几后面")["ok"]
    assert call(box, "go_to_place", name="起点", speed=60)["ok"]
    r = call(box, "go_to_place", name="茶几后面", speed=60)
    assert r["ok"] and r["place"] == "茶几后面"
    m = call(box, "get_map")
    assert m["ok"] and "茶几后面" in m["places"]
    assert box.call("get_map", {}).images[0].media_type == "image/png"
    assert call(box, "forget_place", name="茶几后面")["ok"]
    assert not call(box, "forget_place", name="茶几后面")["ok"]


def test_vision_through_toolbox(box):
    r = call(box, "find_object", color="blue")
    assert r["found"] and r["bearing_deg"] < 0
    assert call(box, "find_object", color="red") == {"ok": True, "found": False, "color": "red"}
    r = call(box, "approach_object", color="blue", stop_cm=30, speed=60)
    assert r["ok"] and r["result"] == "done"


@pytest.mark.parametrize(("name", "args", "msg"), [
    ("navigate_to", {"x": 9999, "y": 0, "speed": 60}, "超出范围"),
    ("navigate_to", {"x": float("nan"), "y": 0, "speed": 60}, "有限"),
    ("navigate_to", {"x": True, "y": 0, "speed": 60}, "数字"),
    ("explore", {"seconds": 1, "speed": 60}, "超出范围"),
    ("remember_place", {"name": "  "}, "非空"),
    ("remember_place", {"name": "x" * 41}, "最长"),
    ("remember_place", {"name": "a\nb"}, "控制字符"),
    ("approach_object", {"color": "pink", "stop_cm": 25, "speed": 60}, "可选"),
    ("approach_object", {"color": "red", "stop_cm": 5, "speed": 60}, "超出范围"),
])
def test_bad_arguments_are_rejected(box, name, args, msg):
    r = json.loads(box.call(name, args).text)
    assert not r["ok"] and msg in r["error"]


def test_speed_is_clamped_not_rejected(box):
    assert call(box, "go_to_place", name="home", speed=999)["ok"]


def test_motion_budget_applies(box):
    box.motion_s = 59.5
    r = call(box, "navigate_to", x=170, y=195, speed=60)
    assert not r["ok"] and r["result"] == "budget"


def test_abort_blocks_skill_motion(box):
    box.motion.abort.set()
    for name, args in (("navigate_to", {"x": 50, "y": 50, "speed": 60}), ("look_around", {"speed": 60}),
                       ("approach_object", {"color": "blue", "stop_cm": 25, "speed": 60})):
        assert "手动停车" in json.loads(box.call(name, args).text)["error"]
    assert call(box, "get_map")["ok"]                     # 只读的照样能用


def test_no_sonar_map_tools_unsupported(clock):
    car = SimCar(clock=clock, features={**BASIC, "ultrasonic": False})
    m = Motion(car, Calibration(), clock)
    bare = Toolbox(m, skills=[NavigationSkill(Navigator(m))])
    r = call(bare, "get_map")
    assert not r["ok"] and "不支持" in r["error"]


@pytest.mark.parametrize(("name", "args", "result", "text"), [
    ("navigate_to", {"x": 1, "y": 2}, {"ok": False, "result": "unreachable"}, "按地图过不去"),
    ("approach_object", {"color": "red", "stop_cm": 25}, {"ok": False, "result": "not_found"}, "红色"),
    ("find_object", {"color": "blue"}, {"ok": True, "found": True, "bearing_deg": -3, "distance_cm": 80}, "-3°"),
    ("remember_place", {"name": "门口"}, {"ok": True}, "门口"),
    ("explore", {"seconds": 30}, {"ok": True}, "探索"),
])
def test_describe_new_tools(name, args, result, text):
    assert text in describe_event(ToolEvent(name, args, result))


def test_runtime_wires_skills(tmp_path):
    rt = build(Settings(car="sim", world="living-room", map=str(tmp_path / "m.json")), with_provider=False)
    kinds = {type(s) for s in rt.toolbox.skills}
    assert kinds == {NavigationSkill, VisionSkill}
    rt.toolbox.call("remember_place", {"name": "起点旁"})
    assert (tmp_path / "m.json").exists()


def test_runtime_bad_world_or_map(tmp_path):
    with pytest.raises(SystemExit, match="没有这个场景"):
        build(Settings(car="sim", world="nope"), with_provider=False)
    bad = tmp_path / "m.json"
    bad.write_text("{", encoding="utf-8")
    with pytest.raises(SystemExit, match="地图文件"):
        build(Settings(car="sim", map=str(bad)), with_provider=False)


def test_real_camera_uses_configured_geometry(clock):
    class Cam:
        def capture(self):
            raise AssertionError("不该拍照")

    from wyvern_ai.runtime import make_skills

    s = Settings(car="sim", camera_fov=66, camera_height=12, map="none")
    car = SimCar(clock=clock, world=world.load("room"))
    skills = make_skills(s, Motion(car, Calibration(), clock), Cam())
    eye = next(sk.eye for sk in skills if isinstance(sk, VisionSkill))
    assert (eye.fov_deg, eye.height_cm) == (66, 12)
    sim_eye = next(sk.eye for sk in make_skills(s, Motion(car, Calibration(), clock), SimCamera(car))
                   if isinstance(sk, VisionSkill))
    assert (sim_eye.fov_deg, sim_eye.height_cm) == (60, 8)
    assert isinstance(Eye(Cam()), Eye)
