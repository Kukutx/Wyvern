import pytest

from wyvern_ai.car import FakeClock, SimCar
from wyvern_ai.motion import Calibration, Motion
from wyvern_ai.tools import Toolbox


@pytest.fixture
def clock():
    return FakeClock()


@pytest.fixture
def sim(clock):
    return SimCar(clock=clock)


@pytest.fixture
def motion(sim, clock):
    # 与模拟器一致的标定：速度档 60 → 30 cm/s、120 °/s
    return Motion(sim, Calibration(speed=60, cm_per_s=30.0, deg_per_s=120.0), clock)


@pytest.fixture
def toolbox(motion):
    return Toolbox(motion)
