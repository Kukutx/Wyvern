"""MCP 服务器：工具清单、调用结果、图片、额度按连续调用计、stop 插队。"""

import json
import threading

import pytest

pytest.importorskip("mcp")

import anyio
from mcp.client.client import Client

from wyvern_ai.car import FakeClock
from wyvern_ai.mcp_server import IDLE_RESET_S, INSTRUCTIONS_TAIL, CarSession, make_server, to_mcp
from wyvern_ai.runtime import Settings, build
from wyvern_ai.tools import MAX_TOOL_CALLS_PER_TURN, ToolResult


class Ticker:
    """CarSession 用的时钟，测试里手动拨。"""

    def __init__(self) -> None:
        self.t = 1000.0

    def __call__(self) -> float:
        return self.t


@pytest.fixture
def rt():
    return build(Settings(car="sim", world="room", map="none", record=""), with_provider=False, clock=FakeClock())


@pytest.fixture
def ticker():
    return Ticker()


@pytest.fixture
def session(rt, ticker):
    return CarSession(rt, clock=ticker)


def data(result):
    return json.loads(result.text)


def run_client(session, fn, mode="auto"):
    out = {}

    async def main():
        async with Client(make_server(session), mode=mode) as c:
            out["v"] = await fn(c)

    anyio.run(main)
    return out["v"]


@pytest.mark.parametrize("mode", ["auto", "legacy"])
def test_lists_every_tool_with_schema(session, rt, mode):
    tools = run_client(session, lambda c: c.list_tools(), mode)
    by_name = {t.name: t for t in tools.tools}
    assert set(by_name) == {s["name"] for s in rt.toolbox.specs}
    assert by_name["move"].input_schema["properties"]["distance_cm"]["type"] == "number"
    assert by_name["get_status"].annotations.read_only_hint is True
    assert by_name["move"].annotations.read_only_hint is False


def test_instructions_carry_the_car_prompt(session):
    text = session.instructions()
    assert "两轮差速" in text and text.endswith(INSTRUCTIONS_TAIL)


def test_call_moves_the_car(session, rt):
    r = run_client(session, lambda c: c.call_tool("move", {"distance_cm": 50, "speed": 60}))
    assert r.is_error is False
    body = json.loads(r.content[0].text)
    assert body["ok"] is True
    assert rt.car.pose()["y"] == pytest.approx(50, abs=5)


def test_look_returns_an_image(session):
    r = run_client(session, lambda c: c.call_tool("look", {}))
    images = [b for b in r.content if b.type == "image"]
    assert len(images) == 1 and images[0].mime_type == "image/png"


def test_errors_are_flagged(session):
    r = run_client(session, lambda c: c.call_tool("no_such_tool", {}))
    assert r.is_error is True
    assert "没有这个工具" in r.content[0].text


def test_non_json_text_is_not_an_error():
    assert to_mcp(ToolResult("hello")).is_error is False


def test_budget_counts_a_burst_and_recovers_after_idle(session, ticker):
    for _ in range(MAX_TOOL_CALLS_PER_TURN):
        assert data(session.call("get_status", {}))["ok"] is True
        ticker.t += 1
    over = data(session.call("get_status", {}))
    assert over["ok"] is False and "超过" in over["error"]
    ticker.t += IDLE_RESET_S
    assert data(session.call("get_status", {}))["ok"] is True


class GateLock:
    """替换 CarSession._run：排队的调用卡在锁上之前先发信号，测试就知道它已经取到号了。"""

    def __init__(self) -> None:
        self.inner = threading.Lock()
        self.waiting = threading.Event()

    def __enter__(self):
        self.waiting.set()
        self.inner.acquire()
        return self

    def __exit__(self, *exc):
        self.inner.release()


def test_stop_cancels_calls_that_were_waiting(session, rt):
    gate = GateLock()
    session._run = gate
    gate.inner.acquire()            # 假装有一个动作正在执行
    results = {}
    t = threading.Thread(target=lambda: results.setdefault("r", data(session.call("move", {"distance_cm": 50}))))
    t.start()
    assert gate.waiting.wait(5)
    stop = data(session.stop())     # stop 不排队
    gate.inner.release()
    t.join(5)
    assert stop["ok"] is True
    assert results["r"]["result"] == "aborted"
    assert rt.car.pose()["y"] == pytest.approx(0, abs=1)


def test_calls_after_stop_run_normally(session, rt):
    session.stop()
    r = data(session.call("move", {"distance_cm": 30}))
    assert r["ok"] is True
    assert rt.car.pose()["y"] == pytest.approx(30, abs=5)


def test_halt_stops_and_cancels_queue(session, rt):
    session.halt()
    assert session._stops == 1
    assert rt.motion.abort.is_set()
