"""遥控页的浏览器测试：连接、操控、停车、设置、口令、可访问性。用假固件代替 ESP32。"""

from __future__ import annotations

import re
import time

import pytest

FAKE_TOKEN = "abcdef123456"  # noqa: S105  gitleaks:allow 测试用假口令


def wait_for(cond, timeout=3.0, step=0.05):
    end = time.time() + timeout
    while time.time() < end:
        if cond():
            return True
        time.sleep(step)
    return cond()


def drag(page, selector, dx, dy, hold_ms=400):
    box = page.locator(selector).bounding_box()
    cx, cy = box["x"] + box["width"] / 2, box["y"] + box["height"] / 2
    page.mouse.move(cx, cy)
    page.mouse.down()
    page.mouse.move(cx + dx, cy + dy, steps=6)
    page.wait_for_timeout(hold_ms)


def parse(c):
    return [int(v) for v in c.split(",")]


def open_settings(page):
    page.click("#setBtn")
    page.wait_for_selector("#settings[open]")


def test_loads_clean_and_connects_over_websocket(fake_car, probe):
    car, url = fake_car()
    p = probe()
    p.page.goto(url)
    p.page.wait_for_function("document.querySelector('#link').dataset.state === 'ok'")
    assert p.page.text_content("#link") == "实时连接"
    assert p.page.text_content("#dist") == "150"
    p.page.wait_for_timeout(800)
    assert car.commands == [], "打开页面不应发任何指令（会打断 AI 网关的动作）"
    assert p.errors == []


def test_joystick_drives_then_stops_once(fake_car, probe):
    car, url = fake_car()
    p = probe()
    p.page.goto(url)
    p.page.wait_for_function("document.querySelector('#link').dataset.state === 'ok'")
    drag(p.page, "#stMain .base", 0, -200)
    assert wait_for(lambda: any(parse(c)[1] == 100 for c in car.commands))
    moving = [parse(c) for c in car.commands]
    assert all(c[0] == 0 and c[2] == 70 and c[3] == 1 for c in moving)
    p.page.mouse.up()
    assert wait_for(lambda: parse(car.commands[-1])[:2] == [0, 0])
    n = len(car.commands)
    p.page.wait_for_timeout(600)
    assert len(car.commands) == n, "松手后只发一次停车，不再发心跳"


def test_http_fallback_and_latency_display(fake_car, probe):
    car, url = fake_car(ws=False)
    p = probe()
    p.page.goto(url)
    p.page.wait_for_function("document.querySelector('#link').textContent.startsWith('HTTP')")
    drag(p.page, "#stMain .base", 150, 0)
    assert wait_for(lambda: any(parse(c)[0] > 0 for c in car.commands))
    x = max(parse(c)[0] for c in car.commands)
    assert x == 80, "满偏时转向按默认灵敏度 80% 缩放"
    p.page.mouse.up()
    assert wait_for(lambda: parse(car.commands[-1])[:2] == [0, 0])


def test_tank_and_split_layouts(fake_car, probe):
    car, url = fake_car()
    p = probe()
    p.page.goto(url)
    open_settings(p.page)
    p.page.click("#layoutSeg [data-v=tank]")
    p.page.keyboard.press("Escape")
    assert p.page.is_visible("#stLeft") and not p.page.is_visible("#stMain")
    drag(p.page, "#stLeft .base", 0, -300)
    assert wait_for(lambda: car.commands and parse(car.commands[-1])[0] > 0 and parse(car.commands[-1])[1] > 0)
    x, y = parse(car.commands[-1])[:2]
    assert x == y == 50, "只推左轮满 → 左轮全速、右轮停：x = y = 50"
    p.page.mouse.up()

    open_settings(p.page)
    p.page.click("#layoutSeg [data-v=split]")
    p.page.keyboard.press("Escape")
    drag(p.page, "#stThrottle .base", 100, -300)
    assert wait_for(lambda: parse(car.commands[-1])[1] == 100)
    assert parse(car.commands[-1])[0] == 0, "油门条只管前后"
    p.page.mouse.up()


def test_keyboard_and_speed_shortcuts(fake_car, probe):
    car, url = fake_car()
    p = probe(has_touch=False)
    p.page.goto(url)
    p.page.wait_for_function("document.querySelector('#link').dataset.state === 'ok'")
    p.page.keyboard.press("3")
    assert p.page.text_content("#speedVal") == "100%"
    p.page.keyboard.down("ArrowUp")
    assert wait_for(lambda: car.commands and car.commands[-1] == "0,100,100,1")
    p.page.keyboard.up("ArrowUp")
    assert wait_for(lambda: car.commands[-1] == "0,0,100,1")
    p.page.keyboard.press("-")
    assert p.page.text_content("#speedVal") == "90%"


def test_stop_button_calls_emergency_stop(fake_car, probe):
    car, url = fake_car()
    p = probe()
    p.page.goto(url)
    p.page.wait_for_function("document.querySelector('#link').dataset.state === 'ok'")
    p.page.click("#stop")
    assert wait_for(lambda: car.stops == 1)
    assert car.commands and parse(car.commands[-1])[:2] == [0, 0]


