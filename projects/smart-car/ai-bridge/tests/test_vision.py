"""本地颜色识别与“找到并靠近”。"""

import builtins
import math
import struct
import zlib

import pytest

from wyvern_ai import vision, world
from wyvern_ai.camera import Image, SimCamera, encode_png
from wyvern_ai.car import Unsupported
from wyvern_ai.motion import Calibration, Motion
from wyvern_ai.sim import SimCar
from wyvern_ai.vision import Eye, Frame, approach, decode_png, find_color


def frame(w, h, fill=(190, 170, 140), boxes=()):
    px = bytearray(bytes(fill) * (w * h))
    for x0, y0, x1, y1, rgb in boxes:
        for y in range(y0, y1):
            for x in range(x0, x1):
                px[(y * w + x) * 3:(y * w + x) * 3 + 3] = bytes(rgb)
    return Frame(w, h, bytes(px))


def png_with_filters(w, h, rows, channels=3):
    """用 1~4 号过滤器各编码几行，检验解码器。"""
    def chunk(tag, body):
        return struct.pack(">I", len(body)) + tag + body + struct.pack(">I", zlib.crc32(tag + body) & 0xFFFFFFFF)

    raw = bytearray()
    prev = bytes(w * channels)
    for y, row in enumerate(rows):
        f = y % 5
        out = bytearray()
        for i, v in enumerate(row):
            a = row[i - channels] if i >= channels else 0
            b = prev[i]
            c = prev[i - channels] if i >= channels else 0
            pred = [0, a, b, (a + b) >> 1, vision._paeth(a, b, c)][f]
            out.append((v - pred) & 0xFF)
        raw += bytes([f]) + out
        prev = row
    ctype = {1: 0, 3: 2, 4: 6}[channels]
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, ctype, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(bytes(raw))) + chunk(b"IEND", b""))


def test_png_roundtrip():
    rows = [bytes((x * 7 + y * 13) % 256 for x in range(8 * 3)) for y in range(5)]
    fr = decode_png(encode_png(8, 5, rows))
    assert fr.pixels == b"".join(rows)


@pytest.mark.parametrize("channels", [1, 3, 4])
def test_png_filters_and_channels(channels):
    w, h = 7, 10
    rows = [bytes((x * 31 + y * 17) % 256 for x in range(w * channels)) for y in range(h)]
    fr = decode_png(png_with_filters(w, h, rows, channels))
    for y in range(h):
        for x in range(w):
            px = rows[y][x * channels:(x + 1) * channels]
            want = (px[0],) * 3 if channels == 1 else tuple(px[:3])
            assert fr.rgb(x, y) == want


def test_png_rejects_garbage():
    with pytest.raises(ValueError, match="PNG"):
        decode_png(b"not a png")


def test_find_color_bearing_and_size():
    fr = frame(200, 100, boxes=[(150, 40, 170, 70, (210, 30, 30))])
    d = find_color(fr, "red", fov_deg=60, cam_h_cm=8)
    assert d is not None and d.color == "red"
    focal = 100 / math.tan(math.radians(30))
    assert d.bearing_deg == pytest.approx(math.degrees(math.atan2(160 - 100, focal)), abs=0.5)
    assert d.bearing_deg > 0                               # 在右边
    assert d.area_pct == pytest.approx(100 * 20 * 30 / (200 * 100), rel=0.05)
    # 底边在地平线下 20 行；斜着看要除以方位角的余弦，得到沿视线的距离
    assert d.distance_cm == pytest.approx(8 * focal / 20 / math.cos(math.radians(d.bearing_deg)), rel=0.02)
    assert not d.cut_off


def test_find_color_ignores_dull_and_small():
    fr = frame(100, 60, boxes=[(10, 10, 30, 30, (120, 100, 95)), (60, 30, 62, 32, (0, 0, 255))])
    assert find_color(fr, "red") is None                   # 偏红但不饱和
    assert find_color(fr, "blue") is None                  # 只有 4 个像素


def test_find_color_picks_largest_and_cut_off():
    fr = frame(100, 60, boxes=[(0, 20, 30, 60, (30, 60, 220)), (70, 30, 75, 35, (30, 60, 220))])
    d = find_color(fr, "蓝色")
    assert d is not None and d.bearing_deg < 0 and d.cut_off


@pytest.mark.parametrize(("name", "key"), [("红", "red"), ("Rosso", "red"), (" GREEN ", "green"), ("viola", "purple")])
def test_color_aliases(name, key):
    assert vision.color_name(name) == key


def test_unknown_color():
    with pytest.raises(ValueError, match="可选"):
        vision.color_name("pink")


def test_jpeg_needs_pillow(monkeypatch):
    real_import = builtins.__import__

    def fake_import(name, *a, **k):
        if name == "PIL" or name.startswith("PIL."):
            raise ImportError
        return real_import(name, *a, **k)

    monkeypatch.setattr(builtins, "__import__", fake_import)
    with pytest.raises(Unsupported, match="Pillow"):
        vision.decode(Image("image/jpeg", b"\xff\xd8"))


def test_jpeg_with_pillow():
    pil = pytest.importorskip("PIL.Image")
    import io

    im = pil.new("RGB", (64, 48), (190, 170, 140))
    im.paste((40, 180, 60), (40, 10, 56, 30))
    buf = io.BytesIO()
    im.save(buf, "JPEG", quality=95)
    d = find_color(vision.decode(Image("image/jpeg", buf.getvalue())), "green")
    assert d is not None and d.bearing_deg > 0


def sim_motion(clock, name="living-room"):
    car = SimCar(clock=clock, world=world.load(name))
    return car, Motion(car, Calibration(speed=60, cm_per_s=30.0, deg_per_s=120.0), clock)


def test_approach_blue_ball(clock):
    car, m = sim_motion(clock)
    r = approach(m, Eye(SimCamera(car)), "blue", 25)
    assert r["ok"] and r["result"] == "done", r
    p = car.pose()
    surface = math.dist((p["x"], p["y"]), (-80, 150)) - 8
    assert surface == pytest.approx(25, abs=8)


def test_approach_searches_by_turning(clock):
    car, m = sim_motion(clock)
    car.heading = 180                                     # 背对着球，先要转着找
    r = approach(m, Eye(SimCamera(car)), "blue", 30)
    assert r["ok"], r
    assert r["rounds"] > 3


def test_approach_hidden_object(clock):
    car, m = sim_motion(clock)
    r = approach(m, Eye(SimCamera(car)), "red", 25)      # 红杯子在茶几后面
    assert not r["ok"] and r["result"] == "not_found" and "红色" in r["detail"]


def test_approach_respects_budget_and_abort(clock):
    car, m = sim_motion(clock)
    r = approach(m, Eye(SimCamera(car)), "blue", 25, budget=lambda s: "超时间了")
    assert r["result"] == "budget"
    m.abort.set()
    assert approach(m, Eye(SimCamera(car)), "blue", 25)["result"] == "aborted"
