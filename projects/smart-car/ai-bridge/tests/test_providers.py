"""用假客户端验证两种模型适配层的工具调用循环，不访问网络。"""

import json
from types import SimpleNamespace as NS

import pytest

from wyvern_ai.camera import SimCamera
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
