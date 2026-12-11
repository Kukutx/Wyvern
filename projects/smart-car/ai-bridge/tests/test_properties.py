"""性质测试（hypothesis）：对任意输入成立的规律，而不是挑几个例子。

- 工具参数：模型给什么都不会让网关崩溃，车只在参数合法时才动；
- 小车响应解析：任意 JSON 要么解析成功，要么抛 CarError，不会有别的异常绕过停车；
- 模拟器：跳过空闲时间与逐步推进结果一致；位置始终是有限数；
- 脱敏与限速：口令原文不会出现在输出里；令牌桶发放次数不超过理论上限。
"""

import json
import math

import pytest
from hypothesis import HealthCheck, given, settings
from hypothesis import strategies as st

from wyvern_ai import tools, validate
from wyvern_ai.car import CarError, CarInfo, CarStatus, FakeClock, HttpCar
from wyvern_ai.guard import RateLimiter, redact
from wyvern_ai.motion import Calibration, Motion
from wyvern_ai.sim import SimCar
from wyvern_ai.tools import Toolbox

json_scalars = st.none() | st.booleans() | st.integers() | st.floats() | st.text(max_size=12)
json_values = st.recursive(
    json_scalars,
    lambda inner: st.lists(inner, max_size=4) | st.dictionaries(st.text(max_size=6), inner, max_size=4),
    max_leaves=12,
)
# 模型可能给的参数值：数字、数字字符串、特殊浮点数、各种类型
arg_values = (st.integers(min_value=-(10**30), max_value=10**30) | st.floats(allow_nan=True, allow_infinity=True)
              | st.sampled_from(["10", " 30 ", "nan", "-inf", "1e3", "abc", "", "0x10"]) | json_values)

FAST = settings(max_examples=150, deadline=None, suppress_health_check=[HealthCheck.too_slow])


def fresh_toolbox():
    clock = FakeClock()
    car = SimCar(clock=clock)
    return Toolbox(Motion(car, Calibration(60, 30.0, 120.0), clock)), car


def is_number_in(v, lo, hi):
    if isinstance(v, bool):
        return False
    try:
        x = float(v.strip()) if isinstance(v, str) else float(v) if isinstance(v, int | float) else None
    except (ValueError, OverflowError):
        return False
    return x is not None and math.isfinite(x) and lo <= x <= hi


# ---------------------------------------------------------------- 工具参数


@FAST
@given(name=st.sampled_from(["move", "turn", "go_to", "drive", "wait", "follow_line", "scan"]),
       args=st.dictionaries(st.sampled_from(["distance_cm", "degrees", "x", "y", "speed", "duration_ms",
                                             "seconds", "from_deg", "to_deg", "step_deg", "extra"]),
                            arg_values, max_size=5))
def test_tool_call_never_raises_and_always_answers_json(name, args):
    toolbox, car = fresh_toolbox()
    result = json.loads(toolbox.call(name, args).text)
    assert isinstance(result.get("ok"), bool)
    assert math.isfinite(car.x) and math.isfinite(car.y) and math.isfinite(car.heading)
    assert car.status().left == 0 and car.status().right == 0     # 每个工具结束时车都停着


@FAST
@given(dist=arg_values)
def test_move_only_runs_with_valid_distance(dist):
    toolbox, car = fresh_toolbox()
    result = json.loads(toolbox.call("move", {"distance_cm": dist, "speed": 60}).text)
    valid = is_number_in(dist, -tools.MAX_MOVE_CM, tools.MAX_MOVE_CM)
    if not valid:
        assert result["ok"] is False and "参数错误" in result["error"]
        assert (car.x, car.y) == (0.0, 0.0)
    else:
        assert "参数错误" not in result.get("error", "")
        assert abs(car.y) <= tools.MAX_MOVE_CM + 5


@FAST
@given(raw=st.floats(allow_nan=True, allow_infinity=True) | st.integers(-(10**6), 10**6))
def test_speed_is_always_within_gear_range(raw):
    if isinstance(raw, float) and not math.isfinite(raw):
        with pytest.raises(validate.ArgError):
            validate.speed({"speed": raw}, 60)
    else:
        assert validate.MIN_SPEED <= validate.speed({"speed": raw}, 60) <= validate.MAX_SPEED


# ---------------------------------------------------------------- 小车响应解析


@settings(max_examples=300, deadline=None)
@given(data=st.dictionaries(st.sampled_from(["l", "r", "d", "b", "rem", "ip", "mode", "goal", "odo", "bat", "batl",
                                             "line", "scan", "features", "limits", "geometry", "fw", "sim",
                                             "busy", "pts"]),
                            json_values, max_size=8))
def test_any_firmware_json_parses_or_raises_car_error(data):
    for parse in (CarStatus.from_json, CarInfo.from_json):
        try:
            HttpCar._parse("/api/x", parse, data)
        except CarError:
            pass


# ---------------------------------------------------------------- 模拟器


