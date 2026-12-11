import pytest

from wyvern_ai.car import CarError, CarInfo, CarStatus, Unsupported
from wyvern_ai.sim import SimCar


def test_sim_initial_distance_to_wall(sim):
    # 3m x 3m 房间，车在中心朝前
    assert sim.distance() == pytest.approx(150.0)


def test_drive_expires_after_ms(sim, clock):
    sim.drive(0, 100, 60, 1000)
    clock.sleep(2.0)
    pose = sim.pose()
    assert pose["y"] == pytest.approx(30.0, abs=0.5)   # 只走了 1 秒
    assert sim.status().left == 0


def test_motion_picks_mode_from_info(motion, basic_motion):
    assert motion.closed_loop is True
    assert basic_motion.closed_loop is False


def test_move_distance(any_car):
    sim, motion = any_car
    r = motion.move(60)
    assert r.ok and r.reason == "done"
    assert sim.pose()["y"] == pytest.approx(60.0, abs=1.5)
    assert r.to_dict()["moved_cm"] == pytest.approx(60.0, abs=1.5)


def test_move_backward(any_car):
    sim, motion = any_car
    motion.move(-40)
    assert sim.pose()["y"] == pytest.approx(-40.0, abs=1.5)


def test_turn_right_and_left(any_car):
    sim, motion = any_car
    motion.turn(90)
    assert sim.pose()["heading"] == pytest.approx(90.0, abs=2)
    motion.turn(-180)
    assert sim.pose()["heading"] == pytest.approx(270.0, abs=2)


def test_turn_then_move_goes_sideways(any_car):
    sim, motion = any_car
    motion.turn(90)
    motion.move(30)
    p = sim.pose()
    assert p["x"] == pytest.approx(30.0, abs=2)
    assert p["y"] == pytest.approx(0.0, abs=2)


def test_speed_changes_duration(any_car, clock):
    _, motion = any_car
    t0 = clock.now()
    motion.move(30, speed=40)                  # 速度档 40：20 cm/s（固件闭环的最低巡航占空比也是这个速度）
    assert clock.now() - t0 == pytest.approx(1.5, abs=0.25)


def test_obstacle_blocks_forward(any_car):
    sim, motion = any_car
    r = motion.move(200)            # 墙在 150cm 处
    assert not r.ok and r.reason == "blocked"
    assert sim.distance() == pytest.approx(20.0, abs=2)
    assert motion.move(-50).ok       # 后退不受影响


def test_obstacle_ignored_when_avoid_off(sim, clock):
    sim.y = 120.0                     # 离墙 30cm
    sim.drive(0, 100, 60, 1000, avoid=False)
    clock.sleep(0.5)
    assert sim.status().blocked is False


def test_abort_cancels_motion(any_car, clock):
    sim, motion = any_car
    original = clock.sleep

    def sleep_and_abort(s):          # 在第一次 sleep 时触发急停
        original(s)
        motion.emergency_stop()

    clock.sleep = sleep_and_abort
    r = motion.move(100)
    assert r.reason == "aborted"
    assert sim.pose()["y"] < 10


def test_go_to_and_back(any_car):
    sim, motion = any_car
    r = motion.go_to(60, 80)
    assert r.ok, r.to_dict()
    p = sim.pose()
    assert (p["x"], p["y"]) == (pytest.approx(60, abs=3), pytest.approx(80, abs=3))
    assert motion.go_to(0, 0).ok
    p = sim.pose()
    assert (p["x"], p["y"]) == (pytest.approx(0, abs=4), pytest.approx(0, abs=4))


def test_pose_source(motion, basic_motion):
    motion.move(20)
    basic_motion.move(20)
    assert motion.pose()["source"] == "odometry"
    assert basic_motion.pose()["source"] == "estimate"
    assert basic_motion.pose()["xyh"][1] == pytest.approx(20, abs=1)
    basic_motion.run(30, 100, 60, 500)      # 任意摇杆量：推算作废
    assert basic_motion.pose()["reliable"] is False
    basic_motion.reset_pose()
    assert basic_motion.pose() == {"xyh": (0.0, 0.0, 0.0), "source": "estimate", "reliable": True}


def test_reset_pose_moves_origin(motion, sim):
    motion.move(40)
    motion.reset_pose()
    motion.go_to(0, 30)
    assert sim.pose()["y"] == pytest.approx(70, abs=2)


# ---------- 闭环动作的续期与超时 ----------

def test_goal_cancelled_without_lease(sim, clock):
    sim.move(200, 60)
    clock.sleep(3.0)                          # 不读状态 = 不续期
    st = sim.status()
    assert st.goal.state == "cancel"
    assert sim.pose()["y"] < 50               # 最多走 1.5 秒


