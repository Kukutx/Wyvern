"""工具层和动作层之间的约定：速度档、预算、返回字段确实按参数传下去。

用间谍包住 Motion 的方法记录调用参数，结果照常由模拟车产生。由变异测试发现的空白补上：
之前把速度档换成 None、把预算超限的 ok 改成 True，测试都不会失败。
"""

import json

import pytest

from wyvern_ai import tools
from wyvern_ai.tools import Toolbox


def call(toolbox, name, args):
    return json.loads(toolbox.call(name, args).text)


@pytest.fixture
def spied(motion, monkeypatch):
    seen: dict[str, list[tuple]] = {}

    def spy(method):
        real = getattr(motion, method)

        def wrapper(*a):
            seen.setdefault(method, []).append(a)
            return real(*a)

        monkeypatch.setattr(motion, method, wrapper)

    for name in ("move", "turn", "go_to", "run", "estimate_s"):
        spy(name)
    box = Toolbox(motion)
    box.new_turn()
    return box, seen


@pytest.mark.parametrize(("name", "args", "method"), [
    ("move", {"distance_cm": 20}, "move"),
    ("turn", {"degrees": 45}, "turn"),
    ("go_to", {"x": 20, "y": 0}, "go_to"),
    ("drive", {"x": 0, "y": 50, "duration_ms": 200}, "run"),
])
def test_speed_reaches_motion(spied, motion, name, args, method):
    box, seen = spied
    assert call(box, name, {**args, "speed": 85})["ok"] is True
    assert seen[method][-1][-1 if method != "run" else 2] == 85
    assert call(box, name, args)["ok"] is True                      # 不给速度档用标定值
    assert seen[method][-1][-1 if method != "run" else 2] == motion.calib.speed


def test_budget_estimate_uses_requested_distance_and_speed(spied):
    box, seen = spied
    call(box, "move", {"distance_cm": -40, "speed": 90})
    assert seen["estimate_s"][-1] == ("move", -40.0, 90)
    call(box, "turn", {"degrees": 90, "speed": 30})
    assert seen["estimate_s"][-1] == ("turn", 90.0, 30)


def test_go_to_budget_counts_straight_line_distance(spied, motion):
    box, seen = spied
    motion.reset_pose()
    call(box, "go_to", {"x": 30, "y": 40, "speed": 70})
    move_est = [a for a in seen["estimate_s"] if a[0] == "move"][-1]
    assert move_est[1] == pytest.approx(50.0) and move_est[2] == 70


def test_results_echo_request_and_keep_chinese_readable(toolbox):
    toolbox.new_turn()
    assert call(toolbox, "move", {"distance_cm": 15})["requested_cm"] == 15
    assert call(toolbox, "turn", {"degrees": -30})["requested_deg"] == -30
    text = toolbox.call("move", {"distance_cm": 99999}).text
    assert "超出范围" in text and "\\u" not in text                  # 中文原样输出，省 token 也便于看日志


def test_budget_rejection_is_an_error(toolbox, monkeypatch):
    toolbox.new_turn()
    toolbox.motion_s = tools.MAX_MOTION_S_PER_TURN - 0.5
    for name, args in [("move", {"distance_cm": 100}), ("turn", {"degrees": 360}),
                       ("go_to", {"x": 100, "y": 0}), ("drive", {"x": 0, "y": 50, "duration_ms": 1000}),
                       ("follow_line", {"seconds": 5})]:
        r = call(toolbox, name, args)
        assert r["ok"] is False and "上限" in r["error"], name
    assert toolbox.motion_s == tools.MAX_MOTION_S_PER_TURN - 0.5       # 被拒绝的动作不计入预算


def test_go_to_coordinate_bounds(toolbox):
    toolbox.new_turn()
    lim = tools.MAX_GOTO_CM * 10
    for key in ("x", "y"):
        other = "y" if key == "x" else "x"
        for v in (lim + 1, -lim - 1):
            r = call(toolbox, "go_to", {key: v, other: 0})
            assert r["ok"] is False and "超出范围" in r["error"], (key, v)
        r = call(toolbox, "go_to", {key: lim, other: 0})             # 在范围内，但离得太远
        assert r["ok"] is False and "上限" in r["error"]


def test_none_or_non_dict_args(toolbox):
    toolbox.new_turn()
    assert call(toolbox, "get_status", None)["ok"] is True
    r = call(toolbox, "move", ["distance_cm", 10])
    assert r["ok"] is False
    assert toolbox.events[-1].args == {"_raw": repr(["distance_cm", 10])}


def test_car_error_is_reported_as_failure(toolbox, monkeypatch):
    from wyvern_ai.car import CarError

    def boom():
        raise CarError("小车没有回应")

    toolbox.new_turn()
    monkeypatch.setattr(toolbox.motion.car, "status", boom)
    assert call(toolbox, "get_status", {}) == {"ok": False, "error": "小车没有回应"}
