"""用假客户端验证两种模型适配层的工具调用循环，不访问网络。"""

import json
from types import SimpleNamespace as NS

import pytest

from wyvern_ai.camera import SimCamera
from wyvern_ai.guard import RateLimiter
from wyvern_ai.providers import claude as claude_mod
from wyvern_ai.providers import openai_compat as openai_mod
from wyvern_ai.providers.claude import ClaudeProvider, claude_tools
from wyvern_ai.providers.openai_compat import OpenAICompatProvider
from wyvern_ai.tools import Toolbox, build_specs


class FakeAnthropic:
    def __init__(self, responses):
        self.responses = list(responses)
        self.calls = []
        self.beta = NS(messages=NS(create=self._create))

    def _create(self, **kwargs):
        self.calls.append({**kwargs, "messages": list(kwargs["messages"])})  # 拷贝：调用方之后会继续追加
        return self.responses.pop(0)


def tool_use(id_, name, **input_):
    return NS(type="tool_use", id=id_, name=name, input=input_)


def text(t):
    return NS(type="text", text=t)


def test_claude_loop_runs_tools_and_returns_text(toolbox, sim):
    client = FakeAnthropic([
        NS(stop_reason="tool_use",
           content=[tool_use("t1", "move", distance_cm=30), tool_use("t2", "turn", degrees=90)]),
        NS(stop_reason="end_turn", content=[text("已前进约 30 厘米并右转。")]),
    ])
    p = ClaudeProvider(toolbox, client=client)
    reply = p.chat("前进30厘米然后右转")
    assert reply == "已前进约 30 厘米并右转。"
    pose = sim.pose()
    assert pose["y"] == pytest.approx(30, abs=1.5) and pose["heading"] == pytest.approx(90, abs=2)

    # 第二次请求带上了两个 tool_result，放在同一条 user 消息里
    second = client.calls[1]["messages"]
    results = second[-1]["content"]
    assert [r["tool_use_id"] for r in results] == ["t1", "t2"]
    assert json.loads(results[0]["content"])["result"] == "done"
    # 默认模型启用服务端拒答回退和低 effort
    assert client.calls[0]["fallbacks"] == "default"
    assert client.calls[0]["output_config"] == {"effort": "low"}


def test_claude_refusal_stops_car(toolbox):
    client = FakeAnthropic([NS(stop_reason="refusal", content=[])])
    reply = ClaudeProvider(toolbox, client=client).chat("...")
    assert "拒绝" in reply


def test_claude_tools_strict():
    assert all(t["strict"] for t in claude_tools(build_specs(sim_info())))


def sim_info():
    from wyvern_ai.sim import SimCar

    return SimCar().info()


def test_claude_sends_capability_tools_and_prompt(toolbox, basic_toolbox):
    for tb, expect_scan in ((toolbox, True), (basic_toolbox, False)):
        client = FakeAnthropic([NS(stop_reason="end_turn", content=[text("好")])])
        ClaudeProvider(tb, client=client).chat("你能做什么")
        names = {t["name"] for t in client.calls[0]["tools"]}
        assert ("scan" in names) is expect_scan
        assert ("scan" in client.calls[0]["system"]) is expect_scan


def test_claude_look_sends_image(motion, sim):
    tb = Toolbox(motion, camera=SimCamera(sim))
    client = FakeAnthropic([
        NS(stop_reason="tool_use", content=[tool_use("t1", "look")]),
        NS(stop_reason="end_turn", content=[text("前面是一面蓝色的墙。")]),
    ])
    assert ClaudeProvider(tb, client=client).chat("前面有什么") == "前面是一面蓝色的墙。"
    block = client.calls[1]["messages"][-1]["content"][0]
    assert block["type"] == "tool_result"
    kinds = [c["type"] for c in block["content"]]
    assert kinds == ["text", "image"] and block["content"][1]["source"]["media_type"] == "image/png"


class FakeOpenAI:
    def __init__(self, messages):
        self.queue = list(messages)
        self.calls = []
        self.chat = NS(completions=NS(create=self._create))

    def _create(self, **kwargs):
        self.calls.append({**kwargs, "messages": list(kwargs["messages"])})
        return NS(choices=[NS(message=self.queue.pop(0))])


def tc(id_, name, args):
    return NS(id=id_, function=NS(name=name, arguments=json.dumps(args)))


def test_openai_compat_loop(toolbox, sim):
    client = FakeOpenAI([
        NS(content="", tool_calls=[tc("c1", "move", {"distance_cm": -30})]),
        NS(content="后退了约 30 厘米。", tool_calls=None),
    ])
    p = OpenAICompatProvider(toolbox, client=client)
    assert p.chat("后退30厘米") == "后退了约 30 厘米。"
    assert sim.pose()["y"] == pytest.approx(-30, abs=1.5)
    msgs = client.calls[1]["messages"]
    assert msgs[-1]["role"] == "tool" and msgs[-1]["tool_call_id"] == "c1"


def test_openai_compat_look_appends_image(motion, sim):
    tb = Toolbox(motion, camera=SimCamera(sim))
    client = FakeOpenAI([
        NS(content="", tool_calls=[tc("c1", "look", {})]),
        NS(content="看到一面墙。", tool_calls=None),
    ])
    assert OpenAICompatProvider(tb, client=client).chat("看看前面") == "看到一面墙。"
    msgs = client.calls[1]["messages"]
    assert msgs[-2]["role"] == "tool"
    assert msgs[-1]["role"] == "user"
    assert msgs[-1]["content"][1]["image_url"]["url"].startswith("data:image/png;base64,")


