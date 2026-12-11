"""网关本地的轻量视觉：按颜色找目标，算出方位角和大致距离。

“找到红色的杯子并靠近”要拍很多次照：每次都交给大模型看图又慢又贵。这里用颜色阈值 + 连通域
在本地几十毫秒找出目标，大模型只需要调用一次 approach_object。看不清、要理解场景时再用 look。

解码：模拟器出 PNG，用内置解码器；ESP32-CAM 出 JPEG，需要 Pillow（pip install 'wyvern-ai[vision]'）。

方位角：正数在右边，与 turn 的方向一致。距离按“镜头水平、物体立在地上”估算，
只用目标最下沿所在的行，误差随距离变大，作为参考，近处以超声波为准。
"""

from __future__ import annotations

import colorsys
import math
import struct
import zlib
from collections.abc import Callable
from dataclasses import dataclass

from .camera import Camera, Image
from .car import Unsupported
from .motion import Motion

# 颜色名 → 色相范围（度，可跨 0°）。饱和度、亮度下限统一，地板、墙、阴影这类灰暗颜色不会被当成目标。
HUES: dict[str, tuple[float, float]] = {
    "red": (340.0, 15.0),
    "orange": (15.0, 40.0),
    "yellow": (40.0, 70.0),
    "green": (75.0, 165.0),
    "cyan": (165.0, 195.0),
    "blue": (195.0, 260.0),
    "purple": (260.0, 340.0),
}
ALIASES = {
    "红": "red", "红色": "red", "rosso": "red",
    "橙": "orange", "橙色": "orange", "arancione": "orange",
    "黄": "yellow", "黄色": "yellow", "giallo": "yellow",
    "绿": "green", "绿色": "green", "verde": "green",
    "青": "cyan", "青色": "cyan", "ciano": "cyan",
    "蓝": "blue", "蓝色": "blue", "blu": "blue",
    "紫": "purple", "紫色": "purple", "viola": "purple",
}
LABELS = {"red": "红色", "orange": "橙色", "yellow": "黄色", "green": "绿色", "cyan": "青色", "blue": "蓝色",
          "purple": "紫色"}
MIN_SAT = 0.45
MIN_VAL = 0.18
MIN_BLOB_PX = 6
MAX_SIDE = 240          # 大图先隔点取样到这个宽度以内，QVGA 也只要几十毫秒


def color_name(name: str) -> str:
    key = name.strip().lower()
    key = ALIASES.get(key, key)
    if key not in HUES:
        raise ValueError(f"不认识的颜色 {name!r}，可选：{', '.join(HUES)}")
    return key


@dataclass
class Frame:
    """解码后的 RGB 图像，pixels 按行排列，每像素 3 字节。"""

    width: int
    height: int
    pixels: bytes

    def rgb(self, x: int, y: int) -> tuple[int, int, int]:
        i = (y * self.width + x) * 3
        p = self.pixels
        return p[i], p[i + 1], p[i + 2]


# ---------------------------------------------------------------------------
# 解码
# ---------------------------------------------------------------------------

def _paeth(a: int, b: int, c: int) -> int:
    p = a + b - c
    pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
    if pa <= pb and pa <= pc:
        return a
    return b if pb <= pc else c


def decode_png(data: bytes) -> Frame:
    """8 位、非隔行的灰度 / RGB / RGBA PNG。"""
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError("不是 PNG")
    pos, idat = 8, bytearray()
    width = height = depth = ctype = interlace = -1
    while pos + 8 <= len(data):
        (length,) = struct.unpack(">I", data[pos:pos + 4])
        tag = data[pos + 4:pos + 8]
        body = data[pos + 8:pos + 8 + length]
        pos += 12 + length
        if tag == b"IHDR":
            width, height, depth, ctype, _, _, interlace = struct.unpack(">IIBBBBB", body)
        elif tag == b"IDAT":
            idat += body
        elif tag == b"IEND":
            break
    channels = {0: 1, 2: 3, 6: 4}.get(ctype)
    if depth != 8 or channels is None or interlace != 0 or width <= 0 or height <= 0:
        raise ValueError(f"不支持的 PNG 格式（位深 {depth}，颜色类型 {ctype}，隔行 {interlace}）")
    raw = zlib.decompress(bytes(idat))
    stride = width * channels
    if len(raw) < height * (stride + 1):
        raise ValueError("PNG 数据不完整")
    out = bytearray(width * height * 3)
    prev = bytearray(stride)
    for y in range(height):
        f = raw[y * (stride + 1)]
        line = bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for i in range(stride):
            a = line[i - channels] if i >= channels else 0
            b = prev[i]
            c = prev[i - channels] if i >= channels else 0
            if f == 1:
                line[i] = (line[i] + a) & 0xFF
            elif f == 2:
                line[i] = (line[i] + b) & 0xFF
            elif f == 3:
                line[i] = (line[i] + ((a + b) >> 1)) & 0xFF
            elif f == 4:
                line[i] = (line[i] + _paeth(a, b, c)) & 0xFF
            elif f != 0:
                raise ValueError(f"PNG 过滤类型 {f} 无效")
        o = y * width * 3
        if channels == 3:
            out[o:o + width * 3] = line
        else:
            for x in range(width):
                if channels == 1:
                    out[o + x * 3:o + x * 3 + 3] = bytes((line[x],) * 3)
                else:
                    out[o + x * 3:o + x * 3 + 3] = line[x * 4:x * 4 + 3]
        prev = line
    return Frame(width, height, bytes(out))


