"""页面测试的公共夹具：假固件、AI 网关、无头浏览器。

浏览器测试需要 playwright（pip install playwright && python -m playwright install chromium）。
本机已有 Chromium 时可以用环境变量 WYVERN_CHROMIUM 指向它，省得再下载。
"""

from __future__ import annotations

import os
import sys
import threading
from http.server import ThreadingHTTPServer
from pathlib import Path

import pytest

WEB = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(WEB))
sys.path.insert(0, str(WEB.parent / "ai-bridge"))


@pytest.fixture(scope="session")
def browser():
    sync_api = pytest.importorskip("playwright.sync_api")
    with sync_api.sync_playwright() as p:
        exe = os.environ.get("WYVERN_CHROMIUM")
        b = p.chromium.launch(executable_path=exe) if exe else p.chromium.launch()
        yield b
        b.close()


class PageProbe:
    """新开一个浏览器上下文，收集控制台错误。"""

    def __init__(self, browser, **ctx):
        opts = {"viewport": {"width": 390, "height": 844}, "has_touch": True, "locale": "zh-CN"}
        opts.update(ctx)
        self.ctx = browser.new_context(**opts)
        self.page = self.ctx.new_page()
        self.errors: list[str] = []
        self.page.on("console", lambda m: self.errors.append(m.text) if m.type == "error" else None)
        self.page.on("pageerror", lambda e: self.errors.append(str(e)))

    def close(self):
        self.ctx.close()


@pytest.fixture
def probe(browser):
    made = []

    def make(**ctx):
        p = PageProbe(browser, **ctx)
        made.append(p)
        return p

    yield make
    for p in made:
        p.close()


@pytest.fixture
def fake_car():
    """启动假固件，返回 (FakeCar, 页面地址)。"""
    import dev_server

    started = []

    def start(ws: bool = True, **opts):
        car, httpd, wsd = dev_server.start("127.0.0.1", 0, 0 if ws else None, **opts)
        started.append((httpd, wsd))
        port = httpd.server_address[1]
        url = f"http://127.0.0.1:{port}/?ws={wsd.port if wsd else 0}"
        return car, url

    yield start
    for httpd, wsd in started:
        httpd.shutdown()
        if wsd:
            wsd.shutdown()


@pytest.fixture
def gateway():
    """启动 AI 网关（模拟器 + 假模型），返回 (Runtime, 页面地址)。"""
    from wyvern_ai.runtime import Settings, build
    from wyvern_ai.web import make_handler

    servers = []

    def start(provider_factory, token: str = ""):
        rt = build(Settings(car="sim"), with_provider=False)
        rt.provider = provider_factory(rt.toolbox)
        server = ThreadingHTTPServer(("127.0.0.1", 0), make_handler(rt, token))
        threading.Thread(target=server.serve_forever, daemon=True).start()
        servers.append(server)
        return rt, f"http://127.0.0.1:{server.server_address[1]}/"

    yield start
    for s in servers:
        s.shutdown()