def test_goal_progress_reported(sim, clock):
    sim.move(60, 60)
    clock.sleep(1.0)
    st = sim.status()
    assert st.goal.state == "run" and st.goal.progress == pytest.approx(0.5, abs=0.05)


def test_manual_drive_cancels_goal(sim, clock):
    sim.move(100, 60)
    clock.sleep(0.2)
    st = sim.drive(0, 0, 60, 500)             # 摇杆归零不打断
    assert st.goal.state == "run"
    st = sim.drive(50, 0, 60, 500)            # 手机接管
    assert st.goal.state == "cancel"


# ---------- 循迹 ----------

def test_follow_line_stays_on_line(motion, sim):
    r = motion.follow_line(15, 40)
    assert r.ok and r.reason == "done", r.to_dict()
    p = sim.pose()
    # 走了一段，且车仍然压在矩形线附近（线是 x∈[-80,0], y∈[-40,60] 的矩形边）
    on_edge = min(abs(p["x"]), abs(p["x"] + 80), abs(p["y"] - 60), abs(p["y"] + 40))
    assert on_edge < 10, p
    assert abs(p["x"]) + abs(p["y"]) > 30


def test_follow_line_lost(motion, sim):
    sim.x = 50.0                              # 离线很远
    r = motion.follow_line(5, 40)
    assert not r.ok and r.reason == "lost"


def test_follow_line_unsupported(basic_motion):
    with pytest.raises(Unsupported):
        basic_motion.follow_line(5)


# ---------- 扫描 ----------

def test_scan_finds_open_side(motion, sim):
    sim.y = 120.0                             # 离北墙 30cm，正对着墙
    r = motion.scan(-60, 60, 20)
    pts = r.extra["points"]
    assert r.ok and [p["angle"] for p in pts] == [-60, -40, -20, 0, 20, 40, 60]
    assert pts[3]["distance_cm"] == pytest.approx(30, abs=0.5)
    assert abs(r.extra["most_open_angle"]) == 60
    assert sim.status().left == 0             # 扫描期间不动


def test_scan_unsupported(basic_motion):
    with pytest.raises(Unsupported):
        basic_motion.scan()


# ---------- 电池 ----------

def test_battery_critical_refuses_to_drive(sim, clock):
    sim.battery_v = 6.2
    sim.drive(0, 100, 60, 1000)
    clock.sleep(0.5)
    st = sim.status()
    assert sim.pose()["y"] == 0 and st.battery_level == "critical"


def test_car_error_becomes_result(motion):
    class Broken:
        def info(self):
            return CarInfo()

        def drive(self, *a, **k):
            raise CarError("offline")

        def stop(self):
            raise CarError("offline")

        def status(self):
            return CarStatus()

    motion.car = Broken()
    motion._info = None
    r = motion.move(10)
    assert r.reason == "error" and "offline" in r.detail


def test_info_falls_back_when_offline(motion):
    class Offline:
        def info(self):
            raise CarError("offline")

    motion.car = Offline()
    motion._info = None
    assert motion.info.has("encoders") is False   # 先按最保守的能力


def test_status_json_parsing():
    st = CarStatus.from_json({"l": 120, "r": -120, "d": -1, "b": 1, "rem": 300, "ip": "192.168.1.9"})
    assert st.distance_cm is None and st.blocked and st.remaining_ms == 300
    assert st.to_dict()["moving"] is True
    st = CarStatus.from_json({"l": 0, "r": 0, "d": 50.0, "b": 0, "rem": 0, "ip": "", "mode": "line",
                              "goal": {"k": "move", "st": "run", "p": 250}, "odo": [1.0, 2.0, 90.0],
                              "bat": 7.4, "batl": "ok", "line": {"st": "run", "s": 2}, "scan": 1})
    assert st.goal.progress == 0.25 and st.odometry == (1.0, 2.0, 90.0)
    assert st.battery_v == 7.4 and st.line_sensors == 2 and st.scanning


def test_info_json_parsing():
    info = CarInfo.from_json({"fw": "0.3.0", "sim": 0, "features": {"encoders": 1, "servo": 0},
                              "limits": {"obstacle_cm": 25}})
    assert info.has("encoders") and not info.has("servo")
    assert info.limit("obstacle_cm") == 25 and info.limit("goal_lease_ms") == 1500


def test_sim_matches_unknown_feature_set():
    s = SimCar(features={"ultrasonic": True})
    with pytest.raises(Unsupported):
        s.move(10, 60)
