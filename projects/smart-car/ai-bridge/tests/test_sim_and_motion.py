import pytest

from wyvern_ai.car import CarError, CarStatus, SimCar


def test_sim_initial_distance_to_wall(sim):
    # 3m x 3m 房间，车在中心朝前
    assert sim.distance() == pytest.approx(150.0)


def test_drive_expires_after_ms(sim, clock):
    sim.drive(0, 100, 60, 1000)
    clock.sleep(2.0)
    pose = sim.pose()
    assert pose["y"] == pytest.approx(30.0, abs=0.5)   # 只走了 1 秒
    assert sim.status().left == 0


def test_move_distance(motion, sim):
    r = motion.move(60)
    assert r.ok and r.reason == "done"
    assert sim.pose()["y"] == pytest.approx(60.0, abs=1.5)


def test_move_backward(motion, sim):
    motion.move(-40)
    assert sim.pose()["y"] == pytest.approx(-40.0, abs=1.5)


def test_turn_right_and_left(motion, sim):
    motion.turn(90)
    assert sim.pose()["heading"] == pytest.approx(90.0, abs=2)
    motion.turn(-180)
    assert sim.pose()["heading"] == pytest.approx(270.0, abs=2)


def test_turn_then_move_goes_sideways(motion, sim):
    motion.turn(90)
    motion.move(30)
    p = sim.pose()
    assert p["x"] == pytest.approx(30.0, abs=2)
    assert p["y"] == pytest.approx(0.0, abs=2)


def test_obstacle_blocks_forward(motion, sim):
    r = motion.move(200)            # 墙在 150cm 处
    assert not r.ok and r.reason == "blocked"
    assert sim.distance() == pytest.approx(20.0, abs=2)
    assert motion.move(-50).ok       # 后退不受影响


def test_obstacle_ignored_when_avoid_off(sim, clock):
    sim.y = 120.0                     # 离墙 30cm
    sim.drive(0, 100, 60, 1000, avoid=False)
    clock.sleep(0.5)
    assert sim.status().blocked is False


def test_abort_cancels_motion(motion, sim, clock):
    # 在第一次 sleep 时触发急停
    original = clock.sleep

    def sleep_and_abort(s):
        original(s)
        motion.emergency_stop()

    clock.sleep = sleep_and_abort
    r = motion.move(100)
    assert r.reason == "aborted"
    assert sim.pose()["y"] < 10


def test_car_error_becomes_result(motion):
    class Broken:
        def drive(self, *a, **k):
            raise CarError("offline")

        def stop(self):
            raise CarError("offline")

        def status(self):
            return CarStatus()

    motion.car = Broken()
    r = motion.move(10)
    assert r.reason == "error" and "offline" in r.detail


def test_status_json_parsing():
    st = CarStatus.from_json({"l": 120, "r": -120, "d": -1, "b": 1, "rem": 300, "ip": "192.168.1.9"})
    assert st.distance_cm is None and st.blocked and st.remaining_ms == 300
    assert st.to_dict()["moving"] is True
