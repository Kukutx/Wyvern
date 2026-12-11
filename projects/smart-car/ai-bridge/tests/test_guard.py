"""限速器与脱敏。"""

import threading

import pytest

from wyvern_ai.guard import RateLimiter, redact


class Clock:
    def __init__(self):
        self.t = 100.0

    def __call__(self):
        return self.t


def test_burst_then_refill():
    clock = Clock()
    rl = RateLimiter(per_minute=60, burst=3, clock=clock)
    assert [rl.try_acquire() for _ in range(4)] == [True, True, True, False]
    assert rl.retry_after() == pytest.approx(1.0)
    clock.t += 0.5
    assert not rl.try_acquire()
    clock.t += 0.5
    assert rl.try_acquire()
    clock.t += 3600                      # 长时间空闲也不会超过 burst
    assert [rl.try_acquire() for _ in range(4)] == [True, True, True, False]


def test_default_burst_and_validation():
    rl = RateLimiter(per_minute=5, clock=Clock())
    assert sum(rl.try_acquire() for _ in range(10)) == 5
    with pytest.raises(ValueError, match=r"^per_minute 必须大于 0$"):
        RateLimiter(per_minute=0)
    with pytest.raises(ValueError, match=r"^burst 至少为 1$"):
        RateLimiter(per_minute=10, burst=0)


def test_clock_going_backwards_is_harmless():
    clock = Clock()
    rl = RateLimiter(per_minute=60, burst=1, clock=clock)
    assert rl.try_acquire()
    clock.t -= 50
    assert not rl.try_acquire()


def test_thread_safety():
    rl = RateLimiter(per_minute=1, burst=100, clock=Clock())
    got = []

    def worker():
        got.extend(rl.try_acquire() for _ in range(50))

    threads = [threading.Thread(target=worker) for _ in range(8)]
    for t in threads:
        t.start()
    for t in threads:
        t.join()
    assert sum(got) == 100


def test_redact_known_secret_and_params():
    s = "小车返回 HTTP 401：http://car.local/api/drive?x=1&token=Abc123secret&y=2"
    out = redact(s, ["Abc123secret"])
    assert "Abc123secret" not in out and "token=***" in out
    assert redact("X-Token: hunter2-long-value") == "X-Token: ***"
    assert redact("api_key=sk-123 password = p@ss") == "api_key=*** password = ***"
    assert redact("没有敏感信息", ["", "ab"]) == "没有敏感信息"   # 太短的口令不替换，免得误伤


def test_retry_after_is_zero_when_available_and_exact_when_partial():
    clock = Clock()
    rl = RateLimiter(per_minute=120, burst=1, clock=clock)   # 每秒 2 个
    assert rl.retry_after() == 0.0
    assert rl.try_acquire()
    clock.t += 0.25                                          # 回补半个
    assert rl.retry_after() == pytest.approx(0.25)
    clock.t += 0.25
    assert rl.retry_after() == 0.0


def test_retry_after_never_negative_with_spare_tokens():
    clock = Clock()
    rl = RateLimiter(per_minute=60, burst=3, clock=clock)
    assert rl.retry_after() == 0.0
    rl.try_acquire()
    assert rl.retry_after() == 0.0          # 还剩 2 个
    rl.try_acquire()
    rl.try_acquire()
    clock.t += 0.5                          # 0.5 个
    assert rl.retry_after() == pytest.approx(0.5)
    clock.t += 1.0                          # 1.5 个，不能算出负数
    assert rl.retry_after() == 0.0


def test_default_burst_is_at_least_one():
    rl = RateLimiter(per_minute=0.5, clock=Clock())          # round(0.5) == 0，仍要允许 1 次
    assert [rl.try_acquire() for _ in range(3)] == [True, False, False]


def test_redact_length_threshold_and_exact_replacement():
    assert redact("pin abc ok", ["abc"]) == "pin abc ok"     # 3 个字符以下不替换
    assert redact("pin abcd ok", ["abcd"]) == "pin *** ok"
    assert redact("a Abc123secret b Abc123secret", ["Abc123secret"]) == "a *** b ***"
    assert redact("token=xyz&n=1") == "token=***&n=1"


def test_open_private_is_owner_only(tmp_path):
    import os
    import stat

    from wyvern_ai.guard import open_private

    p = tmp_path / "rec.jsonl"
    with open_private(p, "a") as f:
        f.write("a\n")
    with open_private(p, "a") as f:
        f.write("b\n")
    assert p.read_text(encoding="utf-8") == "a\nb\n"
    with open_private(p) as f:
        f.write("c\n")
    assert p.read_text(encoding="utf-8") == "c\n"
    if os.name == "posix":
        assert stat.S_IMODE(p.stat().st_mode) == 0o600
    with pytest.raises(ValueError, match="mode"):
        open_private(p, "r")
