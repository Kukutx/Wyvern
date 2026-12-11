import json

from wyvern_ai import tools
from wyvern_ai.tools import TOOL_SPECS


def call(toolbox, name, **args):
    return json.loads(toolbox.call(name, args))


def test_specs_are_strict_compatible():
    for spec in TOOL_SPECS:
        p = spec["parameters"]
        assert p["additionalProperties"] is False
        assert set(p["required"]) == set(p["properties"])


def test_move_and_status(toolbox, sim):
    r = call(toolbox, "move", distance_cm=30)
    assert r["ok"] and r["result"] == "done"
    s = call(toolbox, "get_status")
    assert s["car"]["distance_cm"] == 120.0


def test_move_is_clamped(toolbox):
    r = call(toolbox, "move", distance_cm=99999)
    assert r["requested_cm"] == tools.MAX_MOVE_CM


def test_drive_clamps_args(toolbox, sim):
    r = call(toolbox, "drive", x=0, y=500, speed=5, duration_ms=50)
    assert r["ok"]
    assert r["elapsed_ms"] == 100     # 最短 100ms


def test_bad_args_return_error(toolbox):
    r = call(toolbox, "move")
    assert r["ok"] is False and "参数错误" in r["error"]
    r = call(toolbox, "fly")
    assert r["ok"] is False


def test_motion_budget(toolbox):
    toolbox.new_turn()
    for _ in range(10):                # 原地转 720° = 6 秒，10 次正好 60 秒
        assert call(toolbox, "turn", degrees=720)["ok"]
    r = call(toolbox, "turn", degrees=720)
    assert r["ok"] is False and "上限" in r["error"]


def test_call_limit(toolbox):
    toolbox.new_turn()
    for _ in range(tools.MAX_TOOL_CALLS_PER_TURN):
        call(toolbox, "get_status")
    r = call(toolbox, "get_status")
    assert r["ok"] is False


def test_abort_blocks_remaining_actions(toolbox, motion):
    toolbox.new_turn()
    motion.emergency_stop()
    r = call(toolbox, "move", distance_cm=10)
    assert r["ok"] is False and "手动停车" in r["error"]
    toolbox.new_turn()                 # 下一句指令恢复
    assert call(toolbox, "move", distance_cm=10)["ok"]


def test_wait(toolbox, clock):
    t0 = clock.now()
    call(toolbox, "wait", seconds=3)
    assert clock.now() - t0 == 3
