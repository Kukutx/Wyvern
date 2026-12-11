import pytest

from wyvern_ai.car import FakeClock
from wyvern_ai.motion import Calibration, Motion
from wyvern_ai.sim import SimCar
from wyvern_ai.tools import Toolbox

# 最基础的车：只有超声波（v1 硬件），动作靠计时估算
BASIC = {"ultrasonic": True, "encoders": False, "battery": False, "servo": False, "line": False, "ws": False}
# 与模拟器一致的标定：速度档 60 → 30 cm/s、120 °/s
CALIB = Calibration(speed=60, cm_per_s=30.0, deg_per_s=120.0)


@pytest.fixture
def clock():
    return FakeClock()


@pytest.fixture
def sim(clock):
    """全功能模拟车：码盘、电池、舵机、循迹都有。"""
    return SimCar(clock=clock)


@pytest.fixture
def basic_sim(clock):
    return SimCar(clock=clock, features=dict(BASIC))


@pytest.fixture
def motion(sim, clock):
    return Motion(sim, CALIB, clock)


@pytest.fixture
def basic_motion(basic_sim, clock):
    return Motion(basic_sim, CALIB, clock)


@pytest.fixture(params=["closed_loop", "timed"])
def any_car(request, sim, basic_sim, motion, basic_motion):
    """同一个测试分别在“有码盘（固件闭环）”和“没码盘（计时估算）”两种车上跑。"""
    return (sim, motion) if request.param == "closed_loop" else (basic_sim, basic_motion)


@pytest.fixture
def toolbox(motion):
    return Toolbox(motion)


@pytest.fixture
def basic_toolbox(basic_motion):
    return Toolbox(basic_motion)
