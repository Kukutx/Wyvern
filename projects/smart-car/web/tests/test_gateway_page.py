"""AI 网关页的浏览器测试：CSP 下无报错、实时步骤、急停、口令、三语、对话记录。

页面的 CSP 禁止 eval，所以这里只用选择器等待，不用 wait_for_function。
"""

from __future__ import annotations

import threading

import pytest

FAKE_TOKEN = "tok-123456789"  # noqa: S105  gitleaks:allow 测试用假口令


class SlowProvider:
    """两步动作之间停一下，好让页面在“执行中”时看到实时步骤。"""

    model = "fake-model"

    def __init__(self, toolbox):
        self.toolbox = toolbox
        self.gate = threading.Event()
        self.texts = []
        self.resets = 0

    def chat(self, text):
        self.texts.append(text)
        self.toolbox.new_turn()
        self.toolbox.call("move", {"distance_cm": 30})
        self.gate.wait(5)
        self.toolbox.call("turn", {"degrees": -90})
        return "完成"

    def reset(self):
        self.resets += 1


def test_loads_without_csp_errors(gateway, probe):
    _, url = gateway(SlowProvider)
    p = probe(viewport={"width": 1280, "height": 800})
    p.page.goto(url)
    p.page.wait_for_selector("#link[data-state=ok]")
    p.page.wait_for_selector("#mapCard:not([hidden])")
    assert "fake-model" in p.page.text_content("#model")
    assert p.errors == [], p.errors


def test_live_steps_then_reply_and_history(gateway, probe):
    rt, url = gateway(SlowProvider)
    p = probe(viewport={"width": 1280, "height": 800})
    p.page.goto(url)
    p.page.wait_for_selector("#link[data-state=ok]")
    p.page.click("#chips .chip >> nth=0")
    p.page.wait_for_selector(".typing")
    p.page.wait_for_selector(".log .steps li:text-is('直行 30 cm')")
    assert p.page.is_disabled("#send")
    rt.provider.gate.set()
    p.page.wait_for_selector(".msg.ai")
    assert p.page.text_content(".msg.ai") == "完成"
    steps = p.page.locator(".log .steps li").all_text_contents()
    assert steps == ["直行 30 cm", "左转 90°"]
    assert rt.provider.texts == ["前进 50 厘米"]
    p.page.reload()
    p.page.wait_for_selector(".msg.ai")
    assert p.page.locator(".msg.me").count() == 1, "刷新后对话记录还在"
    p.page.click("#reset")
    p.page.wait_for_selector(".msg", state="detached")
    assert rt.provider.resets == 1


def test_enter_sends_but_not_during_ime(gateway, probe):
    rt, url = gateway(SlowProvider)
    rt.provider.gate.set()
    p = probe(viewport={"width": 1280, "height": 800})
    p.page.goto(url)
    p.page.fill("#text", "前进")
    p.page.dispatch_event("#text", "keydown", {"key": "Enter", "isComposing": True})
    p.page.wait_for_timeout(200)
    assert rt.provider.texts == []
    p.page.press("#text", "Enter")
    p.page.wait_for_selector(".msg.ai")
    assert rt.provider.texts == ["前进"]


def test_escape_is_emergency_stop(gateway, probe):
    rt, url = gateway(SlowProvider)
    p = probe(viewport={"width": 1280, "height": 800})
    p.page.goto(url)
    p.page.wait_for_selector("#link[data-state=ok]")
    p.page.keyboard.press("Escape")
    p.page.wait_for_selector(".toast")
    assert rt.motion.abort.is_set()


def test_token_from_link_and_banner(gateway, probe):
    _, url = gateway(SlowProvider, token=FAKE_TOKEN)
    p = probe(viewport={"width": 1280, "height": 800})
    p.page.goto(url)
    p.page.wait_for_selector("#banner:not([hidden])")
    assert p.page.get_attribute("#link", "data-state") == "bad"
    q = probe(viewport={"width": 1280, "height": 800})
    q.page.goto(url + "#token=" + FAKE_TOKEN)
    q.page.wait_for_selector("#link[data-state=ok]")
    assert "#token" not in q.page.url
    assert q.errors == [], q.errors


def test_italian_interface(gateway, probe):
    _, url = gateway(SlowProvider)
    p = probe(locale="it-IT", viewport={"width": 390, "height": 844})
    p.page.goto(url)
    assert p.page.get_attribute("#text", "placeholder") == "Scrivi un comando per l'auto…"
    assert p.page.text_content("#stop span") == "Stop"
    assert p.page.get_attribute("html", "lang") == "it-IT"


