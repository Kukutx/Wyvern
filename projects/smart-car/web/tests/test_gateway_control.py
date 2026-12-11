"""AI 网关页的直接控制：地图上画路线、去记住的地点、方向键手动驾驶、实时画面。

模拟器用真实时钟，车真的会在几秒内开过去；断言看模拟器里的状态，不只看页面。
"""

from __future__ import annotations

import threading
import time

import pytest


class IdleProvider:
    model = "fake-model"

    def __init__(self, toolbox):
        self.toolbox = toolbox
        self.gate = threading.Event()

    def chat(self, text):
        self.toolbox.new_turn()
        self.gate.wait(5)
        return "好"

    def reset(self):
        pass


def wait_until(cond, timeout=10.0, step=0.05):
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        if cond():
            return True
        time.sleep(step)
    return False


def moving(rt) -> bool:
    st = rt.car.status()
    return st.left != 0 or st.right != 0


def open_page(gateway, probe, **ctx):
    rt, url = gateway(IdleProvider)
    p = probe(**({"viewport": {"width": 1280, "height": 900}} | ctx))
    p.page.goto(url)
    p.page.wait_for_selector("#link[data-state=ok]")
    return rt, p


def tap_map(page, fx, fy):
    canvas = page.locator("#map")
    canvas.scroll_into_view_if_needed()
    box = canvas.bounding_box()
    page.mouse.click(box["x"] + box["width"] * fx, box["y"] + box["height"] * fy)


def test_tap_waypoints_then_go_drives_the_route(gateway, probe):
    rt, p = open_page(gateway, probe)
    page = p.page
    page.wait_for_selector("#mapCard:not([hidden])")
    page.wait_for_timeout(400)          # 等地图快照到了再按比例点
    assert page.is_disabled("#routeGo")
    tap_map(page, 0.5, 0.45)
    tap_map(page, 0.62, 0.45)
    tap_map(page, 0.62, 0.3)
    assert page.text_content("#routeInfo") == "3 个途经点"
    page.click("#routeUndo")
    assert page.text_content("#routeInfo") == "2 个途经点"
    start = rt.motion.pose()["xyh"]
    page.click("#routeGo")
    page.wait_for_selector("#routeGo.danger:text-is('停车')")
    page.wait_for_selector("#drivePad.locked")
    page.wait_for_selector(".toast:text-is('路线走完了')", timeout=30000)
    end = rt.motion.pose()["xyh"]
    assert abs(end[0] - start[0]) + abs(end[1] - start[1]) > 20
    page.wait_for_selector("#routeGo.primary:text-is('出发')")
    assert page.is_disabled("#routeGo")      # 路线走完就清空
    assert p.errors == [], p.errors


def test_drag_draws_route_and_stop_button_aborts(gateway, probe):
    rt, p = open_page(gateway, probe)
    page = p.page
    page.wait_for_selector("#mapCard:not([hidden])")
    page.wait_for_timeout(400)
    canvas = page.locator("#map")
    canvas.scroll_into_view_if_needed()
    box = canvas.bounding_box()
    page.mouse.move(box["x"] + box["width"] * 0.5, box["y"] + box["height"] * 0.6)
    page.mouse.down()
    for k in range(1, 16):
        page.mouse.move(box["x"] + box["width"] * 0.5, box["y"] + box["height"] * (0.6 - k * 0.03))
    page.mouse.up()
    text = page.text_content("#routeInfo")
    assert text.endswith("个途经点") and int(text.split()[0]) <= 3     # 直线化简成很少的点
    page.click("#routeGo")
    page.wait_for_selector("#routeGo.danger")
    assert wait_until(lambda: moving(rt))
    page.click("#routeGo")
    page.wait_for_selector(".toast:text-is('路线已停止')", timeout=10000)
    assert not moving(rt)


