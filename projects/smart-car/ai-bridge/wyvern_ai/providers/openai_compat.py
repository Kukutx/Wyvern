"""OpenAI 兼容接口：本地 Ollama（默认）、LM Studio、llama.cpp server、vLLM 等。

本地模型必须支持工具调用（tools）。Ollama 上可在 https://ollama.com/search?c=tool 查到可用模型。
"""

from __future__ import annotations

import json

from openai import APIConnectionError, APIStatusError, OpenAI

from ..prompts import SYSTEM_PROMPT
from ..tools import TOOL_SPECS, Toolbox

DEFAULT_BASE_URL = "http://localhost:11434/v1"   # Ollama
DEFAULT_MODEL = "bonsai-2:9b"                     # 约 3.2GB，支持工具调用；可换成任何带 tools 能力的模型
MAX_STEPS = 24


def openai_tools() -> list[dict]:
    return [
        {"type": "function", "function": {"name": t["name"], "description": t["description"], "parameters": t["parameters"]}}
        for t in TOOL_SPECS
    ]


class OpenAICompatProvider:
    name = "openai"

    def __init__(self, toolbox: Toolbox, model: str = DEFAULT_MODEL, base_url: str = DEFAULT_BASE_URL,
                 api_key: str = "", client=None):
        self.toolbox = toolbox
        self.model = model
        # Ollama 不校验 key，但 SDK 要求非空
        self.client = client or OpenAI(base_url=base_url, api_key=api_key or "local")
        self.tools = openai_tools()
        self.reset()

    def reset(self) -> None:
        self.messages: list[dict] = [{"role": "system", "content": SYSTEM_PROMPT}]

    def _rollback(self, start: int) -> None:
        """出错时撤销这一句的全部历史并停车，避免留下没有结果的工具调用。"""
        del self.messages[start:]
        try:
            self.toolbox.motion.car.stop()
        except Exception:  # noqa: BLE001 - 停车失败不影响错误提示
            pass

    def chat(self, user_text: str) -> str:
        self.toolbox.new_turn()
        start = len(self.messages)
        self.messages.append({"role": "user", "content": user_text})
        for _ in range(MAX_STEPS):
            try:
                resp = self.client.chat.completions.create(model=self.model, messages=self.messages, tools=self.tools)
            except APIConnectionError:
                self._rollback(start)
                return "连不上本地模型服务，确认 Ollama 已启动（ollama serve）。"
            except APIStatusError as e:
                self._rollback(start)
                return f"模型服务返回错误（{e.status_code}）：{e.message}"

            msg = resp.choices[0].message
            entry: dict = {"role": "assistant", "content": msg.content or ""}
            if msg.tool_calls:
                entry["tool_calls"] = [
                    {"id": tc.id, "type": "function",
                     "function": {"name": tc.function.name, "arguments": tc.function.arguments or "{}"}}
                    for tc in msg.tool_calls
                ]
            self.messages.append(entry)

            if not msg.tool_calls:
                return (msg.content or "").strip() or "（完成）"

            for tc in msg.tool_calls:
                try:
                    args = json.loads(tc.function.arguments or "{}")
                except json.JSONDecodeError:
                    result = json.dumps({"ok": False, "error": "参数不是合法 JSON"}, ensure_ascii=False)
                else:
                    result = self.toolbox.call(tc.function.name, args)
                self.messages.append({"role": "tool", "tool_call_id": tc.id, "content": result})

        self.toolbox.motion.car.stop()
        note = "这一句指令步骤太多，已停车。请把任务拆小一点再说。"
        self.messages.append({"role": "assistant", "content": note})
        return note
