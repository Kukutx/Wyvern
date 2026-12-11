"""网页手动驾驶、地图路线、去地点、地图快照（pilot.py）以及对应的 HTTP 接口。"""

from __future__ import annotations

import base64
import json
import math
import threading
from http.server import ThreadingHTTPServer

import pytest
from test_web_security import call

from wyvern_ai.car import CarError, FakeClock
from wyvern_ai.pilot import (
    COORD_LIMIT_CM,
    GRID_OCC,
    MANUAL_HOLD_S,
    MAX_LEGS,
    MAX_PATH_POINTS,
    Pilot,
    PilotBusy,
    TaskState,
)
from wyvern_ai.runtime import Settings, build
from wyvern_ai.web import make_handler

BASIC = {"ultrasonic": True, "encoders": False, "battery": False, "servo": False, "line": False, "ws": False}


def make(world: str = "room", features: dict | None = None):
    clock = FakeClock()
    rt = build(Settings(car="sim", world=world, map="none", record=""), with_provider=False, clock=clock)
    if features is not None:
        rt.car.features = dict(features)
        rt.motion._info = None
    lock = threading.Lock()
    return rt, Pilot(rt, lock, clock=clock.now), clock, lock


def near(pose: dict, x: float, y: float, tol: float = 12.0) -> bool:
    return math.hypot(pose["x"] - x, pose["y"] - y) <= tol


# ---------------------------------------------------------------- 手动驾驶
def test_drive_moves_car_and_blocks_auto_for_a_moment():
    rt, pl, clock, _ = make()
    pl.drive(0, 100, 60)
    clock.sleep(0.1)
    st = rt.car.status()
    assert st.left > 0 and st.right > 0
    assert pl.manual_active()
    with pytest.raises(PilotBusy) as e:
        pl.start_path([[0, 50]])
    assert e.value.code == "manual"
    clock.sleep(MANUAL_HOLD_S + 0.1)
    assert not pl.manual_active()
    pl.check_free_for_auto()


def test_drive_release_stops_and_clears_manual():
    _rt, pl, _, _ = make()
    pl.drive(-100, 0, 40)
    st = pl.drive(0, 0, 40)
    assert st.left == 0 and st.right == 0
    assert not pl.manual_active()


def test_drive_refused_while_ai_or_route_runs():
    _, pl, _, lock = make()
    with lock, pytest.raises(PilotBusy) as e:
        pl.drive(0, 100, 60)
    assert e.value.code == "busy"


def test_manual_drive_marks_dead_reckoning_unreliable():
    _rt, pl, _, _ = make(features=BASIC)
    assert pl.pose()["reliable"] is True
    pl.drive(0, 100, 60)
    p = pl.pose()
    assert p["source"] != "odometry" and p["reliable"] is False


# ---------------------------------------------------------------- 路线校验
@pytest.mark.parametrize("points", [
    None, [], "0,50", [[0]], [[0, 1, 2]], [[True, 10]], [["1", 2]], [[math.nan, 0]], [[0, math.inf]],
    [[COORD_LIMIT_CM + 1, 0]], [[0, 10]] * (MAX_PATH_POINTS + 1),
])
def test_plan_rejects_bad_points(points):
    _, pl, _, _ = make()
    with pytest.raises(ValueError, match=r"途经点|坐标"):
        pl.plan(points, navigate=True)


def test_plan_splits_long_legs_without_navigation():
    _, pl, _, _ = make()
    assert pl.plan([[0, 100]], navigate=False) == [(0.0, 100.0)]
    assert len(pl.plan([[0, 480]], navigate=False)) == 2
    legs = pl.plan([[0, 500]], navigate=False)
    assert len(legs) == 3 and legs[-1] == (0.0, 500.0)
    assert all(math.hypot(b[0] - a[0], b[1] - a[1]) <= 240 for a, b in zip([(0, 0), *legs], legs, strict=False))
    # 导航时原样交给 navigate_to，它自己规划
    assert pl.plan([[0, 480]], navigate=True) == [(0.0, 480.0)]
    zigzag = [[(-450 if i % 2 else 450), 0] for i in range(MAX_PATH_POINTS)]
    with pytest.raises(ValueError, match=str(MAX_LEGS)):
        pl.plan(zigzag, navigate=False)


