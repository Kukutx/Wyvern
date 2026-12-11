"""仿真场景：房间、家具、彩色物体和地上的黑线。

模拟器的超声波、摄像头和网页都从同一个 World 取几何数据：
  - 超声波和摄像头沿射线找最近的面（墙、家具的边、物体的外轮廓）
  - 摄像头按每个面的颜色和高度画图，视觉工具据此找颜色目标
  - 循迹传感器读 line（闭合或不闭合的折线）

内置场景见 BUILTIN；也可以用 JSON 文件自定义（格式与 World.to_dict() 相同），
`wyvern-ai worlds --export living-room > my-room.json` 导出一份改着用。

坐标与模拟器一致：小车起点 (0, 0)，车头朝 +y，右手边 +x，单位 cm。
"""

from __future__ import annotations

import json
import math
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

Color = tuple[int, int, int]
Segment = tuple[float, float, float, float]
Point = tuple[float, float]

WALL_HEIGHT = 40.0
CYLINDER_SIDES = 16     # 圆柱按正多边形处理，16 边时半径误差 < 2%


@dataclass(frozen=True)
class Surface:
    """一段竖直的面：俯视是一条线段。"""

    seg: Segment
    color: Color
    height: float
    name: str


@dataclass
class Box:
    """长方体（家具、纸箱、内墙）。x, y 是中心，w 沿 x、d 沿 y。"""

    x: float
    y: float
    w: float
    d: float
    color: Color
    name: str = ""
    height: float = WALL_HEIGHT

    def corners(self) -> list[Point]:
        x0, x1 = self.x - self.w / 2, self.x + self.w / 2
        y0, y1 = self.y - self.d / 2, self.y + self.d / 2
        return [(x0, y0), (x1, y0), (x1, y1), (x0, y1)]


@dataclass
class Cylinder:
    """圆柱（杯子、球、花盆）。"""

    x: float
    y: float
    r: float
    color: Color
    name: str = ""
    height: float = 12.0

    def corners(self) -> list[Point]:
        return [(self.x + self.r * math.cos(2 * math.pi * i / CYLINDER_SIDES),
                 self.y + self.r * math.sin(2 * math.pi * i / CYLINDER_SIDES)) for i in range(CYLINDER_SIDES)]


def _ring(points: list[Point]) -> list[Segment]:
    return [(a[0], a[1], b[0], b[1]) for a, b in zip(points, points[1:] + points[:1], strict=True)]


def _color(v: Any) -> Color:
    if not (isinstance(v, list | tuple) and len(v) == 3 and all(isinstance(c, int) and 0 <= c <= 255 for c in v)):
        raise ValueError(f"颜色应为 [r, g, b]（0..255 的整数），收到 {v!r}")
    return (v[0], v[1], v[2])


def _num(d: dict, key: str, default: float | None = None) -> float:
    v = d.get(key, default)
    if isinstance(v, bool) or not isinstance(v, int | float) or not math.isfinite(v):
        raise ValueError(f"{key} 应为数字，收到 {v!r}")
    return float(v)


@dataclass
class World:
    name: str = "room"
    description: str = ""
    # 房间外墙：x0, y0, x1, y1（cm），小车起点必须在里面
    room: tuple[float, float, float, float] = (-150.0, -150.0, 150.0, 150.0)
    # 四面墙的颜色，顺序为 南（y0）、东（x1）、北（y1）、西（x0）
    wall_colors: tuple[Color, Color, Color, Color] = (
        (200, 70, 60), (70, 160, 90), (70, 110, 200), (220, 190, 70))
    boxes: list[Box] = field(default_factory=list)
    cylinders: list[Cylinder] = field(default_factory=list)
    line: list[Point] = field(default_factory=list)

    def surfaces(self) -> list[Surface]:
        x0, y0, x1, y1 = self.room
        out = [Surface(seg, color, WALL_HEIGHT, "墙")
               for seg, color in zip(_ring([(x0, y0), (x1, y0), (x1, y1), (x0, y1)]), self.wall_colors, strict=True)]
        for b in self.boxes:
            out += [Surface(seg, b.color, b.height, b.name) for seg in _ring(b.corners())]
        for c in self.cylinders:
            out += [Surface(seg, c.color, c.height, c.name) for seg in _ring(c.corners())]
        return out

    def segments(self) -> list[Segment]:
        return [s.seg for s in self.surfaces()]

    def objects(self) -> list[dict]:
        """场景里有名字的东西（测试和网页用；真车没有这份清单）。"""
        out = [{"name": b.name, "kind": "box", "x": b.x, "y": b.y, "color": list(b.color)} for b in self.boxes]
        out += [{"name": c.name, "kind": "cylinder", "x": c.x, "y": c.y, "r": c.r, "color": list(c.color)}
                for c in self.cylinders]
        return [o for o in out if o["name"]]

    def validate(self) -> World:
        x0, y0, x1, y1 = self.room
        if not (x0 < 0 < x1 and y0 < 0 < y1):
            raise ValueError(f"场景 {self.name}：起点 (0,0) 必须在房间 {self.room} 里面")
        for b in self.boxes:
            if b.w <= 0 or b.d <= 0 or b.height <= 0:
                raise ValueError(f"场景 {self.name}：{b.name or '长方体'} 的尺寸必须为正")
            if abs(b.x) < b.w / 2 + 12 and abs(b.y) < b.d / 2 + 12:
                raise ValueError(f"场景 {self.name}：{b.name or '长方体'} 压住了起点")
        for c in self.cylinders:
            if c.r <= 0 or c.height <= 0:
                raise ValueError(f"场景 {self.name}：{c.name or '圆柱'} 的尺寸必须为正")
            if math.hypot(c.x, c.y) < c.r + 12:
                raise ValueError(f"场景 {self.name}：{c.name or '圆柱'} 压住了起点")
        return self

    # ------------------------------------------------------------------ 序列化
    def to_dict(self) -> dict:
        return {
            "name": self.name,
            "description": self.description,
            "room": list(self.room),
            "wall_colors": [list(c) for c in self.wall_colors],
            "boxes": [{"x": b.x, "y": b.y, "w": b.w, "d": b.d, "color": list(b.color), "name": b.name,
                       "height": b.height} for b in self.boxes],
            "cylinders": [{"x": c.x, "y": c.y, "r": c.r, "color": list(c.color), "name": c.name,
                           "height": c.height} for c in self.cylinders],
            "line": [list(p) for p in self.line],
        }

    @classmethod
    def from_dict(cls, d: dict) -> World:
        if not isinstance(d, dict):
            raise ValueError("场景文件应为 JSON 对象")
        room = d.get("room", [-150, -150, 150, 150])
        if not (isinstance(room, list) and len(room) == 4):
            raise ValueError("room 应为 [x0, y0, x1, y1]")
        colors = d.get("wall_colors", [[225, 220, 210]] * 4)
        if not (isinstance(colors, list) and len(colors) == 4):
            raise ValueError("wall_colors 应为 4 个颜色")
        wc = tuple(_color(c) for c in colors)
        boxes = [Box(_num(b, "x"), _num(b, "y"), _num(b, "w"), _num(b, "d"), _color(b.get("color")),
                     str(b.get("name", "")), _num(b, "height", WALL_HEIGHT)) for b in d.get("boxes", [])]
        cyls = [Cylinder(_num(c, "x"), _num(c, "y"), _num(c, "r"), _color(c.get("color")),
                         str(c.get("name", "")), _num(c, "height", 12.0)) for c in d.get("cylinders", [])]
        line = [(float(p[0]), float(p[1])) for p in d.get("line", [])]
        return cls(
            name=str(d.get("name", "custom")),
            description=str(d.get("description", "")),
            room=(_num({"v": room[0]}, "v"), _num({"v": room[1]}, "v"),
                  _num({"v": room[2]}, "v"), _num({"v": room[3]}, "v")),
            wall_colors=(wc[0], wc[1], wc[2], wc[3]),
            boxes=boxes,
            cylinders=cyls,
            line=line,
        ).validate()


