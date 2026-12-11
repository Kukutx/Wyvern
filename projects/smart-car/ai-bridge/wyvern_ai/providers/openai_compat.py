"""OpenAI 兼容接口：本地 Ollama（默认）、LM Studio、llama.cpp server、vLLM 等。

本地模型必须支持工具调用（tools）。Ollama 上可在 https://ollama.com/search?c=tool 查到可用模型。
look 工具拍到的照片以 data URL 附在下一条 user 消息里，需要模型支持看图（vision）。
"""

from __future__ import annotations

import base64
import json

from openai import APIConnectionError, APIStatusError, OpenAI

from ..prompts import build_system_prompt
from ..tools import Toolbox

DEFAULT_BASE_URL = "http://localhost:11434/v1"   # Ollama
DEFAULT_MODEL = "bonsai-2:9b"                     # 约 3.2GB，支持工具调用和看图；可换成任何带 tools 能力的模型
MAX_STEPS = 24


def openai_tools(specs: list[dict]) -> list[dict]:
    return [
        {"type": "function",
         "function": {"name": t["name"], "description": t["description"], "parameters": t["parameters"]}}
        for t in specs
    ]


class OpenAICompatProvider:
    name = "openai"

    def __init__(self, toolbox: Toolbox, model: str = DEFAULT_MODEL, base_url: str = DEFAULT_BASE_URL,
                 api_key: str = "", client=None):
        self.toolbox = toolbox
        self.model = model
        # Ollama 不校验 key，但 SDK 要求非空
        self.client = client or OpenAI(base_url=base_url, api_key=api_key or "local")
        self.reset()

    def reset(self) -> None:
        self.messages: list[dict] = [{"role": "system", "content": ""}]

    def _rollback(self, start: int) -> None:
        """出错时撤销这一句的全部历史并停车，避免留下没有结果的工具调用。"""
        del self.messages[start:]
        try:
            self.toolbox.motion.car.stop()
        except Exception:  # noqa: BLE001 - 停车失败不影响错误提示
            pass

    def chat(self, user_text: str) -> str:
        self.toolbox.new_turn()
        # 系统提示词和工具按小车能力生成（连上车之前用默认能力，连上后自动更新）
        self.messages[0] = {"role": "system",
                            "content": build_system_prompt(self.toolbox.motion.info, self.toolbox.camera is not None)}
        tools = openai_tools(self.toolbox.specs)
        start = len(self.messages)
        self.messages.append({"role": "user", "content": user_text})
        for _ in range(MAX_STEPS):
            try:
                resp = self.client.chat.completions.create(model=self.model, messages=self.messages, tools=tools)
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

            images = []
            for tc in msg.tool_calls:
                try:
                    args = json.loads(tc.function.arguments or "{}")
                except json.JSONDecodeError:
                    text = json.dumps({"ok": False, "error": "参数不是合法 JSON"}, ensure_ascii=False)
                else:
                    result = self.toolbox.call(tc.function.name, args)
                    text = result.text
                    images += result.images
                self.messages.append({"role": "tool", "tool_call_id": tc.id, "content": text})
            if images:
                # tool 消息只能放文本，图片跟在后面的 user 消息里
                parts: list[dict] = [{"type": "text", "text": "这是 look 工具拍到的照片："}]
                for img in images:
                    url = f"data:{img.media_type};base64,{base64.b64encode(img.data).decode()}"
                    parts.append({"type": "image_url", "image_url": {"url": url}})
                self.messages.append({"role": "user", "content": parts})

        self.toolbox.motion.car.stop()
        note = "这一句指令步骤太多，已停车。请把任务拆小一点再说。"
        self.messages.append({"role": "assistant", "content": note})
        return note
