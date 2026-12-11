"""给大模型用的工具：定义（与模型厂商无关的 JSON Schema）+ 执行 + 安全限制。

工具清单按小车能力生成（/api/info）：装了舵机才有 scan，装了循迹传感器才有 follow_line，
接了摄像头才有 look。各厂商的适配层（providers/）只负责把这里的定义转换成自己的格式。
"""

from __future__ import annotations

import json
import logging
import math
from collections.abc import Callable
from dataclasses import dataclass, field
from typing import Any

from .camera import Camera, Image
from .car import CarError, CarInfo, Unsupported
from .motion import Motion
from .skills import Skill

log = logging.getLogger(__name__)

# 单次对话（用户说一句话）内的上限，防止模型陷入循环让车一直跑
MAX_TOOL_CALLS_PER_TURN = 20
MAX_MOTION_S_PER_TURN = 60.0
MAX_MOVE_CM = 300
MAX_TURN_DEG = 720
MAX_WAIT_S = 10
MAX_GOTO_CM = 300
MAX_LINE_S = 60
MIN_SPEED, MAX_SPEED = 20, 100        # 速度档；低于 20 电机带不动
MIN_DRIVE_MS, MAX_DRIVE_MS = 100, 5000

MOTION_TOOLS = {"move", "turn", "drive", "go_to", "follow_line", "scan", "wait"}


def _schema(props: dict, required: list[str] | None = None) -> dict:
    return {"type": "object", "properties": props, "required": list(props) if required is None else required,
            "additionalProperties": False}


def _speed_prop() -> dict:
    return {"type": "integer", "description": "速度档 20..100；不确定就用 60，精细动作用 30~40"}