def test_openai_compat_bad_json_args(toolbox):
    client = FakeOpenAI([
        NS(content="", tool_calls=[NS(id="c1", function=NS(name="move", arguments="{oops"))]),
        NS(content="参数有误。", tool_calls=None),
    ])
    p = OpenAICompatProvider(toolbox, client=client)
    assert p.chat("x") == "参数有误。"
    assert "JSON" in client.calls[1]["messages"][-1]["content"]


# ---------------------------------------------------------------------------
# 异常安全、限速、历史上限
# ---------------------------------------------------------------------------

class StopCounter:
    """包一层小车，记录 stop 被调用的次数。"""

    def __init__(self, car):
        self.car = car
        self.stops = 0

    def __getattr__(self, name):
        return getattr(self.car, name)

    def stop(self):
        self.stops += 1
        return self.car.stop()


def test_claude_request_uses_prompt_cache(toolbox):
    client = FakeAnthropic([NS(stop_reason="end_turn", content=[text("好")])])
    ClaudeProvider(toolbox, client=client).chat("你好")
    assert client.calls[0]["cache_control"] == {"type": "ephemeral"}


def test_claude_tool_crash_rolls_back_history(toolbox, monkeypatch):
    client = FakeAnthropic([NS(stop_reason="tool_use", content=[tool_use("t1", "move", distance_cm=10)])])
    p = ClaudeProvider(toolbox, client=client)
    p.messages = [{"role": "user", "content": "旧"}, {"role": "assistant", "content": "旧回复"}]
    monkeypatch.setattr(toolbox, "call", lambda *a, **k: (_ for _ in ()).throw(RuntimeError("boom")))
    stopper = StopCounter(toolbox.motion.car)
    toolbox.motion.car = stopper
    with pytest.raises(RuntimeError):
        p.chat("前进")
    # 本轮追加的内容全部撤销，之前的历史原样保留；车被停下
    assert p.messages == [{"role": "user", "content": "旧"}, {"role": "assistant", "content": "旧回复"}]
    assert stopper.stops >= 1


def test_claude_unexpected_api_error_rolls_back(toolbox):
    class Boom:
        beta = NS(messages=NS(create=lambda **k: (_ for _ in ()).throw(ValueError("bad"))))

    p = ClaudeProvider(toolbox, client=Boom())
    with pytest.raises(ValueError, match="bad"):
        p.chat("x")
    assert p.messages == []


def test_claude_max_tokens_truncation_does_not_run_tools(toolbox, sim):
    client = FakeAnthropic([NS(stop_reason="max_tokens", content=[tool_use("t1", "move", distance_cm=50)])])
    p = ClaudeProvider(toolbox, client=client)
    reply = p.chat("前进")
    assert "截断" in reply and p.messages == []
    assert sim.pose()["y"] == 0


def test_claude_rate_limited(toolbox):
    client = FakeAnthropic([NS(stop_reason="end_turn", content=[text("1")])])
    limiter = RateLimiter(per_minute=1, burst=1, clock=lambda: 0.0)
    p = ClaudeProvider(toolbox, client=client, limiter=limiter)
    assert p.chat("a") == "1"
    reply = p.chat("b")
    assert "频繁" in reply and len(client.calls) == 1
    assert len(p.messages) == 2      # 被限速的那一句没有留在历史里


def test_claude_history_cap_starts_new_conversation(toolbox, monkeypatch):
    monkeypatch.setattr(claude_mod, "MAX_HISTORY_MESSAGES", 4)
    client = FakeAnthropic([NS(stop_reason="end_turn", content=[text(str(i))]) for i in range(4)])
    p = ClaudeProvider(toolbox, client=client)
    for i in range(3):
        p.chat(f"第{i}句")
    assert len(p.messages) == 6
    p.chat("第3句")                   # 超过上限：先清空再开始
    assert [m["content"] for m in p.messages if m["role"] == "user"] == ["第3句"]


def test_openai_empty_choices(toolbox):
    class Empty:
        chat = NS(completions=NS(create=lambda **k: NS(choices=[])))

    p = OpenAICompatProvider(toolbox, client=Empty())
    assert "空回复" in p.chat("x")
    assert len(p.messages) == 1       # 只剩系统提示


def test_openai_non_object_args_and_custom_tools_rejected(toolbox, sim):
    custom = NS(id="c0", type="custom", custom=NS(name="move", input="{}"))
    client = FakeOpenAI([
        NS(content="", tool_calls=[custom, NS(id="c1", function=NS(name="move", arguments="[1, 2]"))]),
        NS(content="好的", tool_calls=None),
    ])
    p = OpenAICompatProvider(toolbox, client=client)
    assert p.chat("x") == "好的"
    sent = client.calls[1]["messages"]
    assert [m.get("tool_call_id") for m in sent if m["role"] == "tool"] == ["c1"]
    assert "JSON 对象" in sent[-1]["content"]
    assert sim.pose()["y"] == 0


def test_openai_tool_crash_rolls_back(toolbox, monkeypatch):
    client = FakeOpenAI([NS(content="", tool_calls=[tc("c1", "move", {"distance_cm": 10})])])
    p = OpenAICompatProvider(toolbox, client=client)
    monkeypatch.setattr(toolbox, "call", lambda *a, **k: (_ for _ in ()).throw(RuntimeError("boom")))
    with pytest.raises(RuntimeError):
        p.chat("x")
    assert len(p.messages) == 1


def test_openai_history_cap(toolbox, monkeypatch):
    monkeypatch.setattr(openai_mod, "MAX_HISTORY_MESSAGES", 3)
    client = FakeOpenAI([NS(content=str(i), tool_calls=None) for i in range(3)])
    p = OpenAICompatProvider(toolbox, client=client)
    p.chat("a")
    p.chat("b")
    assert len(p.messages) == 5
    p.chat("c")
    assert [m["content"] for m in p.messages] == [p.messages[0]["content"], "c", "2"]