def test_go_to_remembered_place(gateway, probe):
    rt, p = open_page(gateway, probe)
    rt.toolbox.new_turn()
    rt.toolbox.call("remember_place", {"name": "门口"})
    rt.motion.move(40)
    page = p.page
    chip = page.locator("#places .chip[aria-label='去「门口」']")
    chip.wait_for(timeout=5000)
    chip.click()
    page.wait_for_selector(".toast:text-is('已到达「门口」')", timeout=30000)
    x, y, _ = rt.motion.pose()["xyh"]
    assert abs(x) < 12 and abs(y) < 12


@pytest.mark.parametrize("how", ["pointer", "keyboard"])
def test_hold_to_drive_and_release_to_stop(gateway, probe, how):
    rt, p = open_page(gateway, probe)
    page = p.page
    page.wait_for_selector("#driveCard:not([hidden])")
    y0 = rt.motion.pose()["xyh"][1]
    if how == "pointer":
        btn = page.locator("#drivePad [data-dir=up]")
        btn.scroll_into_view_if_needed()
        box = btn.bounding_box()
        page.mouse.move(box["x"] + box["width"] / 2, box["y"] + box["height"] / 2)
        page.mouse.down()
    else:
        page.locator("body").click(position={"x": 5, "y": 5})
        page.keyboard.down("w")
    assert wait_until(lambda: moving(rt), timeout=3)
    page.wait_for_timeout(600)
    assert moving(rt)                   # 按住期间页面一直续租
    if how == "pointer":
        page.mouse.up()
    else:
        page.keyboard.up("w")
    assert wait_until(lambda: not moving(rt), timeout=1.5)
    assert rt.motion.pose()["xyh"][1] > y0 + 5
    assert p.errors == [], p.errors


def test_typing_w_in_input_does_not_drive(gateway, probe):
    rt, p = open_page(gateway, probe)
    page = p.page
    page.click("#text")
    page.keyboard.down("w")
    page.wait_for_timeout(400)
    page.keyboard.up("w")
    assert not moving(rt)
    assert page.input_value("#text").startswith("w")


def test_drive_pad_locked_while_ai_runs(gateway, probe):
    rt, p = open_page(gateway, probe)
    page = p.page
    page.fill("#text", "等一下")
    page.click("#send")
    page.wait_for_selector("#drivePad.locked")
    assert page.is_visible("#driveNote") and not page.is_visible("#driveHint")
    rt.provider.gate.set()
    page.wait_for_selector(".msg.ai")
    page.wait_for_selector("#drivePad:not(.locked)")


def test_hide_drive_card_in_settings(gateway, probe):
    _, p = open_page(gateway, probe)
    page = p.page
    page.wait_for_selector("#driveCard:not([hidden])")
    page.click("#setBtn")
    page.click("label:has(#optDrive)")
    page.wait_for_selector("#driveCard[hidden]", state="attached")
    page.reload()
    page.wait_for_selector("#link[data-state=ok]")
    assert page.is_hidden("#driveCard")


def test_live_camera_refreshes(gateway, probe):
    _, p = open_page(gateway, probe)
    page = p.page
    page.wait_for_selector("#camCard:not([hidden])")
    page.locator("#camCard").scroll_into_view_if_needed()
    page.click("label.mini-switch")
    page.wait_for_selector("#camBtn[hidden]", state="attached")
    page.wait_for_selector("#cam:not([hidden])")
    seen = set()
    for _ in range(30):
        seen.add(page.get_attribute("#cam", "src"))
        if len(seen) >= 3:
            break
        page.wait_for_timeout(150)
    assert len(seen) >= 3
    page.click("label.mini-switch")
    page.wait_for_selector("#camBtn:not([hidden])")


def touch(cdp, kind, x=None, y=None):
    points = [] if kind == "touchEnd" else [{"x": x, "y": y}]
    cdp.send("Input.dispatchTouchEvent", {"type": kind, "touchPoints": points})