# ---------------------------------------------------------------- 路线、地点执行
def test_path_with_navigation_reaches_waypoints():
    rt, pl, _, lock = make("living-room")
    assert pl.can_navigate()
    job = pl.start_path([[0, 60], [40, 60]], speed=60)
    assert pl.task == "path" and job.targets == [[0.0, 60.0], [40.0, 60.0]]
    pl.wait()
    assert job.state == "done" and job.done == job.total == 2
    assert pl.task is None and not lock.locked()
    assert near(pl.pose(), 40, 60)
    assert [e.name for e in rt.toolbox.events] == ["navigate_to", "navigate_to"]


def test_path_without_navigation_uses_go_to(monkeypatch):
    rt, pl, _, _ = make()
    monkeypatch.setattr(pl, "can_navigate", lambda: False)
    job = pl.start_path([[0, 50], [50, 50]])
    pl.wait()
    assert job.state == "done"
    assert [e.name for e in rt.toolbox.events] == ["go_to", "go_to"]
    assert near(pl.pose(), 50, 50, tol=3)


def test_long_route_gets_time_budget_per_leg(monkeypatch):
    """每段各算一次单轮行驶时长上限：五段 100cm 慢速加起来超过 60 秒也能走完。"""
    _, pl, _, _ = make()
    monkeypatch.setattr(pl, "can_navigate", lambda: False)
    job = pl.start_path([[0, 100], [0, 0], [0, 100], [0, 0], [0, 100]], speed=20)
    pl.wait()
    assert job.state == "done", job.detail


def test_path_blocked_by_wall_reports_blocked(monkeypatch):
    _, pl, _, _ = make()
    monkeypatch.setattr(pl, "can_navigate", lambda: False)
    job = pl.start_path([[0, 290]])      # 房间北墙在 300cm，前方避障会先停
    pl.wait()
    assert job.state == "blocked" and job.done == 0


def test_stop_between_legs_aborts_route(monkeypatch):
    rt, pl, _, _ = make()
    monkeypatch.setattr(pl, "can_navigate", lambda: False)
    real_call = rt.toolbox.call

    def call_then_stop(name, args):
        res = real_call(name, args)
        rt.motion.emergency_stop()
        return res

    monkeypatch.setattr(rt.toolbox, "call", call_then_stop)
    job = pl.start_path([[0, 30], [0, 60]])
    pl.wait()
    assert job.state == "aborted" and job.done == 1


def test_crash_in_background_stops_car_and_frees_lock(monkeypatch):
    rt, pl, _, lock = make()

    def boom(name, args):
        raise RuntimeError("坏了")

    monkeypatch.setattr(rt.toolbox, "call", boom)
    stops = []
    real_stop = rt.car.stop
    monkeypatch.setattr(rt.car, "stop", lambda: stops.append(1) or real_stop())
    job = pl.start_path([[0, 30]])
    pl.wait()
    assert job.state == "failed" and "RuntimeError" in job.detail
    assert stops and not lock.locked() and pl.task is None


def test_second_job_refused_while_running():
    _, pl, _, lock = make()
    with lock, pytest.raises(PilotBusy) as e:
        pl.start_path([[0, 30]])
    assert e.value.code == "busy"


def test_go_to_remembered_place():
    rt, pl, _, _ = make("living-room")
    with pytest.raises(ValueError, match="没有这个地点"):
        pl.start_place("沙发")
    with pytest.raises(ValueError, match="没有这个地点"):
        pl.start_place("  ")
    rt.toolbox.new_turn()
    rt.toolbox.call("remember_place", {"name": "门口"})
    rt.toolbox.call("go_to", {"x": 40, "y": 60})
    job = pl.start_place("门口")
    assert job.kind == "place" and job.place == "门口" and job.targets == [[0.0, 0.0]]
    pl.wait()
    assert job.state == "done"
    assert near(pl.pose(), 0, 0)


# ---------------------------------------------------------------- 地图快照
def test_map_view_grid_places_and_world():
    rt, pl, _, _ = make("living-room")
    view = pl.map_view()
    assert view["navigation"] is True and view["grid"] is None and view["places"] == []
    w = view["world"]
    assert len(w["surfaces"]) > 4 and len(w["objects"]) >= 5 and len(w["line"]) >= 2
    assert all(len(s) == 6 and s[4].startswith("#") for s in w["surfaces"])
    assert all(o["color"].startswith("#") for o in w["objects"])

    rt.toolbox.new_turn()
    rt.toolbox.call("look_around", {})
    rt.toolbox.call("remember_place", {"name": "起点"})
    view = pl.map_view()
    g = view["grid"]
    cells = base64.b64decode(g["cells"])
    assert len(cells) == g["w"] * g["h"] and g["occ"] == GRID_OCC and g["res"] == 5
    signed = [c - 256 if c > 127 else c for c in cells]
    assert any(c > GRID_OCC for c in signed) and any(c < -GRID_OCC for c in signed)
    assert view["places"] == [{"name": "起点", "x": 0.0, "y": 0.0, "heading": 0.0}]
    json.dumps(view)


