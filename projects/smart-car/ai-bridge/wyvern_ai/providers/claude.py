"""Claude（Anthropic 官方 Python SDK）。

凭据按 SDK 默认顺序读取：ANTHROPIC_API_KEY 环境变量，或 `ant auth login` 保存的登录。
"""

from __future__ import annotations

import base64
import logging

import anthropic

from ..guard import RateLimiter
from ..prompts import build_system_prompt
from ..tools import Toolbox, ToolResult

log = logging.getLogger(__name__)

DEFAULT_MODEL = "claude-opus-5-5"
MAX_STEPS = 24  # 一句用户指令内最多来回几轮（每轮可含多个工具调用）
REQUEST_TIMEOUT_S = 60.0  # 单次请求超时；SDK 默认 10 分钟，对控制小车太长
# 对话历史超过这么多条消息就开始新对话。Opus 5.5 等模型要求历史只追加不删改（preserved thinking），
# 所以不从头部裁剪，而是整体重开；控制小车的对话很少需要很长的上下文。
MAX_HISTORY_MESSAGES = 200
# 请求频率上限：一句指令最多 MAX_STEPS 次请求，允许连续两句满额，之后平均每分钟 30 次
DEFAULT_RATE_PER_MIN = 30
DEFAULT_BURST = 2 * MAX_STEPS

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
    content.extend(
        {
            "type": "image",
            "source": {"type": "base64", "media_type": img.media_type, "data": base64.b64encode(img.data).decode()},
        }
        for img in result.images
    )
    return {"type": "tool_result", "tool_use_id": tool_use_id, "content": content}


class ClaudeProvider:
    name = "claude"

    def __init__(self, toolbox: Toolbox, model: str = DEFAULT_MODEL, effort: str = "low", client=None,
                 limiter: RateLimiter | None = None):
        self.toolbox = toolbox
        self.model = model
        # 控制小车是短指令、要求低延迟，effort 默认 low；复杂任务可以调到 medium/high
        self.effort = effort
        self.client = client or anthropic.Anthropic(timeout=REQUEST_TIMEOUT_S)
        self.limiter = limiter or RateLimiter(DEFAULT_RATE_PER_MIN, DEFAULT_BURST)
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
            # 自动缓存：工具循环里每一步都会重发前面的全部内容，缓存后这部分按约一成计价
            "cache_control": {"type": "ephemeral"},
        }
        if self.effort:
            kwargs["output_config"] = {"effort": self.effort}
        if self.model in _FALLBACK_MODELS:
            kwargs["betas"] = [_FALLBACK_BETA]
            kwargs["fallbacks"] = "default"
        return self.client.beta.messages.create(**kwargs)

    def _rollback(self, start: int) -> None:
        """出错时撤销这一句的全部历史并停车，避免留下没有结果的工具调用。

        只删除本轮追加的尾部消息，之前的历史保持不变（满足只追加的要求）。
        """
        del self.messages[start:]
        self._stop_car()

    def _stop_car(self) -> None:
        try:
            self.toolbox.motion.car.stop()
        except Exception:  # 停车失败只记日志，不影响给用户的错误提示
            log.warning("停车指令发送失败", exc_info=True)

    def chat(self, user_text: str) -> str:
        self.toolbox.new_turn()
        # 工具和提示词按小车能力生成；同一辆车每次内容相同，不影响提示词缓存
        info = self.toolbox.motion.info
        system = build_system_prompt(info, self.toolbox.camera is not None)
        tools = claude_tools(self.toolbox.specs)
        if len(self.messages) > MAX_HISTORY_MESSAGES:
            log.info("对话历史超过 %d 条，开始新对话", MAX_HISTORY_MESSAGES)
            self.reset()
        start = len(self.messages)
        self.messages.append({"role": "user", "content": user_text})
        for _ in range(MAX_STEPS):
            if not self.limiter.try_acquire():
                self._rollback(start)
                return f"请求太频繁，已停车。约 {self.limiter.retry_after():.0f} 秒后再试。"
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
                self._rollback(start)
                if "authentication" not in str(e):
                    raise
                return "没有找到 Claude 凭据：请运行 `ant auth login`，或设置 ANTHROPIC_API_KEY。"
            except Exception:
                # 任何意外都不能留下半截历史，否则之后每次请求都会因为缺少 tool_result 而失败
                self._rollback(start)
                raise

            # 原样回传 content（含 thinking 等块），这是多轮工具调用的要求
            self.messages.append({"role": "assistant", "content": resp.content})

            if resp.stop_reason == "refusal":
                self._stop_car()
                return "这条指令被模型拒绝执行，车已停下。"
            if resp.stop_reason == "pause_turn":
                continue
            if resp.stop_reason == "max_tokens":
                # 回复被截断时工具调用的参数可能不完整，不执行，整轮撤销
                self._rollback(start)
                return "模型回复过长被截断，已停车。请换个说法或把任务拆小。"

            tool_uses = [b for b in resp.content if b.type == "tool_use"]
            if not tool_uses:
                return "".join(b.text for b in resp.content if b.type == "text").strip() or "（完成）"

            try:
                results = [tool_result_block(b.id, self.toolbox.call(b.name, b.input)) for b in tool_uses]
            except Exception:
                self._rollback(start)
                raise
            self.messages.append({"role": "user", "content": results})

        self._stop_car()
        note = "这一句指令步骤太多，已停车。请把任务拆小一点再说。"
        self.messages.append({"role": "assistant", "content": note})
        return note
