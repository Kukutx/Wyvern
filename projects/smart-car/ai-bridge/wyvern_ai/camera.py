"""摄像头：真车用 ESP32-CAM（projects/smart-car/camera/ 固件的 /capture），模拟器用内置的简易渲染。

拍到的图片交给多模态模型（look 工具），让 AI 能“看见”前方。
"""

from __future__ import annotations

import math
import struct
import urllib.error
import zlib
from dataclasses import dataclass
from typing import Protocol

from .car import NETWORK_ERRORS, CarError, check_base_url, error_detail, http_get
from .guard import redact

MAX_IMAGE_BYTES = 2 * 1024 * 1024   # ESP32-CAM 最大分辨率 UXGA 的 JPEG 也不到 500KB


@dataclass
class Image:
    media_type: str     # image/jpeg 或 image/png
    data: bytes


class Camera(Protocol):
    def capture(self) -> Image: ...


class HttpCamera:
    """ESP32-CAM（projects/smart-car/camera）：GET {url}/capture 返回一张 JPEG。口令只放在 X-Token 头里。"""

    def __init__(self, base_url: str, token: str = "", timeout: float = 5.0):
        self.base_url = check_base_url(base_url, "摄像头")
        self.token = token
        self.timeout = timeout

    def capture(self) -> Image:
        headers = {"X-Token": self.token} if self.token else {}
        try:
            data, media = http_get(f"{self.base_url}/capture", headers, self.timeout, MAX_IMAGE_BYTES)
        except urllib.error.HTTPError as e:
            hint = "，口令不对？" if e.code == 401 else ""
            raise CarError(f"摄像头返回 HTTP {e.code}{error_detail(e, (self.token,))}{hint}") from e
        except NETWORK_ERRORS as e:
            raise CarError(f"连不上摄像头 {self.base_url}：{redact(str(e), (self.token,))}") from e
        if media not in ("image/jpeg", "image/png") or not data:
            raise CarError(f"摄像头返回的不是图片（{media}）")
        return Image(media, data)


# ---------------------------------------------------------------------------
# 模拟器摄像头：从车头视角做简单光线投射，画出墙（每面墙一种颜色）和地上的黑线
# ---------------------------------------------------------------------------

WALL_COLORS = [(200, 70, 60), (70, 160, 90), (70, 110, 200), (220, 190, 70)]   # 红、绿、蓝、黄
SKY = (225, 230, 236)
FLOOR = (190, 170, 140)
LINE = (25, 25, 25)


def encode_png(width: int, height: int, rows: list[bytes]) -> bytes:
    """最小 PNG 编码（RGB，8 位），不依赖第三方库。"""

    def chunk(tag: bytes, body: bytes) -> bytes:
        return struct.pack(">I", len(body)) + tag + body + struct.pack(">I", zlib.crc32(tag + body) & 0xFFFFFFFF)

    raw = b"".join(b"\x00" + r for r in rows)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))


class SimCamera:
    """给 SimCar 配的摄像头：视场角 60°，镜头离地 8cm。

    场景（world.py）里每个面有自己的颜色和高度：矮的物体（杯子、球）挡不住后面的墙。
    没有场景时按旧规则画：四面墙各一种颜色，墙高 30cm。
    """

    WALL_H = 30.0

    def __init__(self, sim, width: int = 192, height: int = 128, fov_deg: float = 60.0, cam_h: float = 8.0):
        self.sim = sim
        self.w, self.h = width, height
        self.fov = math.radians(fov_deg)
        self.fov_deg = fov_deg
        self.cam_h = cam_h

    def _surfaces(self) -> list[tuple[tuple[float, float, float, float], tuple[int, int, int], float]]:
        world = getattr(self.sim, "world", None)
        if world is not None:
            return [(s.seg, s.color, s.height) for s in world.surfaces()]
        return [(seg, WALL_COLORS[i % len(WALL_COLORS)], self.WALL_H) for i, seg in enumerate(self.sim.walls)]

    def capture(self) -> Image:
        from .sim import _dist_to_segment, _ray_hit

        sim = self.sim
        pose = sim.pose()
        px, py, heading = pose["x"], pose["y"], math.radians(pose["heading"])
        w, h = self.w, self.h
        focal = (w / 2) / math.tan(self.fov / 2)
        segs = list(zip(sim.line_path, sim.line_path[1:], strict=False))
        surfaces = self._surfaces()
        cols = []
        for c in range(w):
            ang = math.atan2(c - w / 2 + 0.5, focal)
            hx, hy = math.sin(heading + ang), math.cos(heading + ang)
            cos_a = math.cos(ang)
            hits = sorted((t, color, height) for seg, color, height in surfaces
                          if (t := _ray_hit(px, py, hx, hy, seg)) is not None)
            spans = []          # 由近到远，只留下还能露出来的面：更远的面只要顶不比已有的高就完全被挡住
            min_top = math.inf
            for t, color, height in hits:
                perp = max(t * cos_a, 1e-3)
                top = -(height - self.cam_h) * focal / perp      # 面的顶、底在屏幕上相对地平线的行偏移
                if top >= min_top:
                    continue
                min_top = top
                shade = max(0.4, min(1.0, 120.0 / perp))
                spans.append((top, self.cam_h * focal / perp, bytes(int(v * shade) for v in color)))
            cols.append((hx, hy, cos_a, spans))
        sky, floor, line = bytes(SKY), bytes(FLOOR), bytes(LINE)
        rows = []
        for r in range(h):
            row = bytearray()
            dy = r - h / 2 + 0.5
            for hx, hy, cos_a, spans in cols:
                for top, bottom, shaded in spans:
                    if top <= dy < bottom:
                        row += shaded
                        break
                else:
                    if dy < 0:
                        row += sky
                    else:
                        dist = self.cam_h * focal / dy / cos_a     # 这一行像素对应的地面点到镜头的距离
                        fx, fy = px + hx * dist, py + hy * dist
                        on_line = any(_dist_to_segment(fx, fy, a, b) <= sim.LINE_HALF_WIDTH * 1.5 for a, b in segs)
                        row += line if on_line else floor
            rows.append(bytes(row))
        return Image("image/png", encode_png(w, h, rows))
