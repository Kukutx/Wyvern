"""网页网关的安全与健壮性：Host/Origin/Content-Type 校验、口令、请求体上限、并发与异常处理。"""

from __future__ import annotations

import base64
import hashlib
import http.client
import json
import re
import threading
from http.server import ThreadingHTTPServer

import pytest

from wyvern_ai.camera import Image
from wyvern_ai.car import CarError
from wyvern_ai.runtime import Settings, build
from wyvern_ai.web import content_security_policy, create_server, host_allowed, is_loopback, make_handler

FAKE_TOKEN = "s3cret-token-123"  # noqa: S105  gitleaks:allow 测试用假口令


class FakeProvider:
    model = "fake"

    def __init__(self, toolbox, gate: threading.Event | None = None, fail: bool = False):
        self.toolbox = toolbox
        self.gate = gate
        self.fail = fail
        self.resets = 0

    def chat(self, text):
        self.toolbox.new_turn()
        self.toolbox.call("move", {"distance_cm": 10})
        if self.gate is not None:
            self.gate.wait(5)
        if self.fail:
            raise RuntimeError("模型服务不可用")
        return f"收到：{text}"

    def reset(self):
        self.resets += 1


@pytest.fixture
def gateway():
    servers = []

    def start(token: str = "", **provider_kw):
        rt = build(Settings(car="sim"), with_provider=False)
        rt.provider = FakeProvider(rt.toolbox, **provider_kw)
        server = ThreadingHTTPServer(("127.0.0.1", 0), make_handler(rt, token))
        threading.Thread(target=server.serve_forever, daemon=True).start()
        servers.append(server)
        return rt, server.server_address[1]

    yield start
    for s in servers:
        s.shutdown()


def call(port, method, path, body=None, headers=None):
    conn = http.client.HTTPConnection("127.0.0.1", port, timeout=10)
    h = {"Host": f"127.0.0.1:{port}"}
    h.update(headers or {})
    data = body if isinstance(body, (bytes, type(None))) else json.dumps(body).encode()
    if data is not None and "Content-Type" not in h:
        h["Content-Type"] = "application/json"
    conn.request(method, path, body=data, headers=h)
    resp = conn.getresponse()
    raw = resp.read()
    conn.close()
    try:
        payload = json.loads(raw)
    except (json.JSONDecodeError, UnicodeDecodeError):
        payload = raw
    return resp.status, dict(resp.getheaders()), payload


def test_page_csp_matches_inline_scripts(gateway):
    _, port = gateway()
    status, headers, page = call(port, "GET", "/")
    assert status == 200
    html = page.decode("utf-8")
    csp = headers["Content-Security-Policy"]
    assert "frame-ancestors 'none'" in csp and "default-src 'none'" in csp
    for tag in ("script", "style"):
        for body in re.findall(rf"<{tag}>(.*?)</{tag}>", html, flags=re.S):
            digest = base64.b64encode(hashlib.sha256(body.encode()).digest()).decode()
            assert f"'sha256-{digest}'" in csp
    assert headers["X-Content-Type-Options"] == "nosniff"
    assert headers["Cache-Control"] == "no-store"


def test_security_headers_on_every_response_without_duplicates(gateway):
    """通用安全头（#3）在 end_headers 里补上；页面自己有完整 CSP 时只发那一条。"""
    _, port = gateway()
    for path, host in (("/", None), ("/api/info", None), ("/nope", None), ("/", "evil.example")):
        conn = http.client.HTTPConnection("127.0.0.1", port, timeout=10)
        conn.request("GET", path, headers={"Host": host or f"127.0.0.1:{port}"})
        resp = conn.getresponse()
        resp.read()
        names = [k.lower() for k, _ in resp.getheaders()]
        conn.close()
        for name in ("x-frame-options", "content-security-policy", "x-content-type-options",
                     "referrer-policy", "cache-control"):
            assert names.count(name) == 1, (path, host, name, names)
        if path == "/" and host is None:
            assert "default-src 'none'" in resp.getheader("Content-Security-Policy")


def test_host_header_blocks_dns_rebinding(gateway):
    _, port = gateway()
    for path in ("/", "/api/status"):
        status, _, body = call(port, "GET", path, headers={"Host": f"evil.example:{port}"})
        assert status == 403 and body["code"] == "bad_host"
    status, _, _ = call(port, "POST", "/api/stop", b"", headers={"Host": "evil.example"})
    assert status == 403
    for host in (f"localhost:{port}", f"192.168.1.20:{port}", "wyvern-car.local", f"[::1]:{port}"):
        assert call(port, "GET", "/api/status", headers={"Host": host})[0] == 200