def test_touch_tap_hold_to_draw_and_plain_drag_scrolls(gateway, probe):
    _, p = open_page(gateway, probe, viewport={"width": 390, "height": 844}, is_mobile=True)
    page = p.page
    page.wait_for_selector("#mapCard:not([hidden])")
    page.wait_for_timeout(400)
    canvas = page.locator("#map")
    canvas.scroll_into_view_if_needed()
    page.evaluate("() => window.scrollBy(0, -200)")     # 地图上下都留出能滚的余地
    box = canvas.bounding_box()
    cx, cy = box["x"] + box["width"] / 2, box["y"] + box["height"] / 2
    page.touchscreen.tap(cx, cy - 60)
    assert page.text_content("#routeInfo") == "1 个途经点"

    cdp = page.context.new_cdp_session(page)
    # 直接拖：页面滚动，不加途经点
    y0 = page.evaluate("() => scrollY")
    touch(cdp, "touchStart", cx - 40, cy + 60)
    for k in range(1, 8):
        touch(cdp, "touchMove", cx - 40, cy + 60 - k * 20)
    touch(cdp, "touchEnd")
    page.wait_for_timeout(300)
    assert page.text_content("#routeInfo") == "1 个途经点"
    assert page.evaluate("() => scrollY") > y0

    # 按住片刻再拖：画线，页面不动
    box = canvas.bounding_box()
    cx, cy = box["x"] + box["width"] / 2, box["y"] + box["height"] / 2
    y1 = page.evaluate("() => scrollY")
    touch(cdp, "touchStart", cx - 60, cy + 40)
    page.wait_for_timeout(450)
    for k in range(1, 10):
        touch(cdp, "touchMove", cx - 60 + k * 12, cy + 40 - k * 8)
    touch(cdp, "touchEnd")
    page.wait_for_timeout(200)
    n = int(page.text_content("#routeInfo").split()[0])
    assert n >= 2
    assert page.evaluate("() => scrollY") == y1
    assert p.errors == [], p.errors


def test_phone_layout_is_one_scrolling_page(gateway, probe):
    _, p = open_page(gateway, probe, viewport={"width": 390, "height": 844})
    page = p.page
    page.wait_for_selector("#mapCard:not([hidden])")
    layout = page.evaluate("""() => {
      const top = s => document.querySelector(s).getBoundingClientRect().top;
      return {side: getComputedStyle(document.querySelector('.side')).display,
              order: ['.side > .panel', '.chat', '#camCard', '#driveCard', '#mapCard', '#reset'].map(top)};
    }""")
    assert layout["side"] == "contents"
    assert layout["order"] == sorted(layout["order"])     # 状态在对话上面，其余卡片依次在下面


@pytest.mark.parametrize(("width", "wide"), [(1440, True), (1024, False)])
def test_desktop_layout_gives_map_its_own_column_on_wide_screens(gateway, probe, width, wide):
    _, p = open_page(gateway, probe, viewport={"width": width, "height": 900})
    page = p.page
    page.wait_for_selector("#mapCard:not([hidden])")
    first = ".side > .panel:first-child"
    box = {s: page.locator(s).bounding_box() for s in (".chat", "#driveCard", "#mapCard", "#map", first)}
    if wide:
        # 三栏：对话 | 状态、摄像头、手动驾驶 | 地图，地图比窄侧栏里大得多
        assert box[".chat"]["x"] < box["#driveCard"]["x"] < box["#mapCard"]["x"]
        assert abs(box["#mapCard"]["y"] - box[first]["y"]) < 2           # 地图和状态卡顶端对齐
        assert box["#map"]["width"] >= 420
        # 左列卡片紧挨着排，地图再高也不会把它们撑开
        gaps = page.evaluate("""() => {
          const els = ['.side > .panel:first-child', '#camCard', '#driveCard', '#reset']
            .map(s => document.querySelector(s)).filter(e => !e.hidden).map(e => e.getBoundingClientRect());
          return els.slice(1).map((r, i) => r.top - els[i].bottom);
        }""")
        assert gaps and all(abs(g - 12) < 1.5 for g in gaps), gaps
        assert box[".chat"]["width"] >= 400
    else:
        assert box["#mapCard"]["x"] == box["#driveCard"]["x"]    # 两栏：侧栏里上下排
        assert box["#mapCard"]["y"] > box["#driveCard"]["y"]


