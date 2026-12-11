"""网页网关的接口冒烟测试：模拟器 + 假模型。"""

import json
import threading
import urllib.request
from http.server import ThreadingHTTPServer

from wyvern_ai.runtime import Settings, build
from wyvern_ai.web import make_handler


class EchoProvider:
    model = "fake"

    def __init__(self, toolbox):
        self.toolbox = toolbox

    def chat(self, text):
        self.toolbox.new_turn()
        self.toolbox.call("move", {"distance_cm": 10})
        return f"收到：{text}"

    def reset(self):
        pass


def test_web_endpoints():
    rt = build(Settings(car="sim"), with_provider=False)
    rt.provider = EchoProvider(rt.toolbox)
    server = ThreadingHTTPServer(("127.0.0.1", 0), make_handler(rt))
    threading.Thread(target=server.serve_forever, daemon=True).start()
    base = f"http://127.0.0.1:{server.server_address[1]}"
    try:
        resp = urllib.request.urlopen(base + "/")  # noqa: S310 本机测试服务
        page = resp.read().decode()
        assert "Wyvern AI 网关" in page
        assert resp.headers["X-Frame-Options"] == "DENY"            # 防点击劫持
        assert "frame-ancestors 'none'" in resp.headers["Content-Security-Policy"]
        assert resp.headers["Referrer-Policy"] == "no-referrer"
        assert resp.headers["X-Content-Type-Options"] == "nosniff"

        resp = urllib.request.urlopen(base + "/api/status")  # noqa: S310
        assert resp.headers["Cache-Control"] == "no-store" and resp.headers["X-Frame-Options"] == "DENY"
        st = json.loads(resp.read())
        assert st["status"]["distance_cm"] == 150.0 and "pose" in st

        req = urllib.request.Request(base + "/api/chat", data=json.dumps({"text": "前进"}).encode(),  # noqa: S310
                                     headers={"Content-Type": "application/json"}, method="POST")
        out = json.loads(urllib.request.urlopen(req).read())  # noqa: S310
        assert out["reply"] == "收到：前进"
        assert out["actions"] == ["直行 10 cm"]

        req = urllib.request.Request(base + "/api/stop", data=b"", method="POST")  # noqa: S310
        assert json.loads(urllib.request.urlopen(req).read())["ok"]  # noqa: S310
    finally:
        server.shutdown()
