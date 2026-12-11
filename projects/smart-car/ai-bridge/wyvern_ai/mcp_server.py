"""MCP 服务器：把小车的工具交给任何支持 MCP 的客户端（Claude Desktop、Claude Code、IDE、Agent 框架）。

这时由客户端里的模型直接调用工具，网关不调自己的模型，也不需要 API key。固件和动作层的安全约束不变
（指令过期停车、闭环续期、避障）；工具层的“每句指令”额度在这里按连续调用算：两次调用间隔超过
IDLE_RESET_S 秒视为新的一句，额度恢复。车只有一辆，动作按到达顺序一个一个执行；stop 不排队，
会打断正在执行的动作，并取消在它之前到达、还没开始的调用。

只走 stdio（客户端把网关当子进程启动），不开网络端口。
"""

from __future__ import annotations

import base64
import json
import math
import threading
import time
from collections.abc import Callable
from typing import Any

# 可选依赖：没装时 mypy 也要能过（CI 不一定装 .[mcp]），所以忽略“找不到模块”
try:
    import anyio  # type: ignore[import-not-found, unused-ignore]
    import mcp.types as types  # type: ignore[import-not-found, unused-ignore]
    from mcp.server.lowlevel import Server  # type: ignore[import-not-found, unused-ignore]
    from mcp.server.stdio import stdio_server  # type: ignore[import-not-found, unused-ignore]
except ImportError as e:  # pragma: no cover - 只在没装可选依赖时走到
    raise SystemExit('MCP 服务器需要官方 SDK：pip install -e ".[mcp]"') from e

from . import __version__
from .car import CarError
from .prompts import build_system_prompt
from .runtime import Runtime
from .tools import ToolResult

IDLE_RESET_S = 30.0
# 只读的工具：告诉客户端可以放心调用（很多客户端据此决定要不要每次都问用户）
READ_ONLY = frozenset({"get_status", "get_pose", "look", "find_object", "get_map", "wait"})

INSTRUCTIONS_TAIL = (
    "\n通过 MCP 使用时：用户的话来自你所在的客户端。一句话里的工具调用次数和累计行驶时间有上限，"
    f"超过会被拒绝；停下来向用户汇报，用户回复后（约 {IDLE_RESET_S:.0f} 秒没有调用）额度恢复。"
    "用户说停就立刻调用 stop。\n"
)


class CarSession:
    """把 Toolbox 包成 MCP 需要的样子：串行执行、stop 插队、空闲后恢复额度。call() 是阻塞的，在工作线程里跑。"""

    def __init__(self, rt: Runtime, clock: Callable[[], float] = time.monotonic):
        self.rt = rt
        self.box = rt.toolbox
        self.clock = clock
        self._run = threading.Lock()     # 同一时刻只执行一个工具
        self._state = threading.Lock()   # 保护 _stops 和急停标志的先后
        self._stops = 0                  # 每次 stop 加一；排队的调用开始前发现它变了就不再执行
        self._last = -math.inf           # 上一次调用结束的时间

    def tools(self) -> list[types.Tool]:
        out = []
        for spec in self.box.specs:
            ro = spec["name"] in READ_ONLY
            out.append(types.Tool(
                name=spec["name"],
                description=spec["description"],
                input_schema=spec["parameters"],
                # 会让车动的工具不标 destructive/open_world，按规范默认值处理（客户端会更谨慎）
                annotations=types.ToolAnnotations(read_only_hint=ro, idempotent_hint=True if ro else None),
            ))
        return out

    def instructions(self) -> str:
        return build_system_prompt(self.rt.motion.info, self.box.camera is not None) + INSTRUCTIONS_TAIL

    def call(self, name: str, args: dict[str, Any] | None) -> ToolResult:
        if name == "stop":
            return self.stop()
        with self._state:
            ticket = self._stops
        with self._run:
            with self._state:
                if ticket != self._stops:
                    return ToolResult(json.dumps(
                        {"ok": False, "result": "aborted",
                         "error": "用户已手动停车，这次调用没有执行。不要再调用移动工具，简短告诉用户已停下。"},
                        ensure_ascii=False))
                if self.clock() - self._last >= IDLE_RESET_S:
                    self.box.new_turn()
                else:
                    self.box.motion.abort.clear()
            try:
                return self.box.call(name, args)
            finally:
                self._last = self.clock()

    def stop(self) -> ToolResult:
        with self._state:
            self._stops += 1
            self.box.motion.abort.set()
        return self.box.call("stop", {})

    def halt(self) -> None:
        """客户端取消请求或断开时：停车，并让正在执行的动作尽快返回。"""
        with self._state:
            self._stops += 1
        try:
            self.box.motion.emergency_stop()
        except CarError:
            pass


def to_mcp(result: ToolResult) -> types.CallToolResult:
    content: list[types.ContentBlock] = [types.TextContent(type="text", text=result.text)]
    content.extend(types.ImageContent(type="image", data=base64.b64encode(img.data).decode("ascii"),
                                      mime_type=img.media_type) for img in result.images)
    try:
        data = json.loads(result.text)
    except ValueError:
        data = None
    failed = isinstance(data, dict) and data.get("ok") is False and "error" in data
    return types.CallToolResult(content=content, is_error=failed)


def make_server(session: CarSession) -> Server:
    async def list_tools(ctx: Any, params: Any) -> types.ListToolsResult:
        return types.ListToolsResult(tools=session.tools())

    async def call_tool(ctx: Any, params: types.CallToolRequestParams) -> types.CallToolResult:
        try:
            result = await anyio.to_thread.run_sync(session.call, params.name, dict(params.arguments or {}),
                                                    abandon_on_cancel=True)
        except anyio.get_cancelled_exc_class():
            with anyio.CancelScope(shield=True):
                await anyio.to_thread.run_sync(session.halt)
            raise
        return to_mcp(result)

    return Server(
        "wyvern-car",
        version=__version__,
        title="Wyvern 智能小车",
        instructions=session.instructions(),
        on_list_tools=list_tools,
        on_call_tool=call_tool,
    )


def serve(rt: Runtime) -> None:
    session = CarSession(rt)
    server = make_server(session)

    async def main() -> None:
        async with stdio_server() as (read, write):
            await server.run(read, write, server.create_initialization_options())

    try:
        anyio.run(main)
    except KeyboardInterrupt:
        pass
    finally:
        session.halt()
