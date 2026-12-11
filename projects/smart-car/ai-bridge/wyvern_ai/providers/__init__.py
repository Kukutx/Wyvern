"""模型适配层。每个 provider 提供 chat(user_text) -> str，内部完成工具调用循环。

- claude：Anthropic 官方 SDK，云端
- openai_compat：OpenAI 兼容接口，用于本地 Ollama / LM Studio / llama.cpp server 等
"""

from __future__ import annotations

from typing import Protocol


class Provider(Protocol):
    name: str
    model: str

    def chat(self, user_text: str) -> str: ...

    def reset(self) -> None: ...