def test_enlarged_map_keeps_estop_and_draws_with_plain_drag(gateway, probe):
    _, p = open_page(gateway, probe, viewport={"width": 390, "height": 844}, is_mobile=True)
    page = p.page
    page.wait_for_selector("#mapCard:not([hidden])")
    page.locator("#mapBig").scroll_into_view_if_needed()
    page.click("#mapBig")
    page.wait_for_selector("#mapCard.expanded")
    assert page.get_attribute("#mapBig", "aria-pressed") == "true"
    # 急停按钮没有被放大的地图盖住
    covered = page.evaluate("""() => {
      const stop = document.querySelector('#stop');
      const r = stop.getBoundingClientRect();
      return !stop.contains(document.elementFromPoint(r.x + r.width / 2, r.y + r.height / 2));
    }""")
    assert not covered
    page.wait_for_timeout(300)
    box = page.locator("#map").bounding_box()
    cx, cy = box["x"] + box["width"] / 2, box["y"] + box["height"] / 2
    cdp = page.context.new_cdp_session(page)
    touch(cdp, "touchStart", cx - 60, cy + 40)
    for k in range(1, 10):
        touch(cdp, "touchMove", cx - 60 + k * 12, cy + 40 - k * 8)
    touch(cdp, "touchEnd")
    page.wait_for_timeout(200)
    assert int(page.text_content("#routeInfo").split()[0]) >= 1
    page.click("#mapBig")
    page.wait_for_selector("#mapCard:not(.expanded)")
    assert page.evaluate("() => document.documentElement.classList.contains('map-big')") is False
    assert p.errors == [], p.errors


def test_keyboard_adds_waypoints_on_focused_map(gateway, probe):
    rt, p = open_page(gateway, probe, locale="en-US")
    page = p.page
    page.wait_for_selector("#mapCard:not([hidden])")
    page.locator("#map").focus()
    for _ in range(2):
        page.keyboard.press("Shift+ArrowUp")
    page.keyboard.press("Enter")
    assert page.text_content("#routeInfo") == "1 waypoint"
    page.keyboard.press("ArrowRight")
    page.keyboard.press(" ")
    assert page.text_content("#routeInfo") == "2 waypoints"
    page.keyboard.down("w")                     # 地图有焦点时 WASD 不开车
    page.wait_for_timeout(300)
    page.keyboard.up("w")
    assert not moving(rt)
    page.keyboard.press("Backspace")
    assert page.text_content("#routeInfo") == "1 waypoint"
    page.click("#routeGo")
    page.wait_for_selector(".toast:text-is('Route complete')", timeout=30000)
    y = rt.motion.pose()["xyh"][1]
    assert 85 < y < 115                         # 向前 100cm


def test_mouse_click_on_map_keeps_wasd_driving(gateway, probe):
    """点地图加途经点后按 W 照样开车：地图只有用 Tab 选中时才接管方向键和 WASD。"""
    rt, p = open_page(gateway, probe)
    page = p.page
    page.wait_for_selector("#mapCard:not([hidden])")
    page.wait_for_timeout(400)
    tap_map(page, 0.5, 0.4)
    assert page.text_content("#routeInfo") == "1 个途经点"
    page.keyboard.down("w")
    assert wait_until(lambda: moving(rt), timeout=3)
    page.keyboard.up("w")
    assert wait_until(lambda: not moving(rt), timeout=1.5)


def test_estop_wins_over_held_drive_key(gateway, probe):
    rt, p = open_page(gateway, probe)
    page = p.page
    page.wait_for_selector("#driveCard:not([hidden])")
    page.locator("body").click(position={"x": 5, "y": 5})
    page.keyboard.down("w")
    assert wait_until(lambda: moving(rt), timeout=3)
    page.keyboard.press("Escape")
    assert wait_until(lambda: not moving(rt), timeout=1.5)
    page.wait_for_timeout(600)                  # W 仍按着：急停后不会被下一次续租重新开起来
    assert not moving(rt)
    page.keyboard.up("w")
