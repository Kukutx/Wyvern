import json

import pytest

from wyvern_ai import tools
from wyvern_ai.camera import SimCamera
from wyvern_ai.car import CarInfo
from wyvern_ai.sim import SimCar
from wyvern_ai.tools import Toolbox, build_specs


def call(toolbox, name, **args):
    return json.loads(toolbox.call(name, args).text)


def names(specs):
    return {s["name"] for s in specs}


def test_specs_follow_capabilities():
    basic = names(build_specs(CarInfo()))
    assert {"move", "turn", "go_to", "drive", "stop", "get_status", "get_pose", "wait"} <= basic
    assert not basic & {"scan", "follow_line", "look"}
    full = names(build_specs(SimCar().info(), has_camera=True))
    assert {"scan", "follow_line", "look"} <= full


def test_specs_are_strict_compatible():
    for spec in build_specs(SimCar().info(), has_camera=True):
        p = spec["parameters"]
        assert p["type"] == "object" and p["additionalProperties"] is False
        assert set(p["required"]) == set(p["properties"])


def test_spec_text_reflects_accuracy():
    move_basic = next(s for s in build_specs(CarInfo()) if s["name"] == "move")
    move_full = next(s for s in build_specs(SimCar().info()) if s["name"] == "move")
    assert "估算" in move_basic["description"] and "闭环" in move_full["description"]


def test_move_and_status(toolbox):
    r = call(toolbox, "move", distance_cm=30, speed=60)
    assert r["ok"] and r["result"] == "done"
    s = call(toolbox, "get_status")
    assert s["car"]["distance_cm"] == pytest.approx(120.0, abs=0.5)
    assert s["car"]["battery"] == "ok"


def test_out_of_range_is_rejected_not_clamped(toolbox, sim):
    """超范围直接拒绝并说明范围，不悄悄改成 300cm 去执行。"""
    r = call(toolbox, "move", distance_cm=99999, speed=60)
    assert r["ok"] is False and "-300..300" in r["error"]
    assert (sim.x, sim.y) == (0, 0)


@pytest.mark.parametrize("bad", [float("nan"), float("inf"), "nan", "-inf", True, None, [], {}, "abc", 10**400])
def test_non_finite_or_wrong_type_is_rejected(toolbox, sim, bad):
    for name, key, args in [("move", "distance_cm", {"speed": 60}), ("turn", "degrees", {"speed": 60}),
                            ("go_to", "x", {"y": 0, "speed": 60}), ("wait", "seconds", {})]:
        r = call(toolbox, name, **{key: bad}, **args)
        assert r["ok"] is False and "参数错误" in r["error"], (name, bad, r)
    assert (sim.x, sim.y) == (0, 0)


def test_numeric_strings_are_accepted(basic_toolbox):
    """本地小模型常把数字写成字符串，能解析就照常执行。"""
    assert call(basic_toolbox, "move", distance_cm="10", speed="60")["ok"]


def test_speed_is_optional_for_lenient_models(basic_toolbox):
    assert call(basic_toolbox, "move", distance_cm=10)["ok"]


def test_drive_validates_args(basic_toolbox):
    r = call(basic_toolbox, "drive", x=0, y=500, speed=60, duration_ms=500)
    assert r["ok"] is False and "y=500" in r["error"]
    r = call(basic_toolbox, "drive", x=0, y=50, speed=60, duration_ms=50)
    assert r["ok"] is False and "100..5000" in r["error"]
    r = call(basic_toolbox, "drive", x=0, y=50, speed=5, duration_ms=100)   # 速度档只取最近的边界
    assert r["ok"] and r["elapsed_ms"] == 100


def test_scan_rejects_nan_but_clamps_range(toolbox):
    """扫描时车不动，角度超出舵机范围就收紧；但 NaN 和错误类型照样拒绝。"""
    r = call(toolbox, "scan", from_deg=-60, to_deg=float("nan"), step_deg=20)
    assert r["ok"] is False and "to_deg" in r["error"]
    r = call(toolbox, "scan", from_deg=-60, to_deg=60, step_deg=None)
    assert r["ok"] is False and "step_deg" in r["error"]
    assert call(toolbox, "scan", from_deg=-60, to_deg=60, step_deg=-20)["ok"]


def test_args_must_be_object(toolbox):
    r = json.loads(toolbox.call("move", ["distance_cm", 10]).text)
    assert r["ok"] is False and "JSON 对象" in r["error"]


