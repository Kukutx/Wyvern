"""在基础工具（tools.py）之上的组合能力：建图导航、地点、视觉跟随。

每个 Skill 提供一组工具定义和执行函数，Toolbox 把它们和基础工具放在一起给模型；
参数校验、每轮次数和行驶时间上限、急停都与基础工具共用同一套规则。
"""

from __future__ import annotations

from typing import TYPE_CHECKING, Protocol

from . import validate as v
from .camera import Image
from .car import CarInfo, Unsupported
from .navigation import Navigator
from .vision import HUES, LABELS, Eye, approach, color_name

if TYPE_CHECKING:
    from .tools import Toolbox

MAX_NAV_CM = 500          # 与默认地图（10m × 10m，原点居中）一致
MIN_EXPLORE_S, MAX_EXPLORE_S = 10, 60
MIN_STOP_CM, MAX_STOP_CM = 15, 150


class Skill(Protocol):
    motion_tools: frozenset[str]

    def specs(self, info: CarInfo) -> list[dict]: ...

    def handles(self, name: str) -> bool: ...

    def call(self, box: Toolbox, name: str, args: dict, images: list[Image]) -> dict: ...


def _schema(props: dict) -> dict:
    return {"type": "object", "properties": props, "required": list(props), "additionalProperties": False}


def _speed_prop() -> dict:
    return {"type": "integer", "description": "速度档 20..100；不确定就用 60，精细动作用 30~40"}


def _aborted() -> dict:
    return {"ok": False,
            "error": "用户已手动停车，本轮剩余动作全部取消。不要再调用移动工具，简短告诉用户已停下。"}


class NavigationSkill:
    """地图、绕障导航、自动探索、记住地点。建图要有超声波；地点不需要。"""

    motion_tools = frozenset({"look_around", "navigate_to", "explore", "go_to_place"})
    MAP_TOOLS = frozenset({"look_around", "navigate_to", "explore", "get_map", "clear_map"})
    PLACE_TOOLS = frozenset({"remember_place", "go_to_place", "forget_place"})

    def __init__(self, nav: Navigator):
        self.nav = nav

    def handles(self, name: str) -> bool:
        return name in self.MAP_TOOLS or name in self.PLACE_TOOLS

    def specs(self, info: CarInfo) -> list[dict]:
        sonar = info.has("ultrasonic")
        how = "舵机扫 3 次、每次转 120°" if info.has("servo") else "每转 30° 读一次超声波"
        out: list[dict] = []
        if sonar:
            out += [
                {
                    "name": "look_around",
                    "description": f"原地转一圈，用超声波把四周记进地图（{how}，约 15 秒），"
                                   "同时和已有地图比对、校正车的朝向。到了新地方、要规划较远的路线前，"
                                   "或者转了很多圈之后调用。",
                    "parameters": _schema({"speed": _speed_prop()}),
                },
                {
                    "name": "navigate_to",
                    "description": (
                        "按地图规划路线、绕开已知障碍走到坐标 (x, y)，坐标系与 go_to 相同。每走一小段就重新感知、"
                        "重新规划，被挡住会换条路，比 go_to 稳。目标点贴着障碍时会停在旁边能站的地方。"
                        "result=unreachable 表示按目前的地图过不去，可以先 look_around 或 explore 再试。"),
                    "parameters": _schema({
                        "x": {"type": "number", "description": f"cm，-{MAX_NAV_CM} 到 {MAX_NAV_CM}"},
                        "y": {"type": "number", "description": f"cm，-{MAX_NAV_CM} 到 {MAX_NAV_CM}"},
                        "speed": _speed_prop(),
                    }),
                },
                {
                    "name": "explore",
                    "description": "自动探索建图：反复去还没探过的地方看一圈，直到附近没有未知区域或时间到。"
                                   "用户说“熟悉一下房间”“建个地图”时用。",
                    "parameters": _schema({
                        "seconds": {"type": "number",
                                    "description": f"最长探索时间，{MIN_EXPLORE_S} 到 {MAX_EXPLORE_S} 秒"},
                        "speed": _speed_prop(),
                    }),
                },
                {
                    "name": "get_map",
                    "description": "查看地图：俯视图（白=空地，黑=障碍，灰=没探过，红点=小车，绿点=记住的地点，"
                                   "上方是起点车头方向 +y）和文字摘要（已探面积、范围、地点、可以继续探索的方向）。",
                    "parameters": _schema({}),
                },
                {
                    "name": "clear_map",
                    "description": "清空地图上的障碍信息（家具挪过、车被搬到别的房间时用），记住的地点保留。",
                    "parameters": _schema({}),
                },
            ]
        out += [
            {
                "name": "remember_place",
                "description": "把小车现在的位置和朝向记成一个地点（如“厨房门口”“充电点”），"
                               "网关重启后还在。同名会覆盖。",
                "parameters": _schema({"name": {"type": "string", "description": "地点名字，最长 40 个字"}}),
            },
            {
                "name": "go_to_place",
                "description": "回到记住的地点并转回当时的朝向。“起点”“home”始终可用，指出发位置 (0, 0)。"
                               + ("会按地图绕开障碍。" if sonar else ""),
                "parameters": _schema({"name": {"type": "string", "description": "地点名字"},
                                       "speed": _speed_prop()}),
            },
            {
                "name": "forget_place",
                "description": "删掉一个记住的地点。",
                "parameters": _schema({"name": {"type": "string", "description": "地点名字"}}),
            },
        ]
        return out

    def call(self, box: Toolbox, name: str, args: dict, images: list[Image]) -> dict:
        nav, m = self.nav, box.motion
        if name in self.MAP_TOOLS and not nav.can_sense:
            raise Unsupported("没有超声波，不能建图")
        if name in self.motion_tools and m.abort.is_set():
            return _aborted()
        speed = v.speed(args, m.calib.speed)
        if name == "look_around":
            return {**nav.look_around(speed, box._budget).to_dict(), "map": nav.summary()}
        if name == "navigate_to":
            x = v.number(args, "x", -MAX_NAV_CM, MAX_NAV_CM)
            y = v.number(args, "y", -MAX_NAV_CM, MAX_NAV_CM)
            return nav.navigate_to(x, y, speed, box._budget).to_dict()
        if name == "explore":
            secs = v.number(args, "seconds", MIN_EXPLORE_S, MAX_EXPLORE_S)
            return {**nav.explore(secs, speed, box._budget).to_dict(), "map": nav.summary()}
        if name == "get_map":
            images.append(nav.image())
            return {"ok": True, "note": "地图俯视图已附上", **nav.summary()}
        if name == "clear_map":
            nav.clear()
            return {"ok": True, "note": "地图已清空，地点保留"}
        if name == "remember_place":
            return {"ok": True, **nav.remember(v.text(args, "name"))}
        if name == "go_to_place":
            return nav.go_to_place(v.text(args, "name"), speed, box._budget).to_dict()
        if name == "forget_place":
            label = v.text(args, "name")
            if not nav.forget(label):
                return {"ok": False, "error": f"没有叫 {label!r} 的地点", "places": list(nav.places)}
            return {"ok": True, "places": list(nav.places)}
        return {"ok": False, "error": f"没有这个工具：{name}"}