def test_post_needs_json_and_same_origin(gateway):
    _, port = gateway()
    status, _, body = call(port, "POST", "/api/chat", b'{"text":"go"}', headers={"Content-Type": "text/plain"})
    assert status == 415 and body["code"] == "bad_type"
    status, _, body = call(port, "POST", "/api/chat", {"text": "go"}, headers={"Origin": "http://evil.example"})
    assert status == 403 and body["code"] == "bad_origin"
    status, _, body = call(port, "POST", "/api/chat", {"text": "go"}, headers={"Origin": f"http://127.0.0.1:{port}"})
    assert status == 200 and body["reply"] == "收到：go"
    assert call(port, "OPTIONS", "/api/chat")[0] == 405


def test_body_and_text_limits(gateway):
    _, port = gateway()
    status, _, body = call(port, "POST", "/api/chat", b"x" * 10, headers={"Content-Length": "999999"})
    assert status == 413
    status, _, body = call(port, "POST", "/api/chat", b"{}", headers={"Content-Length": "abc"})
    assert status == 400 and body["code"] == "bad_length"
    status, _, body = call(port, "POST", "/api/chat", b"[1, 2]")
    assert status == 400 and body["code"] == "bad_json"
    status, _, body = call(port, "POST", "/api/chat", {"text": "  "})
    assert status == 400 and body["code"] == "empty"
    status, _, body = call(port, "POST", "/api/chat", {"text": "前" * 501})
    assert status == 400 and body["code"] == "too_long"


def test_token_required_except_page_and_stop(gateway):
    _, port = gateway(token=FAKE_TOKEN)
    assert call(port, "GET", "/")[0] == 200
    status, _, body = call(port, "GET", "/api/status")
    assert status == 401 and body["code"] == "unauthorized"
    assert call(port, "GET", "/api/status", headers={"X-Token": "wrong"})[0] == 401
    assert call(port, "GET", "/api/status", headers={"X-Token": FAKE_TOKEN})[0] == 200
    assert call(port, "POST", "/api/chat", {"text": "go"})[0] == 401
    assert call(port, "POST", "/api/stop", b"")[0] == 200   # 停车永远放行


def test_busy_turn_reports_live_steps_and_blocks_reset(gateway):
    gate = threading.Event()
    rt, port = gateway(gate=gate)
    result = {}
    t = threading.Thread(target=lambda: result.update(r=call(port, "POST", "/api/chat", {"text": "走"})))
    t.start()
    for _ in range(100):
        st = call(port, "GET", "/api/status")[2]
        if st["busy"] and st["steps"]:
            break
        threading.Event().wait(0.02)
    assert st["busy"] and st["steps"][0]["name"] == "move"
    assert call(port, "POST", "/api/chat", {"text": "再走"})[2]["code"] == "busy"
    status, _, body = call(port, "POST", "/api/reset", {})
    assert status == 409 and body["code"] == "busy"
    assert rt.provider.resets == 0
    gate.set()
    t.join(5)
    status, _, body = result["r"]
    assert status == 200 and body["steps"][0]["name"] == "move" and body["actions"]
    assert call(port, "GET", "/api/status")[2]["busy"] is False
    assert call(port, "POST", "/api/reset", {})[0] == 200 and rt.provider.resets == 1


def test_model_error_stops_car(gateway):
    rt, port = gateway(fail=True)
    status, _, body = call(port, "POST", "/api/chat", {"text": "go"})
    assert status == 500 and body["code"] == "model"
    assert rt.motion.abort.is_set()
    assert call(port, "GET", "/api/status")[2]["status"]["moving"] is False


def test_info_status_and_camera(gateway):
    _, port = gateway()
    info = call(port, "GET", "/api/info")[2]
    assert info["sim"] is True and info["obstacle_cm"] == 20
    assert len(info["walls"]) == 4 and info["line_path"]
    st = call(port, "GET", "/api/status")[2]
    assert {"left", "right", "distance_cm", "blocked", "moving"} <= set(st["status"])
    if info["camera"]:
        status, headers, img = call(port, "GET", "/api/camera")
        assert status == 200 and headers["Content-Type"].startswith("image/") and len(img) > 100


