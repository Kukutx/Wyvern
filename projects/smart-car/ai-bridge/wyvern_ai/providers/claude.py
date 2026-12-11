"""Claude（Anthropic 官方 Python SDK）。

凭据按 SDK 默认顺序读取：ANTHROPIC_API_KEY 环境变量，或 `ant auth login` 保存的登录。
"""

from __future__ import annotations

import base64

import anthropic

from ..prompts import build_system_prompt
from ..tools import ToolResult, Toolbox

DEFAULT_MODEL = "claude-opus-5-5"
MAX_STEPS = 24  # 一句用户指令内最多来回几轮（每轮可含多个工具调用）

# 支持服务端拒答回退（server-side fallback）的模型：被安全策略拒绝时由服务端自动换模型重试
_FALLBACK_MODELS = {"claude-opus-5-5", "claude-opus-5", "claude-sonnet-5-5", "claude-fable-5-1", "claude-fable-5-2"}
_FALLBACK_BETA = "server-side-fallback-2026-07-01"


def claude_tools(specs: list[dict]) -> list[dict]:
    return [
        {"name": t["name"], "description": t["description"], "input_schema": t["parameters"], "strict": True}
        for t in specs
    ]


def tool_result_block(tool_use_id: str, result: ToolResult) -> dict:
    """工具结果；有图片时把图片放进同一个 tool_result，模型能直接看到。"""
    if not result.images:
        return {"type": "tool_result", "tool_use_id": tool_use_id, "content": result.text}
    content: list[dict] = [{"type": "text", "text": result.text}]
    for img in result.images:
        content.append({
            "type": "image",
            "source": {"type": "base64", "media_type": img.media_type, "data": base64.b64encode(img.data).decode()},
        })
    return {"type": "tool_result", "tool_use_id": tool_use_id, "content": content}


class ClaudeProvider:
    name = "claude"

    def __init__(self, toolbox: Toolbox, model: str = DEFAULT_MODEL, effort: str = "low", client=None):
        self.toolbox = toolbox
        self.model = model
        # 控制小车是短指令、要求低延迟，effort 默认 low；复杂任务可以调到 medium/high
        self.effort = effort
        self.client = client or anthropic.Anthropic()
        self.messages: list[dict] = []

    def reset(self) -> None:
        self.messages = []

    def _create(self, system: str, tools: list[dict]):
        kwargs: dict = {
            "model": self.model,
            "max_tokens": 16000,
            "system": system,
            "tools": tools,
            "messages": self.messages,
        }
        if self.effort:
            kwargs["output_config"] = {"effort": self.effort}
        if self.model in _FALLBACK_MODELS:
            kwargs["betas"] = [_FALLBACK_BETA]
            kwargs["fallbacks"] = "default"
        return self.client.beta.messages.create(**kwargs)

    def _rollback(self, start: int) -> None:
        """出错时撤销这一句的全部历史并停车，避免留下没有结果的工具调用。"""
        del self.messages[start:]
        try:
            self.toolbox.motion.car.stop()
        except Exception:  # noqa: BLE001 - 停车失败不影响错误提示
            pass

    def chat(self, user_text: str) -> str:
        self.toolbox.new_turn()
        # 工具和提示词按小车能力生成；同一辆车每次内容相同，不影响提示词缓存
        info = self.toolbox.motion.info
        system = build_system_prompt(info, self.toolbox.camera is not None)
        tools = claude_tools(self.toolbox.specs)
        start = len(self.messages)
        self.messages.append({"role": "user", "content": user_text})
        for _ in range(MAX_STEPS):
            try:
                resp = self._create(system, tools)
            except anthropic.AuthenticationError:
                self._rollback(start)
                return "Claude 认证失败：请运行 `ant auth login` 或设置 ANTHROPIC_API_KEY。"
            except anthropic.RateLimitError:
                self._rollback(start)
                return "Claude 请求过于频繁，稍后再试。"
            except anthropic.APIStatusError as e:
                self._rollback(start)
                return f"Claude 接口错误（{e.status_code}）：{e.message}"
            except anthropic.APIConnectionError:
                self._rollback(start)
                return "连不上 Claude 接口，检查电脑网络。"
            except TypeError as e:
                # SDK 找不到任何凭据时在发请求前抛 TypeError
                if "authentication" not in str(e):
                    raise
                self._rollback(start)
                return "没有找到 Claude 凭据：请运行 `ant auth login`，或设置 ANTHROPIC_API_KEY。"

            # 原样回传 content（含 thinking 等块），这是多轮工具调用的要求
            self.messages.append({"role": "assistant", "content": resp.content})

            if resp.stop_reason == "refusal":
                self.toolbox.motion.car.stop()
                return "这条指令被模型拒绝执行，车已停下。"
            if resp.stop_reason == "pause_turn":
                continue

            tool_uses = [b for b in resp.content if b.type == "tool_use"]
            if not tool_uses:
                return "".join(b.text for b in resp.content if b.type == "text").strip() or "（完成）"

            results = [tool_result_block(b.id, self.toolbox.call(b.name, b.input)) for b in tool_uses]
            self.messages.append({"role": "user", "content": results})

        self.toolbox.motion.car.stop()
        note = "这一句指令步骤太多，已停车。请把任务拆小一点再说。"
        self.messages.append({"role": "assistant", "content": note})
        return note