commands = st.lists(st.tuples(st.integers(-100, 100), st.integers(-100, 100), st.integers(0, 100),
                              st.integers(0, 3000), st.floats(0, 5)), min_size=1, max_size=5)


@settings(max_examples=40, deadline=None)
@given(cmds=commands)
def test_sim_idle_skip_matches_step_by_step(cmds):
    """只在发指令时推进（会跳过空闲）与每 10ms 读一次状态（逐步推进）结果一致。"""
    a_clock, b_clock = FakeClock(), FakeClock()
    a, b = SimCar(clock=a_clock), SimCar(clock=b_clock)
    for x, y, speed, ms, wait in cmds:
        a.drive(x, y, speed, ms)
        b.drive(x, y, speed, ms)
        a_clock.t += wait
        for _ in range(round(wait / 0.01)):
            b_clock.t += 0.01
            b.status()
        b_clock.t = a_clock.t
    sa, sb = a.status(), b.status()
    assert a.x == pytest.approx(b.x, abs=0.5) and a.y == pytest.approx(b.y, abs=0.5)
    assert (sa.left, sa.right) == (sb.left, sb.right)
    for v in (a.x, a.y, a.heading, a.battery_v):
        assert math.isfinite(v)


# ---------------------------------------------------------------- 脱敏与限速

token_chars = st.text(alphabet="abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_", min_size=4,
                      max_size=40)


@settings(max_examples=300, deadline=None)
@given(secret=token_chars, before=st.text(max_size=30), after=st.text(max_size=30))
def test_redact_removes_known_secret(secret, before, after):
    # 口令字符里没有 *，替换后剩下的片段不可能再拼出口令原文
    assert secret not in redact(before + secret + after, [secret])


@settings(max_examples=300, deadline=None)
@given(key=st.sampled_from(["token", "X-Token", "api_key", "API-KEY", "password", "secret"]),
       sep=st.sampled_from(["=", ": ", " = ", ":"]), value=token_chars)
def test_redact_removes_parameter_values(key, sep, value):
    out = redact(f"GET /x?{key}{sep}{value}&y=1")
    assert value not in out.split(sep, 1)[1].split("&")[0]


@settings(max_examples=200, deadline=None)
@given(per_minute=st.floats(1, 600), burst=st.integers(1, 50),
       steps=st.lists(st.floats(0, 5), max_size=60))
def test_rate_limiter_never_exceeds_budget(per_minute, burst, steps):
    t = [0.0]
    rl = RateLimiter(per_minute, burst, clock=lambda: t[0])
    granted = 0
    for dt in steps:
        t[0] += dt
        granted += rl.try_acquire()
    assert granted <= burst + per_minute / 60 * t[0] + 1e-9


def test_error_messages_name_the_key_range_and_hint():
    with pytest.raises(validate.ArgError) as e:
        validate.number({"cm": 500}, "cm", 1, 300, "分几次走")
    msg = str(e.value)
    assert "cm=500" in msg and "1..300" in msg and msg.endswith("，分几次走")
    with pytest.raises(validate.ArgError, match=r"^缺少参数 cm$"):
        validate.number({}, "cm", 1, 300)
    with pytest.raises(validate.ArgError, match=r"^缺少参数 speed$"):
        validate.bounded({}, "speed", 20, 100)
    with pytest.raises(validate.ArgError, match="必须是有限的数字"):
        validate.to_float("cm", "inf")
    assert validate.integer({"n": "2.6"}, "n", 1, 5) == 3
    assert validate.bounded({"deg": 999}, "deg", 0, 180) == 180


def test_error_messages_without_hint_and_for_wrong_types():
    with pytest.raises(validate.ArgError) as e:
        validate.number({"cm": 0}, "cm", 1, 300)
    assert str(e.value) == "cm=0 超出范围 1..300"
    with pytest.raises(validate.ArgError, match=r"^cm 应该是数字，收到 'abc'$"):
        validate.number({"cm": "abc"}, "cm", 1, 300)
    with pytest.raises(validate.ArgError, match=r"，最多 5 个$"):
        validate.integer({"n": 9}, "n", 1, 5, "最多 5 个")


def test_text_allows_spaces_and_exact_max_length():
    assert validate.text({"name": "客厅 沙发"}, "name") == "客厅 沙发"
    assert validate.text({"name": "a" * 40}, "name") == "a" * 40
    with pytest.raises(validate.ArgError, match="最长 40"):
        validate.text({"name": "a" * 41}, "name")
    with pytest.raises(validate.ArgError, match="控制字符"):
        validate.text({"name": "a\x1fb"}, "name")


def test_speed_uses_given_gear_or_default():
    assert validate.speed({"speed": 80}, 60) == 80
    assert validate.speed({"speed": "35"}, 60) == 35
    assert validate.speed({"speed": 5}, 60) == validate.MIN_SPEED
    assert validate.speed({}, 45) == 45
    assert validate.speed({"speed": None}, 45) == 45
    with pytest.raises(validate.ArgError) as e:
        validate.integer({"n": 9}, "n", 1, 5)
    assert str(e.value) == "n=9 超出范围 1..5"