def test_obstacle_blocks_and_alerts(fake_car, probe):
    car, url = fake_car()
    car.sim.y = 128          # 离北墙 22cm
    p = probe()
    p.page.goto(url)
    p.page.wait_for_function("document.querySelector('#link').dataset.state === 'ok'")
    open_settings(p.page)
    p.page.click("#layoutSeg [data-v=buttons]")
    p.page.keyboard.press("Escape")
    btn = p.page.locator("#dpad [data-dir=up]").bounding_box()
    p.page.mouse.move(btn["x"] + 20, btn["y"] + 20)
    p.page.mouse.down()
    # 状态帧里的距离是新测的一次（模拟器带噪声），挡住标志来自上一步，刚好卡在阈值上时两者可能差一帧
    p.page.wait_for_selector("#distTile.alert[data-zone=bad]", timeout=4000)
    p.page.mouse.up()


def test_settings_persist_language_theme(fake_car, probe):
    _, url = fake_car()
    p = probe(color_scheme="dark")
    p.page.goto(url)
    open_settings(p.page)
    p.page.select_option("#optLang", "it")
    p.page.click("#themeSeg [data-v=light]")
    p.page.click("#accentSeg [data-v=violet]")
    p.page.keyboard.press("Escape")
    assert p.page.text_content("#stop span") == "Stop"
    p.page.reload()
    root = p.page.locator("html")
    assert root.get_attribute("lang") == "it-IT"
    assert root.get_attribute("data-theme") == "light"
    assert root.get_attribute("data-accent") == "violet"
    assert p.page.text_content(".label[data-t=distance]") == "Distanza"


def test_every_language_fills_every_label(fake_car, probe):
    _, url = fake_car()
    p = probe()
    p.page.goto(url)
    for lang in ("zh", "en", "it"):
        open_settings(p.page)
        p.page.select_option("#optLang", lang)
        p.page.keyboard.press("Escape")
        empty = p.page.evaluate("""() => [...document.querySelectorAll('[data-t]')]
            .filter(e => !e.textContent.trim()).map(e => e.dataset.t)""")
        assert empty == [], (lang, empty)


def test_token_flow(fake_car, probe):
    _car, url = fake_car(token=FAKE_TOKEN)
    p = probe()
    p.page.goto(url)
    drag(p.page, "#stMain .base", 0, -100, hold_ms=200)
    p.page.mouse.up()
    p.page.wait_for_selector("#banner:not([hidden])")
    assert p.page.get_attribute("#link", "data-state") == "bad"
    p.page.click("#bannerBtn")
    p.page.fill("#optToken", FAKE_TOKEN)
    p.page.click("#tokenForm button[type=submit]")
    p.page.keyboard.press("Escape")
    p.page.wait_for_function("document.querySelector('#link').dataset.state === 'ok'")
    assert p.page.is_hidden("#banner")

    # 链接里带 #token= 时自动读入并从地址栏抹掉
    q = probe()
    q.page.goto(url + "#token=" + FAKE_TOKEN)
    q.page.wait_for_function("document.querySelector('#link').dataset.state === 'ok'")
    assert "#token" not in q.page.url


def test_forbidden_over_home_network(fake_car, probe):
    _, url = fake_car(ws=False, forbid=True)
    p = probe()
    p.page.goto(url)
    p.page.wait_for_function("document.querySelector('#link').textContent.startsWith('HTTP')")
    drag(p.page, "#stMain .base", 0, -100, hold_ms=300)
    p.page.mouse.up()
    p.page.wait_for_selector("#banner:not([hidden])")
    assert "API_TOKEN" in p.page.text_content("#bannerText")


def test_buttons_have_accessible_names(fake_car, probe):
    _, url = fake_car()
    p = probe()
    p.page.goto(url)
    nameless = p.page.evaluate("""() => [...document.querySelectorAll('button, [role=application], input')]
        .filter(e => !e.closest('[hidden]'))
        .filter(e => !(e.getAttribute('aria-label') || e.textContent.trim() || e.labels?.length || e.title))
        .map(e => e.outerHTML.slice(0, 80))""")
    assert nameless == []


def test_landscape_layout_has_no_overflow(fake_car, probe):
    _, url = fake_car()
    p = probe(viewport={"width": 844, "height": 390})
    p.page.goto(url)
    for layout in ("joystick", "split", "tank", "buttons"):
        open_settings(p.page)
        p.page.click(f"#layoutSeg [data-v={layout}]")
        p.page.keyboard.press("Escape")
        overflow = p.page.evaluate("document.documentElement.scrollHeight > innerHeight + 1")
        assert not overflow, layout
        stop = p.page.locator("#stop").bounding_box()
        assert stop["y"] + stop["height"] <= 390, layout
    assert re.match(r"^\d+$", p.page.text_content("#dist"))


def steer_fill(page) -> float:
    return float(page.evaluate("() => getComputedStyle(document.querySelector('#optSteer')).getPropertyValue('--r')"))