# ---------------------------------------------------------------------------
# 内置场景
# ---------------------------------------------------------------------------

NEUTRAL: Color = (226, 221, 210)
RED: Color = (205, 40, 40)
GREEN: Color = (45, 150, 60)
BLUE: Color = (40, 85, 205)
YELLOW: Color = (230, 195, 40)
WOOD: Color = (125, 88, 58)
FABRIC: Color = (92, 100, 118)


def default_line() -> list[Point]:
    """一圈矩形黑线，小车起步时正好压在线的右边上。"""
    return [(0, -40), (0, 60), (-80, 60), (-80, -40), (0, -40)]


def _room() -> World:
    return World(name="room", description="3m×3m 空房间，四面墙颜色不同，地上一圈黑线", line=default_line())


def _living_room() -> World:
    return World(
        name="living-room",
        description="5m×4m 客厅：沙发、茶几、书架，地上有红杯子、蓝球、绿植和黄色玩具箱，起点旁边一圈黑线",
        room=(-200.0, -100.0, 300.0, 300.0),
        wall_colors=(NEUTRAL, NEUTRAL, NEUTRAL, NEUTRAL),
        boxes=[
            Box(-115, 245, 150, 70, FABRIC, "沙发", 45),
            Box(110, 120, 80, 60, WOOD, "茶几", 45),
            Box(272, 160, 50, 130, WOOD, "书架", 80),
            Box(60, 255, 24, 24, YELLOW, "黄色玩具箱", 22),
        ],
        cylinders=[
            Cylinder(170, 225, 5, RED, "红杯子", 12),
            Cylinder(-80, 150, 8, BLUE, "蓝球", 16),
            Cylinder(255, -55, 16, GREEN, "绿植", 45),
        ],
        line=default_line(),
    )


def _maze() -> World:
    w = (150, 150, 150)
    return World(
        name="maze",
        description="3m×3m 迷宫：几道内墙，出口角落放着一个红杯子",
        room=(-50.0, -50.0, 250.0, 250.0),
        wall_colors=(NEUTRAL, NEUTRAL, NEUTRAL, NEUTRAL),
        boxes=[
            Box(50, 60, 200, 6, w, "内墙"),
            Box(150, 140, 200, 6, w, "内墙"),
            Box(50, 225, 6, 50, w, "内墙"),
        ],
        cylinders=[Cylinder(220, 220, 5, RED, "红杯子", 12)],
    )


BUILTIN = {"room": _room, "living-room": _living_room, "maze": _maze}


def load(name_or_path: str) -> World:
    """内置场景名，或 JSON 文件路径。"""
    if name_or_path in BUILTIN:
        return BUILTIN[name_or_path]().validate()
    path = Path(name_or_path)
    if not path.is_file():
        raise ValueError(f"没有这个场景：{name_or_path}（内置：{', '.join(BUILTIN)}，或给一个 JSON 文件路径）")
    try:
        return World.from_dict(json.loads(path.read_text(encoding="utf-8")))
    except (OSError, ValueError, TypeError, KeyError, IndexError) as e:
        raise ValueError(f"场景文件 {path} 无效：{e}") from e