def decode(img: Image) -> Frame:
    if img.media_type == "image/png":
        return decode_png(img.data)
    try:
        import io

        from PIL import Image as PILImage  # type: ignore[import-not-found, unused-ignore]  # 可选依赖 .[vision]
    except ImportError:
        raise Unsupported("识别摄像头的 JPEG 需要 Pillow：pip install 'wyvern-ai[vision]'") from None
    with PILImage.open(io.BytesIO(img.data)) as im:
        rgb = im.convert("RGB")
        if rgb.width > MAX_SIDE * 2:
            rgb = rgb.resize((MAX_SIDE * 2, round(rgb.height * MAX_SIDE * 2 / rgb.width)))
        return Frame(rgb.width, rgb.height, rgb.tobytes())


# ---------------------------------------------------------------------------
# 找颜色
# ---------------------------------------------------------------------------

@dataclass
class Detection:
    color: str
    bearing_deg: float          # 目标中心相对车头的方位，右为正
    area_pct: float             # 占画面面积的百分比
    bbox: tuple[float, float, float, float]   # x0, y0, x1, y1，按画面宽高归一化到 0..1
    distance_cm: float | None   # 按地面几何估算；目标底边贴着画面下沿时只是上限，见 cut_off
    cut_off: bool               # 目标被画面边缘截断（太近或只露出一部分）

    def to_dict(self) -> dict:
        return {
            "color": self.color,
            "bearing_deg": round(self.bearing_deg, 1),
            "area_pct": round(self.area_pct, 2),
            "bbox": [round(v, 3) for v in self.bbox],
            "distance_cm": None if self.distance_cm is None else round(self.distance_cm),
            "cut_off": self.cut_off,
        }


def _hue_ok(h: float, lo: float, hi: float) -> bool:
    return lo <= h < hi if lo < hi else (h >= lo or h < hi)