def test_helpers():
    assert is_loopback("127.0.0.1") and is_loopback("localhost") and is_loopback("::1")
    assert not is_loopback("0.0.0.0") and not is_loopback("192.168.1.2")  # noqa: S104 只是比较地址
    assert host_allowed("192.168.4.1", frozenset()) and host_allowed("wyvern-car.local.", frozenset())
    assert not host_allowed("attacker.example", frozenset())
    assert host_allowed("my-pc", frozenset({"my-pc"}))


class FakeCamera:
    def __init__(self, fail: bool = False):
        self.fail = fail

    def capture(self):
        if self.fail:
            raise CarError("摄像头离线")
        return Image(media_type="image/jpeg", data=b"\xff\xd8fake")


def test_camera_endpoint(gateway):
    rt, port = gateway()
    rt.toolbox.camera = None
    assert call(port, "GET", "/api/camera")[0] == 404
    rt.toolbox.camera = FakeCamera()
    status, headers, img = call(port, "GET", "/api/camera")
    assert status == 200 and headers["Content-Type"] == "image/jpeg" and img == b"\xff\xd8fake"
    rt.toolbox.camera = FakeCamera(fail=True)
    status, _, body = call(port, "GET", "/api/camera")
    assert status == 502 and body["code"] == "camera"


def test_reset_head_and_unknown_paths(gateway):
    rt, port = gateway()
    assert call(port, "POST", "/api/reset", {})[0] == 200 and rt.provider.resets == 1
    assert call(port, "HEAD", "/")[0] == 200
    assert call(port, "GET", "/nope")[0] == 404
    assert call(port, "POST", "/api/nope", {})[0] == 404
    assert call(port, "POST", "/api/chat", [1, 2])[2]["code"] == "bad_json"
    origin = {"Origin": "http://[bad"}
    assert call(port, "POST", "/api/chat", {"text": "x"}, origin)[0] == 403
    assert call(port, "GET", "/", headers={"Host": "[bad"})[0] == 403


def test_car_errors_are_reported(gateway, monkeypatch):
    rt, port = gateway(fail=True)

    def broken(*_a, **_kw):
        raise CarError("连不上小车")

    monkeypatch.setattr(rt.car, "status", broken)
    st = call(port, "GET", "/api/status")[2]
    assert st["error"] == "连不上小车" and "status" not in st
    monkeypatch.setattr(rt.motion, "emergency_stop", broken)
    status, _, body = call(port, "POST", "/api/stop")
    assert status == 502 and body["code"] == "car"
    # 模型出错、停车也失败时仍然返回 500，不让异常冒到连接层
    assert call(port, "POST", "/api/chat", {"text": "go"})[2]["code"] == "model"


def test_csp_without_inline_code():
    csp = content_security_policy("<html><body>no scripts</body></html>")
    assert "script-src 'none'" in csp and "style-src 'none'" in csp


def test_create_server_token_and_urls(monkeypatch):
    rt = build(Settings(car="sim"), with_provider=False)
    monkeypatch.delenv("WYVERN_WEB_TOKEN", raising=False)
    monkeypatch.setenv("WYVERN_WEB_HOSTS", "my-pc, Car.Lan")
    server, token, urls = create_server(rt, "127.0.0.1", 0)
    try:
        assert token == "" and urls == [f"http://localhost:{server.server_address[1]}/"]
    finally:
        server.server_close()
    # 监听所有网卡：没给口令就自动生成，链接里带上
    server, token, urls = create_server(rt, "0.0.0.0", 0)  # noqa: S104 测试监听所有网卡时的口令
    try:
        assert len(token) >= 20 and all(u.endswith(f"#token={token}") for u in urls)
    finally:
        server.server_close()
    monkeypatch.setenv("WYVERN_WEB_TOKEN", FAKE_TOKEN)
    server, token, _ = create_server(rt, "0.0.0.0", 0)  # noqa: S104 同上
    server.server_close()
    assert token == FAKE_TOKEN


def test_manifest_served_without_token_but_host_checked(gateway):
    _, port = gateway(token=FAKE_TOKEN)
    status, headers, body = call(port, "GET", "/manifest.webmanifest")
    assert status == 200 and headers["Content-Type"] == "application/manifest+json"
    assert body["name"] == "Wyvern AI" and body["display"] == "standalone"
    assert body["icons"][0]["src"].startswith("data:image/svg+xml")
    assert call(port, "GET", "/manifest.webmanifest", headers={"Host": "evil.example"})[0] == 403
    csp = call(port, "GET", "/")[1]["Content-Security-Policy"]
    assert "manifest-src 'self'" in csp
