"""给大模型用的工具：定义（与模型厂商无关的 JSON Schema）+ 执行 + 安全限制。

各厂商的适配层（providers/）只负责把这里的定义转换成自己的格式。
"""

from __future__ import annotations

import json
from collections.abc import Callable
from dataclasses import dataclass, field
from typing import Any

from .motion import Motion

# 单次对话（用户说一句话）内的上限，防止模型陷入循环让车一直跑
MAX_TOOL_CALLS_PER_TURN = 20
MAX_MOTION_S_PER_TURN = 60.0
MAX_MOVE_CM = 300
MAX_TURN_DEG = 720
MAX_WAIT_S = 10


def _schema(props: dict, required: list[str]) -> dict:
    return {"type": "object", "properties": props, "required": required, "additionalProperties": False}


TOOL_SPECS: list[dict] = [
    {
        "name": "move",
        "description": (
            "直线行驶指定距离。正数前进，负数后退。距离按标定速度估算，误差约 10%~20%。"
            "前方障碍小于 20cm 时小车会自动停下，结果里 result=blocked。"
        ),
        "parameters": _schema(
            {"distance_cm": {"type": "number", "description": f"厘米，-{MAX_MOVE_CM} 到 {MAX_MOVE_CM}"}},
            ["distance_cm"],
        ),
    },
    {
        "name": "turn",
        "description": "原地转向。正数右转（顺时针），负数左转。角度按标定角速度估算。",
        "parameters": _schema(
            {"degrees": {"type": "number", "description": f"度，-{MAX_TURN_DEG} 到 {MAX_TURN_DEG}"}},
            ["degrees"],
        ),
    },
    {
        "name": "drive",
        "description": (
            "底层控制：按摇杆量行驶一段时间，用于弧线、慢速等 move/turn 表达不了的动作。"
            "x 为左右（右为正），y 为前后（前为正），都在 -100..100；x=50,y=100 是边前进边右转的弧线。"
        ),
        "parameters": _schema(
            {
                "x": {"type": "integer", "description": "-100..100，右为正"},
                "y": {"type": "integer", "description": "-100..100，前为正"},
                "speed": {"type": "integer", "description": "速度档 20..100"},
                "duration_ms": {"type": "integer", "description": "持续时间 100..5000 毫秒"},
            },
            ["x", "y", "speed", "duration_ms"],
        ),
    },
    {
        "name": "stop",
        "description": "立即停车。",
        "parameters": _schema({}, []),
    },
    {
        "name": "get_status",
        "description": "读取小车状态：前方距离（cm，null 表示没测到或超过 4 米）、是否被障碍拦截、是否在动。",
        "parameters": _schema({}, []),
    },
    {
        "name": "wait",
        "description": "原地等待若干秒（车保持停止）。",
        "parameters": _schema({"seconds": {"type": "number", "description": f"0..{MAX_WAIT_S}"}}, ["seconds"]),
    },
]


def _clamp(v: float, lo: float, hi: float) -> float:
    return max(lo, min(hi, v))


@dataclass
class ToolEvent:
    name: str
    args: dict
    result: dict


@dataclass
class Toolbox:
    motion: Motion
    on_event: Callable[[ToolEvent], None] | None = None
    calls: int = 0
    motion_s: float = 0.0
    events: list[ToolEvent] = field(default_factory=list)

    def new_turn(self) -> None:
        self.motion.abort.clear()
        self.calls = 0
        self.motion_s = 0.0
        self.events = []

    def call(self, name: str, args: dict[str, Any] | None) -> str:
        """执行一个工具，返回给模型的 JSON 字符串。出错也返回 JSON（ok=false），不抛异常。"""
        args = dict(args or {})
        try:
            result = self._dispatch(name, args)
        except (TypeError, ValueError, KeyError) as e:
            result = {"ok": False, "error": f"参数错误：{e}"}
        event = ToolEvent(name, args, result)
        self.events.append(event)
        if self.on_event:
            self.on_event(event)
        return json.dumps(result, ensure_ascii=False)

    def _budget_left(self, seconds: float) -> str | None:
        if self.motion_s + seconds > MAX_MOTION_S_PER_TURN:
            return f"本轮累计行驶时间将超过 {MAX_MOTION_S_PER_TURN:.0f} 秒上限，请先向用户确认"
        return None

    def _dispatch(self, name: str, args: dict) -> dict:
        self.calls += 1
        if self.calls > MAX_TOOL_CALLS_PER_TURN:
            self.motion.car.stop()
            return {"ok": False, "error": f"本轮工具调用超过 {MAX_TOOL_CALLS_PER_TURN} 次，已停车。请向用户汇报并等待新指令。"}

        m = self.motion
        if m.abort.is_set() and name in ("move", "turn", "drive", "wait"):
            return {"ok": False, "error": "用户已手动停车，本轮剩余动作全部取消。不要再调用移动工具，简短告诉用户已停下。"}
        if name == "move":
            dist = _clamp(float(args["distance_cm"]), -MAX_MOVE_CM, MAX_MOVE_CM)
            secs = abs(dist) / m.calib.cm_per_s
            if err := self._budget_left(secs):
                return {"ok": False, "error": err}
            self.motion_s += secs
            out = m.move(dist).to_dict()
            out["requested_cm"] = dist
            return out
        if name == "turn":
            deg = _clamp(float(args["degrees"]), -MAX_TURN_DEG, MAX_TURN_DEG)
            secs = abs(deg) / m.calib.deg_per_s
            if err := self._budget_left(secs):
                return {"ok": False, "error": err}
            self.motion_s += secs
            out = m.turn(deg).to_dict()
            out["requested_deg"] = deg
            return out
        if name == "drive":
            x = int(_clamp(int(args["x"]), -100, 100))
            y = int(_clamp(int(args["y"]), -100, 100))
            speed = int(_clamp(int(args["speed"]), 20, 100))
            ms = int(_clamp(int(args["duration_ms"]), 100, 5000))
            if err := self._budget_left(ms / 1000):
                return {"ok": False, "error": err}
            self.motion_s += ms / 1000
            return m.run(x, y, speed, ms).to_dict()
        if name == "stop":
            return {"ok": True, "car": m.car.stop().to_dict()}
        if name == "get_status":
            return {"ok": True, "car": m.car.status().to_dict()}
        if name == "wait":
            secs = _clamp(float(args["seconds"]), 0, MAX_WAIT_S)
            if not m.wait(secs):
                return {"ok": False, "result": "aborted", "detail": "等待被手动停车打断"}
            return {"ok": True, "waited_s": secs}
        return {"ok": False, "error": f"没有这个工具：{name}"}