def find_color(frame: Frame, color: str, fov_deg: float = 60.0, cam_h_cm: float = 8.0) -> Detection | None:
    """返回画面里该颜色最大的一块；没有返回 None。"""
    color = color_name(color)
    lo, hi = HUES[color]
    step = max(1, math.ceil(frame.width / MAX_SIDE))
    gw, gh = frame.width // step, frame.height // step
    mask = bytearray(gw * gh)
    for gy in range(gh):
        for gx in range(gw):
            r, g, b = frame.rgb(gx * step, gy * step)
            h, s, v = colorsys.rgb_to_hsv(r / 255, g / 255, b / 255)
            if s >= MIN_SAT and v >= MIN_VAL and _hue_ok(h * 360, lo, hi):
                mask[gy * gw + gx] = 1
    best: list[int] = []
    seen = bytearray(gw * gh)
    for start in range(gw * gh):
        if not mask[start] or seen[start]:
            continue
        seen[start] = 1
        stack, blob = [start], []
        while stack:
            i = stack.pop()
            blob.append(i)
            x, y = i % gw, i // gw
            for j in ((i - 1) if x > 0 else -1, (i + 1) if x < gw - 1 else -1,
                      (i - gw) if y > 0 else -1, (i + gw) if y < gh - 1 else -1):
                if j >= 0 and mask[j] and not seen[j]:
                    seen[j] = 1
                    stack.append(j)
        if len(blob) > len(best):
            best = blob
    if len(best) < MIN_BLOB_PX:
        return None
    xs = [i % gw for i in best]
    ys = [i // gw for i in best]
    x0, x1, y0, y1 = min(xs), max(xs) + 1, min(ys), max(ys) + 1
    focal = (gw / 2) / math.tan(math.radians(fov_deg) / 2)
    cx = sum(xs) / len(xs) + 0.5
    bearing = math.degrees(math.atan2(cx - gw / 2, focal))
    below = y1 - gh / 2          # 目标底边在地平线以下多少行
    dist = cam_h_cm * focal / below / math.cos(math.radians(bearing)) if below > 0.5 else None
    return Detection(
        color=color,
        bearing_deg=bearing,
        area_pct=100.0 * len(best) / (gw * gh),
        bbox=(x0 / gw, y0 / gh, x1 / gw, y1 / gh),
        distance_cm=dist,
        cut_off=x0 == 0 or x1 == gw or y1 == gh,
    )


# ---------------------------------------------------------------------------
# 找到并靠近
# ---------------------------------------------------------------------------

SEARCH_STEP_DEG = 45.0
ALIGN_DEG = 5.0
MAX_STEP_CM = 60.0
MAX_ROUNDS = 24


@dataclass
class Eye:
    """摄像头 + 它的几何参数。模拟器摄像头自己知道视场角和高度；真摄像头按配置。"""

    camera: Camera
    fov_deg: float = 60.0
    height_cm: float = 8.0

    def find(self, color: str) -> Detection | None:
        return find_color(decode(self.camera.capture()), color, self.fov_deg, self.height_cm)


def approach(motion: Motion, eye: Eye, color: str, stop_cm: float, speed: int | None = None,
             budget: Callable[[float], str | None] = lambda _: None) -> dict:
    """转向目标、走一段、再拍一张，直到离目标 stop_cm 左右。看不到就原地每次转 45° 找一圈。

    距离取视觉估算和超声波里较小的一个（超声波只在已经对准时才用）；被固件的避障拦下且目标就在正前方，
    也算到了。返回给模型的 dict，ok=false 时 result 说明原因。
    """
    color = color_name(color)
    searched = 0.0
    rounds = 0
    last: Detection | None = None
    sonar = motion.info.has("ultrasonic")

    def out(ok: bool, result: str, detail: str = "", **extra: object) -> dict:
        d: dict = {"ok": ok, "result": result, "color": color, "rounds": rounds}
        if detail:
            d["detail"] = detail
        if last is not None:
            d["last_seen"] = last.to_dict()
        d.update(extra)
        return d

    while rounds < MAX_ROUNDS:
        rounds += 1
        if motion.abort.is_set():
            return out(False, "aborted", "已被手动停车")
        det = eye.find(color)
        if det is None:
            if searched >= 360:
                return out(False, "not_found", f"原地转了一圈没看到{LABELS[color]}的东西，可能被挡住了，换个位置再找")
            if err := budget(motion.estimate_s("turn", SEARCH_STEP_DEG, speed)):
                return out(False, "budget", err)
            r = motion.turn(SEARCH_STEP_DEG, speed)
            searched += SEARCH_STEP_DEG
            if not r.ok:
                return out(False, r.reason, r.detail)
            continue
        searched = 0.0
        last = det
        if abs(det.bearing_deg) > ALIGN_DEG:
            if err := budget(motion.estimate_s("turn", det.bearing_deg, speed)):
                return out(False, "budget", err)
            r = motion.turn(det.bearing_deg, speed)
            if not r.ok:
                return out(False, r.reason, r.detail)
            continue
        dists = [det.distance_cm] if det.distance_cm is not None and not det.cut_off else []
        front = motion.car.status().distance_cm if sonar else None
        if front is not None:
            dists.append(front)
        if det.cut_off and det.bbox[3] >= 0.99:
            dists.append(stop_cm)          # 底边已经出了画面：非常近
        dist = min(dists) if dists else None
        if dist is not None and dist <= stop_cm + 3:
            return out(True, "done", distance_cm=round(dist))
        step = MAX_STEP_CM if dist is None else max(5.0, min(MAX_STEP_CM, dist - stop_cm))
        if err := budget(motion.estimate_s("move", step, speed)):
            return out(False, "budget", err)
        r = motion.move(step, speed)
        if r.reason == "blocked":
            d = r.status.distance_cm if r.status is not None else None
            return out(True, "done", "被正前方的东西挡住停下（多半就是目标）",
                       distance_cm=None if d is None else round(d))
        if not r.ok:
            return out(False, r.reason, r.detail)
    return out(False, "timeout", f"试了 {MAX_ROUNDS} 轮还没靠近，先停下")