def build_specs(info: CarInfo, has_camera: bool = False) -> list[dict]:
    """按小车能力生成工具定义。所有 schema 都满足严格模式（每个属性都在 required 里）。"""
    closed = info.has("encoders")
    obstacle = info.limit("obstacle_cm")
    accuracy = "按码盘闭环控制，误差约 2%~5%" if closed else "按标定速度和时间估算，误差约 10%~20%"
    specs: list[dict] = [
        {
            "name": "move",
            "description": (
                f"直线行驶指定距离。正数前进，负数后退。{accuracy}。"
                f"前方障碍小于 {obstacle}cm 时小车会自动停下，结果里 result=blocked。"
            ),
            "parameters": _schema({
                "distance_cm": {"type": "number", "description": f"厘米，-{MAX_MOVE_CM} 到 {MAX_MOVE_CM}"},
                "speed": _speed_prop(),
            }),
        },
        {
            "name": "turn",
            "description": f"原地转向。正数右转（顺时针），负数左转。{accuracy}。",
            "parameters": _schema({
                "degrees": {"type": "number", "description": f"度，-{MAX_TURN_DEG} 到 {MAX_TURN_DEG}"},
                "speed": _speed_prop(),
            }),
        },
        {
            "name": "go_to",
            "description": (
                "开到坐标点 (x, y)，单位 cm：起点（或上次 reset_pose 的位置）为原点，起点车头方向为 +y，右手边为 +x。"
                "会先原地转向目标再直行。途中被障碍挡住会停下并返回 blocked。"
                + ("" if closed else "没有码盘，位置靠推算，走得越多越不准。")
            ),
            "parameters": _schema({
                "x": {"type": "number", "description": "cm，右为正"},
                "y": {"type": "number", "description": "cm，起点车头方向为正"},
                "speed": _speed_prop(),
            }),
        },
        {
            "name": "drive",
            "description": (
                "底层控制：按摇杆量行驶一段时间，用于弧线、慢速等 move/turn 表达不了的动作。"
                "x 为左右（右为正），y 为前后（前为正），都在 -100..100；x=50,y=100 是边前进边右转的弧线。"
                + ("" if closed else "用过之后 get_pose 的推算位置不再可靠。")
            ),
            "parameters": _schema({
                "x": {"type": "integer", "description": "-100..100，右为正"},
                "y": {"type": "integer", "description": "-100..100，前为正"},
                "speed": {"type": "integer", "description": "速度档 20..100"},
                "duration_ms": {"type": "integer", "description": "持续时间 100..5000 毫秒"},
            }),
        },
        {"name": "stop", "description": "立即停车。", "parameters": _schema({})},
        {
            "name": "get_status",
            "description": "读取小车状态：前方距离（cm，null 表示没测到或超过量程）、是否被障碍拦截、是否在动"
                           + ("、电池电压" if info.has("battery") else "") + "。",
            "parameters": _schema({}),
        },
        {
            "name": "get_pose",
            "description": "读取当前位置和朝向（x、y 单位 cm，heading 为顺时针角度，0 表示起点车头方向）。"
                           + ("来自码盘里程计。" if closed else "没有码盘，是按已执行动作推算的估计值。"),
            "parameters": _schema({}),
        },
        {
            "name": "reset_pose",
            "description": "把当前位置设为原点、当前车头方向设为 +y。用户说“以这里为起点”时用。",
            "parameters": _schema({}),
        },
        {
            "name": "wait",
            "description": "原地等待若干秒（车保持停止）。",
            "parameters": _schema({"seconds": {"type": "number", "description": f"0..{MAX_WAIT_S}"}}),
        },
    ]
    if info.has("servo") and info.has("ultrasonic"):
        lim = info.limit("servo_max_deg")
        specs.append({
            "name": "scan",
            "description": (
                "车不动，舵机带着超声波左右转动测距，返回每个角度的距离（角度右为正，0 为正前方）"
                "和最空旷的方向 most_open_angle。找路、绕开障碍前先扫一下。"
            ),
            "parameters": _schema({
                "from_deg": {"type": "integer", "description": f"起始角度，-{lim}..{lim}，常用 -60"},
                "to_deg": {"type": "integer", "description": f"结束角度，-{lim}..{lim}，常用 60"},
                "step_deg": {"type": "integer", "description": "步长 5..90，常用 20"},
            }),
        })
    if info.has("line"):
        specs.append({
            "name": "follow_line",
            "description": "沿地上的黑线自动行驶若干秒。丢线超过 1.5 秒会停下并返回 result=lost。",
            "parameters": _schema({
                "seconds": {"type": "number", "description": f"1..{MAX_LINE_S}"},
                "speed": {"type": "integer", "description": "速度档 20..100，循迹建议 30~50"},
            }),
        })
    if has_camera:
        specs.append({
            "name": "look",
            "description": "用车头摄像头拍一张照片，看清前方有什么。需要识别物体、颜色、判断能不能过去时用。",
            "parameters": _schema({}),
        })
    return specs


class ArgError(ValueError):
    """模型给的参数不合法。错误信息会原样返回给模型，所以要写清楚允许的范围。"""


def _to_float(key: str, v: Any) -> float:
    if isinstance(v, bool) or not isinstance(v, int | float | str):
        raise ArgError(f"{key} 应该是数字，收到 {v!r}")
    try:
        x = float(v.strip()) if isinstance(v, str) else float(v)
    except (ValueError, OverflowError):
        raise ArgError(f"{key} 应该是数字，收到 {v!r}") from None
    if not math.isfinite(x):
        raise ArgError(f"{key} 必须是有限的数字，收到 {v!r}")
    return x


def _number(args: dict, key: str, lo: float, hi: float, hint: str = "") -> float:
    """取一个必填数值参数。类型不对、NaN/无穷、超出范围都报错，不夹到边界再执行：
    “前进 9999 厘米”被悄悄改成 300 厘米，车就做了用户没说过的事。"""
    if args.get(key) is None:
        raise ArgError(f"缺少参数 {key}")
    x = _to_float(key, args[key])
    if not lo <= x <= hi:
        raise ArgError(f"{key}={x:g} 超出范围 {lo:g}..{hi:g}" + (f"，{hint}" if hint else ""))
    return x


def _integer(args: dict, key: str, lo: int, hi: int, hint: str = "") -> int:
    return round(_number(args, key, lo, hi, hint))