class VisionSkill:
    """按颜色找东西、靠近它。识别在网关本地做，不用每一步都把图片交给模型。"""

    motion_tools = frozenset({"approach_object"})

    def __init__(self, eye: Eye):
        self.eye = eye

    def handles(self, name: str) -> bool:
        return name in ("find_object", "approach_object")

    def specs(self, info: CarInfo) -> list[dict]:
        colors = {"type": "string", "enum": list(HUES),
                  "description": "颜色：" + "，".join(f"{k}={LABELS[k]}" for k in HUES)}
        obstacle = info.limit("obstacle_cm")
        return [
            {
                "name": "find_object",
                "description": "拍一张照片，在网关本地按颜色找最大的一块（不用看图，很快）。返回 found、"
                               "bearing_deg（方位，右为正，可以直接拿去 turn）、distance_cm（按地面估算的大致距离）。"
                               "只认颜色，不认物体种类；要分辨是什么东西用 look。",
                "parameters": _schema({"color": colors}),
            },
            {
                "name": "approach_object",
                "description": (
                    "找到某种颜色的东西并开到它跟前：看不到就原地每次转 45° 找一圈，看到后对准、分段靠近，"
                    "全程本地识别。停在离它 stop_cm 左右。用户说“去红色杯子那儿”时用；"
                    f"stop_cm 小于 {obstacle} 时会被小车自己的避障拦下，也算到了。"
                    "result=not_found 表示附近一圈都没看到（可能被挡住），可以换个位置再试。"),
                "parameters": _schema({
                    "color": colors,
                    "stop_cm": {"type": "number",
                                "description": f"停在离目标多远，{MIN_STOP_CM} 到 {MAX_STOP_CM} cm，一般 25"},
                    "speed": _speed_prop(),
                }),
            },
        ]

    def call(self, box: Toolbox, name: str, args: dict, images: list[Image]) -> dict:
        m = box.motion
        try:
            color = color_name(str(args.get("color", "")))
        except ValueError as e:
            raise v.ArgError(str(e)) from None
        if name == "find_object":
            det = self.eye.find(color)
            return {"ok": True, "found": False, "color": color} if det is None else \
                {"ok": True, "found": True, **det.to_dict()}
        if name == "approach_object":
            if m.abort.is_set():
                return _aborted()
            stop = v.number(args, "stop_cm", MIN_STOP_CM, MAX_STOP_CM)
            return approach(m, self.eye, color, stop, v.speed(args, m.calib.speed), box._budget)
        return {"ok": False, "error": f"没有这个工具：{name}"}