def test_world_geometry_follows_motion_frame():
    """reset_pose 后运动坐标原点换到车当前位置：场景几何要跟着换算。"""
    rt, pl, _, _ = make()
    rt.motion.turn(90)
    rt.motion.move(50)
    rt.motion.reset_pose()
    w = rt.car.pose()
    conv = pl._world_to_frame(rt.car)
    assert conv(w["x"], w["y"]) == pytest.approx([0, 0], abs=0.2)
    h = math.radians(w["heading"])
    ahead = conv(w["x"] + 100 * math.sin(h), w["y"] + 100 * math.cos(h))
    assert ahead == pytest.approx([0, 100], abs=0.5)


def test_map_view_plain_room_and_no_sonar():
    _rt, pl, _, _ = make(features={**BASIC, "ultrasonic": False})
    assert not pl.can_navigate()
    view = pl.map_view()
    assert view["navigation"] is False and view["grid"] is None
    assert len(view["world"]["surfaces"]) == 4


def test_pose_prefers_firmware_odometry():
    rt, pl, _, _ = make()
    rt.motion.move(30)
    st = rt.car.status()
    p = pl.pose(st)
    assert p["source"] == "odometry" and p["reliable"] is True and p["y"] == pytest.approx(30, abs=1)


# ---------------------------------------------------------------- HTTP 接口
@pytest.fixture
def server():
    servers = []

    def start(world="room"):
        rt = build(Settings(car="sim", world=world, map="none", record=""), with_provider=False)

        class Echo:
            model = "fake"

            def chat(self, text):
                rt.toolbox.new_turn()
                return "ok"

            def reset(self):
                pass

        rt.provider = Echo()
        s = ThreadingHTTPServer(("127.0.0.1", 0), make_handler(rt))
        threading.Thread(target=s.serve_forever, daemon=True).start()
        servers.append(s)
        return rt, s.server_address[1]

    yield start
    for s in servers:
        s.shutdown()


def test_http_info_status_and_map(server):
    _, port = server()
    code, _, info = call(port, "GET", "/api/info")
    assert code == 200 and info["drive_lease_ms"] > 0 and info["max_path_points"] == MAX_PATH_POINTS
    assert info["navigation"] is True
    code, _, st = call(port, "GET", "/api/status")
    assert code == 200 and st["pose"]["source"] == "odometry" and st["task"] is None and st["manual"] is False
    code, _, m = call(port, "GET", "/api/map")
    assert code == 200 and "world" in m and "grid" in m


@pytest.mark.parametrize("body", [
    {}, {"x": 0, "y": 50}, {"x": True, "y": 50, "speed": 60}, {"x": 0, "y": 101, "speed": 60},
    {"x": 0, "y": 50, "speed": 10}, {"x": "a", "y": 0, "speed": 60}, [1, 2],
    {"x": math.inf, "y": 0, "speed": 60}, {"x": 1.5, "y": 0, "speed": 60},
])
def test_http_drive_validation(server, body):
    _, port = server()
    code, _, out = call(port, "POST", "/api/drive", body)
    assert code == 400 and out["code"] in ("bad_args", "bad_json")


def test_http_drive_then_chat_is_refused(server):
    _, port = server()
    code, _, out = call(port, "POST", "/api/drive", {"x": 0, "y": 80, "speed": 60})
    assert code == 200 and out["ok"] and "distance_cm" in out["status"]
    code, _, out = call(port, "POST", "/api/chat", {"text": "前进"})
    assert code == 409 and out["code"] == "manual"
    code, _, out = call(port, "POST", "/api/path", {"points": [[0, 30]]})
    assert code == 409 and out["code"] == "manual"
    code, _, out = call(port, "POST", "/api/drive", {"x": 0, "y": 0, "speed": 60})
    assert code == 200 and not out["status"]["moving"]
    assert call(port, "POST", "/api/chat", {"text": "前进"})[0] == 200


