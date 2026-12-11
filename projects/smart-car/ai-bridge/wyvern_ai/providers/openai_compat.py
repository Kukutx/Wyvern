"""OpenAI 兼容接口：本地 Ollama（默认）、LM Studio、llama.cpp server、vLLM 等。

本地模型必须支持工具调用（tools）。Ollama 上可在 https://ollama.com/search?c=tool 查到可用模型。
look 工具拍到的照片以 data URL 附在下一条 user 消息里，需要模型支持看图（vision）。
"""

from __future__ import annotations

import base64
import json
import logging
from typing import Any

from openai import APIConnectionError, APIStatusError, OpenAI

from ..guard import RateLimiter
from ..prompts import build_system_prompt
from ..tools import Toolbox

log = logging.getLogger(__name__)

DEFAULT_BASE_URL = "http://localhost:11434/v1"   # Ollama
DEFAULT_MODEL = "bonsai-2:9b"                     # 约 3.2GB，支持工具调用和看图；可换成任何带 tools 能力的模型
MAX_STEPS = 24
REQUEST_TIMEOUT_S = 120.0     # 本地模型在 CPU 上可能较慢，比云端放宽
MAX_HISTORY_MESSAGES = 200    # 超过就开始新对话（与 Claude 适配层一致）
DEFAULT_RATE_PER_MIN = 60     # 本地模型不花钱，限速只防死循环
DEFAULT_BURST = 2 * MAX_STEPS


def openai_tools(specs: list[dict]) -> list[Any]:
    return [
        {"type": "function",
         "function": {"name": t["name"], "description": t["description"], "parameters": t["parameters"]}}
        for t in specs
    ]


class OpenAICompatProvider:
    name = "openai"

    def __init__(self, toolbox: Toolbox, model: str = DEFAULT_MODEL, base_url: str = DEFAULT_BASE_URL,
                 api_key: str = "", client=None, limiter: RateLimiter | None = None):
        self.toolbox = toolbox
        self.model = model
        # Ollama 不校验 key，但 SDK 要求非空
        self.client = client or OpenAI(base_url=base_url, api_key=api_key or "local", timeout=REQUEST_TIMEOUT_S)
        self.limiter = limiter or RateLimiter(DEFAULT_RATE_PER_MIN, DEFAULT_BURST)
        self.reset()

    def reset(self) -> None:
        self.messages: list[Any] = [{"role": "system", "content": ""}]

    def _rollback(self, start: int) -> None:
        """出错时撤销这一句的全部历史并停车，避免留下没有结果的工具调用。"""
        del self.messages[start:]
        self._stop_car()

    def _stop_car(self) -> None:
        try:
            self.toolbox.motion.car.stop()
        except Exception:  # 停车失败只记日志，不影响给用户的错误提示
            log.warning("停车指令发送失败", exc_info=True)

    def chat(self, user_text: str) -> str:
        self.toolbox.new_turn()
        if len(self.messages) > MAX_HISTORY_MESSAGES:
            log.info("对话历史超过 %d 条，开始新对话", MAX_HISTORY_MESSAGES)
            self.reset()
        # 系统提示词和工具按小车能力生成（连上车之前用默认能力，连上后自动更新）
        self.messages[0] = {"role": "system",
                            "content": build_system_prompt(self.toolbox.motion.info, self.toolbox.camera is not None)}
        tools = openai_tools(self.toolbox.specs)
        start = len(self.messages)
        self.messages.append({"role": "user", "content": user_text})
        try:
            return self._loop(start, tools)
        except Exception:
            # 任何意外都不能留下半截历史（有 tool_calls 却没有对应的 tool 消息，之后每次请求都会出错）
            self._rollback(start)
            raise

    def _loop(self, start: int, tools: list[Any]) -> str:
        for _ in range(MAX_STEPS):
            if not self.limiter.try_acquire():
                self._rollback(start)
                return f"请求太频繁，已停车。约 {self.limiter.retry_after():.0f} 秒后再试。"
            try:
                resp = self.client.chat.completions.create(model=self.model, messages=self.messages, tools=tools)
            except APIConnectionError:
                self._rollback(start)
                return "连不上本地模型服务，确认 Ollama 已启动（ollama serve）。"
            except APIStatusError as e:
                self._rollback(start)
                return f"模型服务返回错误（{e.status_code}）：{e.message}"

            if not resp.choices:
                self._rollback(start)
                return "模型服务返回了空回复，已停车。"
            msg = resp.choices[0].message
            # 只认 function 类型的工具调用；自定义类型（custom tool）不在白名单里
            calls: list[Any] = [tc for tc in (msg.tool_calls or []) if getattr(tc, "function", None) is not None]
            entry: dict[str, Any] = {"role": "assistant", "content": msg.content or ""}
            if calls:
                entry["tool_calls"] = [
                    {"id": tc.id, "type": "function",
                     "function": {"name": tc.function.name, "arguments": tc.function.arguments or "{}"}}
                    for tc in calls
                ]
            self.messages.append(entry)

            if not calls:
                return (msg.content or "").strip() or "（完成）"

            images = []
            for tc in calls:
                try:
                    args = json.loads(tc.function.arguments or "{}")
                except json.JSONDecodeError:
                    args = None
                if not isinstance(args, dict):
                    text = json.dumps({"ok": False, "error": "参数必须是 JSON 对象"}, ensure_ascii=False)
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

        self._stop_car()
        note = "这一句指令步骤太多，已停车。请把任务拆小一点再说。"
        self.messages.append({"role": "assistant", "content": note})
        return note