def test_settings_controls_keep_their_shape(fake_car, probe):
    """开关不被同行文字撑宽；滑块的填充比例跟着数值走。"""
    _, url = fake_car()
    p = probe()
    p.page.goto(url)
    open_settings(p.page)
    widths = p.page.evaluate(
        "() => [...document.querySelectorAll('.switch')]"
        ".filter(e => e.offsetParent).map(e => e.getBoundingClientRect().width)"
    )
    assert widths and all(w == 46 for w in widths), widths
    ratio = steer_fill(p.page)
    assert ratio == pytest.approx((80 - 30) / (100 - 30), abs=1e-3)
    p.page.focus("#optSteer")
    p.page.keyboard.press("End")
    ratio = steer_fill(p.page)
    assert ratio == 1


# 用较宽的字体检查（CI 和部分安卓机的默认字体比本机宽），留出余量
WIDE_FONT = ':root { --font: "DejaVu Sans", "Noto Sans CJK SC", "WenQuanYi Zen Hei", sans-serif !important; }'


@pytest.mark.parametrize("locale", ["zh-CN", "en-US", "it-IT"])
def test_no_clipped_text_on_small_phone(fake_car, probe, locale):
    """360px 宽的小屏上，三种语言的按钮、标签都不被截断。"""
    _, url = fake_car()
    p = probe(viewport={"width": 360, "height": 740}, locale=locale, bypass_csp=True)
    p.page.goto(url)
    p.page.add_style_tag(content=WIDE_FONT)
    p.page.wait_for_selector("#link[data-state=ok]")
    open_settings(p.page)
    clipped = p.page.evaluate("""() => [...document.querySelectorAll(
        '.seg button, .field, .pill, h1, .tile .label, .avoid small, .stop, .btn')]
      .filter(e => e.offsetParent && e.scrollWidth > e.clientWidth + 1)
      .map(e => e.textContent.trim().slice(0, 30))""")
    assert clipped == []


def test_line_follow_button_starts_renews_and_stops(fake_car, probe):
    car, url = fake_car()
    p = probe()
    leases = []
    p.page.on("request", lambda r: leases.append(time.time()) if "api/status" in r.url else None)
    p.page.goto(url)
    p.page.wait_for_selector("#link[data-state=ok]")
    p.page.wait_for_selector("#lineBtn:not([hidden])")
    p.page.click("#lineBtn")
    p.page.wait_for_selector("#lineBtn[aria-pressed=true]")
    p.page.wait_for_selector("#lineBtn .dots i.on")        # 压着黑线：传感器点亮
    assert "line" in car.commands
    start = time.time()
    p.page.wait_for_timeout(1600)
    assert car.sim.status().mode == "line"
    assert len([t for t in leases if t >= start]) >= 2          # 页面在续期
    p.page.click("#lineBtn")
    p.page.wait_for_selector("#lineBtn[aria-pressed=false]")
    assert car.stops >= 1 and car.sim.status().mode == "manual"
    assert p.errors == [], p.errors


def test_line_follow_ends_when_line_is_lost(fake_car, probe):
    car, url = fake_car()
    p = probe()
    p.page.goto(url)
    p.page.wait_for_selector("#lineBtn:not([hidden])")
    p.page.click("#lineBtn")
    p.page.wait_for_selector("#lineBtn[aria-pressed=true]")
    car.sim.x, car.sim.y = -100.0, -100.0       # 把车挪离黑线
    p.page.wait_for_selector(".toast:text-is('找不到黑线，已停车')", timeout=6000)
    p.page.wait_for_selector("#lineBtn[aria-pressed=false]")


def test_stick_cancels_line_follow(fake_car, probe):
    _, url = fake_car()
    p = probe()
    p.page.goto(url)
    p.page.wait_for_selector("#lineBtn:not([hidden])")
    p.page.click("#lineBtn")
    p.page.wait_for_selector("#lineBtn[aria-pressed=true]")
    drag(p.page, "#stMain", 0, -60)
    p.page.wait_for_selector("#lineBtn[aria-pressed=false]")
    p.page.mouse.up()


def test_no_line_button_without_sensors(fake_car, probe):
    car, url = fake_car()
    car.sim.features["line"] = False
    p = probe()
    p.page.goto(url)
    p.page.wait_for_selector("#link[data-state=ok]")
    p.page.wait_for_timeout(300)
    assert p.page.is_hidden("#lineBtn")


@pytest.mark.parametrize("key", ["Space", "Escape"])
def test_keyboard_stop_ends_line_follow(fake_car, probe, key):
    car, url = fake_car()
    p = probe()
    p.page.goto(url)
    p.page.wait_for_selector("#lineBtn:not([hidden])")
    p.page.click("#lineBtn")
    p.page.wait_for_selector("#lineBtn[aria-pressed=true]")
    p.page.locator("body").click(position={"x": 5, "y": 300})
    p.page.keyboard.press(key)
    p.page.wait_for_selector("#lineBtn[aria-pressed=false]")
    assert car.sim.status().mode == "manual"