def test_http_path_and_place(server):
    _rt, port = server("living-room")
    assert call(port, "POST", "/api/path", {"points": "x"})[2]["code"] == "bad_path"
    assert call(port, "POST", "/api/path", {"points": [[0, 30]], "speed": "fast"})[2]["code"] == "bad_args"
    assert call(port, "POST", "/api/path", {"points": [[0, 30]], "speed": True})[2]["code"] == "bad_args"
    code, _, out = call(port, "POST", "/api/place", {"name": "没有的地方"})
    assert code == 400 and out["code"] == "bad_path"

    code, _, out = call(port, "POST", "/api/path", {"points": [[0, 40]], "speed": 100})
    assert code == 202 and out["job"]["state"] == "run" and out["job"]["kind"] == "path"
    # 路线在走：手动驾驶、对话、第二条路线都要等
    assert call(port, "POST", "/api/drive", {"x": 0, "y": 80, "speed": 60})[2]["code"] == "busy"
    assert call(port, "POST", "/api/chat", {"text": "停"})[2]["code"] == "busy"
    assert call(port, "POST", "/api/path", {"points": [[0, 10]]})[2]["code"] == "busy"
    code, _, st = call(port, "GET", "/api/status")
    assert st["task"] == "path" and st["job"]["kind"] == "path"
    for _ in range(200):
        st = call(port, "GET", "/api/status")[2]
        if st["job"]["state"] != "run":
            break
        threading.Event().wait(0.05)
    assert st["job"]["state"] == "done" and st["task"] is None


def test_http_map_car_error(server, monkeypatch):
    rt, port = server()

    def fail():
        raise CarError("连不上")

    monkeypatch.setattr(rt.car, "pose", fail)
    code, _, out = call(port, "GET", "/api/map")
    assert code == 502 and out["code"] == "car"


def test_pose_includes_map_correction():
    rt, pl, _, _ = make()
    rt.motion.move(30)
    rt.motion.correct_pose(10, -5, 90, (0, 0))
    st = rt.car.status()
    p = pl.pose(st)
    x, y, h = rt.motion.pose()["xyh"]
    assert (p["x"], p["y"], p["heading"]) == pytest.approx((x, y, h % 360), abs=0.2)


def test_stop_right_after_start_is_not_lost(monkeypatch):
    """202 返回后、后台第一段开始前按的急停不能被“开新一轮”清掉。"""
    rt, pl, _, _ = make()
    monkeypatch.setattr(pl, "can_navigate", lambda: False)
    gate = threading.Event()
    real_run = pl._run

    def slow_run(state, calls):
        gate.wait(5)
        real_run(state, calls)

    monkeypatch.setattr(pl, "_run", slow_run)
    job = pl.start_path([[0, 30]])
    rt.motion.emergency_stop()
    gate.set()
    pl.wait()
    assert job.state == "aborted" and job.done == 0


def test_manual_drive_holds_lock_while_sending(monkeypatch):
    """手动指令发出期间拿着锁：AI 和路线这时进不来。"""
    rt, pl, _, lock = make()
    seen = []
    real_drive = rt.car.drive

    def spy(*a, **kw):
        seen.append(lock.locked())
        return real_drive(*a, **kw)

    monkeypatch.setattr(rt.car, "drive", spy)
    pl.drive(0, 80, 60)
    assert seen == [True] and not lock.locked()


def test_route_refused_if_manual_started_meanwhile(monkeypatch):
    _, pl, _, lock = make()
    monkeypatch.setattr(pl, "check_free_for_auto", lambda: None)
    pl.drive(0, 80, 60)                    # 页面检查之后、开始之前有人按了方向键
    monkeypatch.undo()
    with pytest.raises(PilotBusy) as e:
        pl._start(TaskState("path", 1), [])
    assert e.value.code == "manual" and not lock.locked()


def test_real_car_over_http():
    """连真车（HTTP 固件）时：手动驾驶发 /api/drive?ms=400，地图快照没有模拟器场景，位置来自固件里程计。"""
    from test_http_car import fake_firmware

    server, seen = fake_firmware()
    try:
        url = f"http://127.0.0.1:{server.server_address[1]}"
        rt = build(Settings(car=url, map="none", record="", camera="none"), with_provider=False)
        pl = Pilot(rt, threading.Lock())
        pl.drive(0, 80, 60)
        path, q, _ = next(s for s in reversed(seen) if s[0] == "/api/drive")
        assert q == {"x": "0", "y": "80", "speed": "60", "ms": "400", "avoid": "1"}
        pl.drive(0, 0, 60)
        assert seen[-1][0] == "/api/stop"
        view = pl.map_view()
        assert "world" not in view and view["navigation"] is True and view["grid"] is None
        p = pl.pose(rt.car.status())
        assert p["source"] == "odometry" and p["reliable"] is True
    finally:
        server.shutdown()
