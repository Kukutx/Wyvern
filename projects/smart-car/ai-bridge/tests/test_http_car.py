"""HttpCar 对接固件 /api/* 的格式：用一个假的小车 HTTP 服务验证。"""

import json
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlparse

import pytest

from wyvern_ai.car import CarError, HttpCar


def fake_firmware(token=""):
    seen = []

    class H(BaseHTTPRequestHandler):
        def log_message(self, *a):
            pass

        def do_GET(self):
            u = urlparse(self.path)
            q = {k: v[0] for k, v in parse_qs(u.query).items()}
            seen.append((u.path, q))
            if token and q.get("token") != token:
                self.send_response(401)
                self.end_headers()
                return
            body = json.dumps({"l": 150 if u.path == "/api/drive" else 0, "r": 150 if u.path == "/api/drive" else 0,
                               "d": 87.5, "b": 0, "rem": int(q.get("ms", 0)), "ip": "192.168.1.50"}).encode()
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.end_headers()
            self.wfile.write(body)

    server = ThreadingHTTPServer(("127.0.0.1", 0), H)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    return server, seen


def test_http_car_roundtrip():
    server, seen = fake_firmware()
    car = HttpCar(f"http://127.0.0.1:{server.server_address[1]}/")
    try:
        st = car.drive(10, 100, 60, 800)
        assert st.left == 150 and st.distance_cm == 87.5 and st.remaining_ms == 800
        assert seen[-1] == ("/api/drive", {"x": "10", "y": "100", "speed": "60", "ms": "800", "avoid": "1"})
        car.stop()
        assert seen[-1][0] == "/api/stop"
        assert car.status().ip == "192.168.1.50"
    finally:
        server.shutdown()


def test_http_car_token_and_errors():
    server, _seen = fake_firmware(token="s3cret")
    url = f"http://127.0.0.1:{server.server_address[1]}"
    try:
        with pytest.raises(CarError, match="401"):
            HttpCar(url).status()
        assert HttpCar(url, token="s3cret").status().ip == "192.168.1.50"
    finally:
        server.shutdown()
    with pytest.raises(CarError, match="连不上"):
        HttpCar("http://127.0.0.1:9", timeout=0.5).status()
