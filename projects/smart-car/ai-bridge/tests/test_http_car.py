"""HttpCar 对接固件 /api/* 的格式：用一个假的小车 HTTP 服务验证。"""

import json
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlparse

import pytest

from wyvern_ai.car import CLIENT_HEADER, CarError, HttpCar, Unsupported

INFO = {"fw": "0.3.0", "sim": 0, "features": {"ultrasonic": 1, "encoders": 1, "servo": 0, "line": 0},
        "limits": {"obstacle_cm": 25, "goal_lease_ms": 1500}, "geometry": {"wheel_mm": 65}}


def fake_firmware(token="", info=True):
    seen = []

    class H(BaseHTTPRequestHandler):
        def log_message(self, *a):
            pass

        def reply(self, code, body=None):
            data = json.dumps(body or {}).encode()
            self.send_response(code)
            self.send_header("Content-Type", "application/json")
            self.end_headers()
            self.wfile.write(data)

        def do_GET(self):
            u = urlparse(self.path)
            q = {k: v[0] for k, v in parse_qs(u.query).items()}
            seen.append((u.path, q, dict(self.headers)))
            if self.headers.get(CLIENT_HEADER) is None:
                return self.reply(403)
            if token and self.headers.get("X-Token") != token:
                return self.reply(401)
            if u.path == "/api/info":
                return self.reply(200, INFO) if info else self.reply(404)
            if u.path in ("/api/line", "/api/scan"):
                return self.reply(501, {"error": "disabled"})
            if u.path == "/api/scan/result":
                return self.reply(200, {"busy": 0, "pts": [[-20, 55.5], [0, -1.0], [20, 80.0]]})
            moving = u.path in ("/api/drive", "/api/move")
            body = {"l": 150 if moving else 0, "r": 150 if moving else 0, "d": 87.5, "b": 0,
                    "rem": int(q.get("ms", 0)), "ip": "192.168.1.50", "mode": "manual",
                    "odo": [0.0, 0.0, 0.0]}
            if u.path == "/api/move":
                body["goal"] = {"k": "move", "st": "run", "p": 0}
            return self.reply(200, body)

    server = ThreadingHTTPServer(("127.0.0.1", 0), H)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    return server, seen


def test_http_car_roundtrip():
    server, seen = fake_firmware()
    car = HttpCar(f"http://127.0.0.1:{server.server_address[1]}/")
    try:
        st = car.drive(10, 100, 60, 800)
        assert st.left == 150 and st.distance_cm == 87.5 and st.remaining_ms == 800
        assert seen[-1][:2] == ("/api/drive", {"x": "10", "y": "100", "speed": "60", "ms": "800", "avoid": "1"})
        car.stop()
        assert seen[-1][0] == "/api/stop"
        assert car.status().ip == "192.168.1.50"
        st = car.move(12.34, 50)
        assert seen[-1][:2] == ("/api/move", {"cm": "12.3", "speed": "50"}) and st.goal.state == "run"
        car.turn(-90, 40)
        assert seen[-1][:2] == ("/api/turn", {"deg": "-90", "speed": "40"})
        assert car.scan_result() == (False, [(-20, 55.5), (0, None), (20, 80.0)])
    finally:
        server.shutdown()


def test_http_car_info_and_unsupported():
    server, _ = fake_firmware()
    car = HttpCar(f"http://127.0.0.1:{server.server_address[1]}")
    try:
        info = car.info()
        assert info.fw == "0.3.0" and info.has("encoders") and not info.has("line")
        assert info.limit("obstacle_cm") == 25 and info.limit("servo_max_deg") == 80   # 缺的用默认值
        with pytest.raises(Unsupported):
            car.line(40, 5000)
    finally:
        server.shutdown()


def test_http_car_old_firmware_without_info():
    server, _ = fake_firmware(info=False)
    try:
        info = HttpCar(f"http://127.0.0.1:{server.server_address[1]}").info()
        assert info.fw == "unknown" and info.has("ultrasonic") and not info.has("encoders")
    finally:
        server.shutdown()


def test_http_car_token_only_in_header():
    server, seen = fake_firmware(token="s3cret")  # noqa: S106 测试用的假口令
    url = f"http://127.0.0.1:{server.server_address[1]}"
    try:
        with pytest.raises(CarError, match="401"):
            HttpCar(url).status()
        assert HttpCar(url, token="s3cret").status().ip == "192.168.1.50"  # noqa: S106 测试用的假口令
        _path, query, headers = seen[-1]
        assert "token" not in query and headers.get("X-Token") == "s3cret"
        assert headers.get(CLIENT_HEADER) == "1"
    finally:
        server.shutdown()
    with pytest.raises(CarError, match="连不上"):
        HttpCar("http://127.0.0.1:9", timeout=0.5).status()


def test_http_camera_capture_with_token():
    from wyvern_ai.camera import HttpCamera

    jpeg = b"\xff\xd8\xff\xe0fakejpeg"
    seen = []

    class H(BaseHTTPRequestHandler):
        def log_message(self, *a):
            pass

        def do_GET(self):
            seen.append((self.path, self.headers.get("X-Token")))
            if self.headers.get("X-Token") != "s3cret":
                self.send_response(401)
                self.end_headers()
                return
            self.send_response(200)
            self.send_header("Content-Type", "image/jpeg")
            self.end_headers()
            self.wfile.write(jpeg)

    server = ThreadingHTTPServer(("127.0.0.1", 0), H)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    url = f"http://127.0.0.1:{server.server_address[1]}"
    try:
        img = HttpCamera(url, token="s3cret").capture()  # noqa: S106 测试用的假口令
        assert img.media_type == "image/jpeg" and img.data == jpeg
        assert seen[-1] == ("/capture", "s3cret")
        with pytest.raises(CarError, match="口令"):
            HttpCamera(url).capture()
    finally:
        server.shutdown()