def _bounded(args: dict, key: str, lo: int, hi: int) -> int:
    """不决定车走多远的参数（速度档、扫描角度）：超出范围取最近的边界，NaN 和错误类型照样报错。"""
    if args.get(key) is None:
        raise ArgError(f"缺少参数 {key}")
    return round(min(hi, max(lo, _to_float(key, args[key]))))


def _speed(args: dict, default: int) -> int:
    """速度档可省略（用默认值），超出 20..100 取最近的边界：只影响快慢，不改变动作本身。"""
    return default if args.get("speed") is None else _bounded(args, "speed", MIN_SPEED, MAX_SPEED)


@dataclass
class ToolResult:
    text: str                                    # 给模型的 JSON 字符串
    images: list[Image] = field(default_factory=list)


@dataclass
class ToolEvent:
    name: str
    args: dict
    result: dict


@dataclass
class Toolbox:
    motion: Motion
    on_event: Callable[[ToolEvent], None] | None = None
    camera: Camera | None = None
    skills: list[Skill] = field(default_factory=list)   # 建图导航、视觉跟随等组合能力，见 skills.py
    calls: int = 0
    motion_s: float = 0.0
    events: list[ToolEvent] = field(default_factory=list)

    @property
    def specs(self) -> list[dict]:
        info = self.motion.info
        return build_specs(info, self.camera is not None) + [s for sk in self.skills for s in sk.specs(info)]

    def new_turn(self) -> None:
        self.motion.abort.clear()
        self.calls = 0
        self.motion_s = 0.0
        self.events = []

    def call(self, name: str, args: dict[str, Any] | None) -> ToolResult:
        """执行一个工具。出错也返回 JSON（ok=false），不抛异常。"""
        images: list[Image] = []
        if args is None:
            args = {}
        if not isinstance(args, dict):
            result: dict = {"ok": False, "error": "参数错误：参数必须是 JSON 对象"}
            args = {"_raw": repr(args)[:200]}
        else:
            args = dict(args)
            try:
                result = self._dispatch(name, args, images)
            except Unsupported as e:
                result = {"ok": False, "error": f"这辆车不支持：{e}"}
            except CarError as e:
                result = {"ok": False, "error": str(e)}
            except (TypeError, ValueError, KeyError) as e:
                result = {"ok": False, "error": f"参数错误：{e}"}
            except Exception as e:  # 工具里的意外错误不能打断对话：记日志、停车，再告诉模型
                log.exception("工具 %s 执行出错", name)
                self._safe_stop()
                result = {"ok": False, "error": f"内部错误，已停车（{type(e).__name__}）"}
        event = ToolEvent(name, args, result)
        self.events.append(event)
        if self.on_event:
            self.on_event(event)
        return ToolResult(json.dumps(result, ensure_ascii=False), images)

    def _safe_stop(self) -> None:
        try:
            self.motion.car.stop()
        except Exception:  # 已经在处理别的错误，停车失败只记日志
            log.exception("停车失败")

    def _budget(self, seconds: float) -> str | None:
        if self.motion_s + seconds > MAX_MOTION_S_PER_TURN:
            return f"本轮累计行驶时间将超过 {MAX_MOTION_S_PER_TURN:.0f} 秒上限，请先向用户确认"
        self.motion_s += seconds
        return None

    def _dispatch(self, name: str, args: dict, images: list[Image]) -> dict:
        self.calls += 1
        m = self.motion
        if self.calls > MAX_TOOL_CALLS_PER_TURN:
            m.car.stop()
            return {"ok": False,
                    "error": f"本轮工具调用超过 {MAX_TOOL_CALLS_PER_TURN} 次，已停车。请向用户汇报并等待新指令。"}
        if m.abort.is_set() and name in MOTION_TOOLS:
            return {"ok": False,
                    "error": "用户已手动停车，本轮剩余动作全部取消。不要再调用移动工具，简短告诉用户已停下。"}

        if name == "move":
            dist = _number(args, "distance_cm", -MAX_MOVE_CM, MAX_MOVE_CM, "更远请拆成几段，或先问用户")
            speed = _speed(args, m.calib.speed)
            if err := self._budget(m.estimate_s("move", dist, speed)):
                return {"ok": False, "error": err}
            return {**m.move(dist, speed).to_dict(), "requested_cm": dist}
        if name == "turn":
            deg = _number(args, "degrees", -MAX_TURN_DEG, MAX_TURN_DEG)
            speed = _speed(args, m.calib.speed)
            if err := self._budget(m.estimate_s("turn", deg, speed)):
                return {"ok": False, "error": err}
            return {**m.turn(deg, speed).to_dict(), "requested_deg": deg}
        if name == "go_to":
            x = _number(args, "x", -MAX_GOTO_CM * 10, MAX_GOTO_CM * 10)
            y = _number(args, "y", -MAX_GOTO_CM * 10, MAX_GOTO_CM * 10)
            speed = _speed(args, m.calib.speed)
            pose = m.pose()
            px, py, _ = pose["xyh"]
            dist = ((x - px) ** 2 + (y - py) ** 2) ** 0.5
            if dist > MAX_GOTO_CM:
                return {"ok": False,
                        "error": f"目标距当前位置 {dist:.0f}cm，超过单次 {MAX_GOTO_CM}cm 上限，请拆成几段或先问用户"}
            if err := self._budget(m.estimate_s("move", dist, speed) + m.estimate_s("turn", 180, speed)):
                return {"ok": False, "error": err}
            out = m.go_to(x, y, speed).to_dict()
            out["pose"] = self._pose_dict()
            return out
        if name == "drive":
            x = _integer(args, "x", -100, 100)
            y = _integer(args, "y", -100, 100)
            speed = _speed(args, m.calib.speed)
            ms = _integer(args, "duration_ms", MIN_DRIVE_MS, MAX_DRIVE_MS, "更久请分几次调用")
            if err := self._budget(ms / 1000):
                return {"ok": False, "error": err}
            return m.run(x, y, speed, ms).to_dict()
        if name == "follow_line":
            secs = _number(args, "seconds", 1, MAX_LINE_S)
            if err := self._budget(secs):
                return {"ok": False, "error": err}
            return m.follow_line(secs, _speed(args, 40)).to_dict()
        if name == "scan":
            lim = m.info.limit("servo_max_deg")
            start = _bounded(args, "from_deg", -lim, lim)
            end = _bounded(args, "to_deg", -lim, lim)
            step = _bounded({"step_deg": abs(_to_float("step_deg", args.get("step_deg")))}, "step_deg", 5, 90)
            return m.scan(start, end, step).to_dict()
        if name == "stop":
            return {"ok": True, "car": m.car.stop().to_dict()}
        if name == "get_status":
            return {"ok": True, "car": m.car.status().to_dict()}
        if name == "get_pose":
            return {"ok": True, **self._pose_dict()}
        if name == "reset_pose":
            m.reset_pose()
            return {"ok": True, **self._pose_dict()}
        if name == "wait":
            secs = _number(args, "seconds", 0, MAX_WAIT_S)
            if not m.wait(secs):
                return {"ok": False, "result": "aborted", "detail": "等待被手动停车打断"}
            return {"ok": True, "waited_s": secs}
        if name == "look":
            if self.camera is None:
                raise Unsupported("没有接摄像头")
            images.append(self.camera.capture())
            return {"ok": True, "note": "照片已附上"}
        for sk in self.skills:
            if sk.handles(name):
                return sk.call(self, name, args, images)
        return {"ok": False, "error": f"没有这个工具：{name}"}

    def _pose_dict(self) -> dict:
        p = self.motion.pose()
        x, y, h = p["xyh"]
        out = {"x_cm": round(x, 1), "y_cm": round(y, 1), "heading_deg": round(h, 1), "source": p["source"]}
        if not p["reliable"]:
            out["warning"] = "用过 drive 或循迹，推算位置已不可靠；需要时请用户把车放回起点后 reset_pose"
        return out