def test_unexpected_error_stops_car_and_reports(toolbox, monkeypatch):
    stops = []
    monkeypatch.setattr(toolbox.motion, "move", lambda *a, **k: 1 / 0)
    real_stop = toolbox.motion.car.stop
    monkeypatch.setattr(toolbox.motion.car, "stop", lambda: stops.append(1) or real_stop())
    r = call(toolbox, "move", distance_cm=10, speed=60)
    assert r["ok"] is False and "内部错误" in r["error"] and "ZeroDivisionError" in r["error"]
    assert stops


def test_bad_args_return_error(toolbox):
    r = call(toolbox, "move")
    assert r["ok"] is False and "参数错误" in r["error"]
    r = call(toolbox, "fly")
    assert r["ok"] is False


def test_unsupported_tool_on_basic_car(basic_toolbox):
    r = call(basic_toolbox, "follow_line", seconds=5, speed=40)
    assert r["ok"] is False and "不支持" in r["error"]
    r = call(basic_toolbox, "look")
    assert r["ok"] is False and "摄像头" in r["error"]


def test_motion_budget(basic_toolbox):
    basic_toolbox.new_turn()
    for _ in range(10):                # 原地转 720° = 6 秒，10 次正好 60 秒
        assert call(basic_toolbox, "turn", degrees=720, speed=60)["ok"]
    r = call(basic_toolbox, "turn", degrees=720, speed=60)
    assert r["ok"] is False and "上限" in r["error"]


def test_call_limit(toolbox):
    toolbox.new_turn()
    assert all(call(toolbox, "get_status")["ok"] for _ in range(tools.MAX_TOOL_CALLS_PER_TURN))
    r = call(toolbox, "get_status")
    assert r["ok"] is False and str(tools.MAX_TOOL_CALLS_PER_TURN) in r["error"]
    toolbox.new_turn()                    # 新一轮重新计数
    assert call(toolbox, "get_status")["ok"] is True


def test_abort_blocks_remaining_actions(toolbox, motion):
    toolbox.new_turn()
    motion.emergency_stop()
    for name, args in [("move", {"distance_cm": 10, "speed": 60}), ("go_to", {"x": 0, "y": 10, "speed": 60}),
                       ("scan", {"from_deg": -60, "to_deg": 60, "step_deg": 20})]:
        r = call(toolbox, name, **args)
        assert r["ok"] is False and "手动停车" in r["error"]
    toolbox.new_turn()                 # 下一句指令恢复
    assert call(toolbox, "move", distance_cm=10, speed=60)["ok"]


def test_wait(toolbox, clock):
    t0 = clock.now()
    call(toolbox, "wait", seconds=3)
    assert clock.now() - t0 == 3


def test_go_to_and_pose(toolbox, sim):
    r = call(toolbox, "go_to", x=-50, y=50, speed=60)
    assert r["ok"] and r["pose"]["source"] == "odometry"
    assert r["pose"]["x_cm"] == pytest.approx(-50, abs=3) and r["pose"]["y_cm"] == pytest.approx(50, abs=3)
    p = call(toolbox, "get_pose")
    assert p["heading_deg"] == pytest.approx(315, abs=3)
    p = call(toolbox, "reset_pose")
    assert (p["x_cm"], p["y_cm"]) == (0, 0)


def test_go_to_too_far(toolbox):
    r = call(toolbox, "go_to", x=0, y=1000, speed=60)
    assert r["ok"] is False and "上限" in r["error"]


def test_go_to_warns_when_estimate_unreliable(basic_toolbox):
    call(basic_toolbox, "drive", x=40, y=100, speed=60, duration_ms=500)
    p = call(basic_toolbox, "get_pose")
    assert p["source"] == "estimate" and "warning" in p


def test_scan_tool(toolbox, sim):
    sim.y = 120.0
    r = call(toolbox, "scan", from_deg=-90, to_deg=90, step_deg=1)    # 超出范围会被收紧
    assert r["ok"] and r["points"][0]["angle"] == -80 and len(r["points"]) == 32


def test_follow_line_tool(toolbox):
    r = call(toolbox, "follow_line", seconds=3, speed=40)
    assert r["ok"] and r["result"] == "done"


def test_look_returns_image(motion, sim):
    tb = Toolbox(motion, camera=SimCamera(sim))
    out = tb.call("look", {})
    assert json.loads(out.text)["ok"]
    assert len(out.images) == 1 and out.images[0].data.startswith(b"\x89PNG")