def test_settings_switches_keep_their_width(gateway, probe):
    _, url = gateway(SlowProvider)
    p = probe()
    p.page.goto(url)
    p.page.click("#setBtn")
    widths = p.page.evaluate(
        "() => [...document.querySelectorAll('.sheet .switch')]"
        ".filter(e => e.offsetParent).map(e => e.getBoundingClientRect().width)"
    )
    assert widths and all(w == 46 for w in widths), widths


# 用较宽的字体检查（CI 和部分安卓机的默认字体比本机宽），留出余量
WIDE_FONT = ':root { --font: "DejaVu Sans", "Noto Sans CJK SC", "WenQuanYi Zen Hei", sans-serif !important; }'


@pytest.mark.parametrize("locale", ["zh-CN", "en-US", "it-IT"])
def test_no_clipped_text_on_small_phone(gateway, probe, locale):
    _, url = gateway(SlowProvider)
    p = probe(viewport={"width": 360, "height": 740}, locale=locale, bypass_csp=True)
    p.page.goto(url)
    p.page.add_style_tag(content=WIDE_FONT)
    p.page.wait_for_selector("#link[data-state=ok]")
    js = """() => [...document.querySelectorAll(
        '.seg button, .field, .pill, h1, .btn, .badge, .label, #model, .link-btn, .chip, .mini-switch, .note')]
      .filter(e => e.offsetParent && e.scrollWidth > e.clientWidth + 1)
      .map(e => e.textContent.trim().slice(0, 30))"""
    assert p.page.evaluate(js) == []
    p.page.click("#setBtn")
    p.page.wait_for_timeout(400)
    assert p.page.evaluate(js) == []


def test_installable_as_app(gateway, browser, tmp_path):
    """Chrome 认为页面可以“安装为应用”（清单、图标齐全）。无痕上下文不能安装，所以用独立的用户目录。"""
    import os

    _, url = gateway(SlowProvider)
    exe = os.environ.get("WYVERN_CHROMIUM")
    ctx = browser.browser_type.launch_persistent_context(str(tmp_path), **({"executable_path": exe} if exe else {}))
    try:
        page = ctx.new_page()
        page.goto(url)
        page.wait_for_selector("#link[data-state=ok]")
        cdp = ctx.new_cdp_session(page)
        assert cdp.send("Page.getInstallabilityErrors")["installabilityErrors"] == []
        manifest = cdp.send("Page.getAppManifest")
        assert manifest["errors"] == [] and manifest["url"].endswith("/manifest.webmanifest")
    finally:
        ctx.close()


def test_malformed_token_link_still_loads(gateway, probe):
    _, url = gateway(SlowProvider)
    p = probe(viewport={"width": 1280, "height": 800})
    p.page.goto(url + "#token=abc%zz")
    p.page.wait_for_selector("#link[data-state=ok]")
    assert "#token" not in p.page.url
    assert p.errors == [], p.errors


def test_switching_language_keeps_live_steps(gateway, probe):
    rt, url = gateway(SlowProvider)
    p = probe(viewport={"width": 1280, "height": 800})
    p.page.goto(url)
    p.page.wait_for_selector("#link[data-state=ok]")
    p.page.fill("#text", "前进")
    p.page.click("#send")
    p.page.wait_for_selector(".log .steps li")
    p.page.click("#setBtn")
    p.page.select_option("#optLang", "en")
    p.page.keyboard.press("Escape")
    assert p.page.is_visible(".typing")
    p.page.wait_for_selector(".log .steps li:text-is('Forward 30 cm')")
    rt.provider.gate.set()
    p.page.wait_for_selector(".msg.ai")
    assert p.errors == [], p.errors


def test_distance_trend_draws_and_colors_by_zone(gateway, probe):
    rt, url = gateway(SlowProvider)
    p = probe(viewport={"width": 1280, "height": 800})
    page = p.page
    page.goto(url)
    page.wait_for_selector("#link[data-state=ok]")
    assert "30" in page.get_attribute("#distTrend", "title")
    # 开到墙前（停在哪儿取决于机器快慢，可能是警告区也可能是危险区），大数字变色，走势图上有画东西
    rt.motion.move(400)
    page.wait_for_selector(".panel[data-zone=bad], .panel[data-zone=warn]", timeout=5000)
    painted = page.evaluate("""() => {
      const c = document.querySelector('#distTrend');
      const px = c.getContext('2d').getImageData(0, 0, c.width, c.height).data;
      let n = 0;
      for (let i = 3; i < px.length; i += 4) if (px[i]) n++;
      return n;
    }""")
    assert painted > 50
    zone, color, expected = page.evaluate("""() => {
      const zone = document.querySelector('.side > .panel').dataset.zone;
      const s = document.createElement('span');
      s.style.color = zone === 'bad' ? 'var(--danger)' : 'var(--warn)';
      document.body.append(s);
      return [zone, getComputedStyle(document.querySelector('#dist')).color, getComputedStyle(s).color];
    }""")
    assert color == expected, zone
