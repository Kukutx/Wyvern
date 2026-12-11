"""无障碍扫描：用 axe-core 检查两个页面（深浅色、五种强调色、告警和错误状态都打开）。

需要 axe-core 的 axe.min.js（版本由 web/package-lock.json 固定），没有就跳过：
    npm ci --prefix web --ignore-scripts
    pytest -q web/tests/test_a11y.py
也可以用环境变量 WYVERN_AXE 指向别处的 axe.min.js。
"""

from __future__ import annotations

import os
from pathlib import Path

import pytest

AXE_PATH = os.environ.get("WYVERN_AXE") or str(Path(__file__).resolve().parents[1] / "node_modules/axe-core/axe.min.js")
pytestmark = pytest.mark.skipif(not Path(AXE_PATH).is_file(), reason="没装 axe-core（npm ci --prefix web）")

THEMES = ("dark", "light")
ACCENTS = ("teal", "blue", "violet", "amber", "pink")

# 把平时不容易同时出现的状态都打开，让配色组合都被检查到
FORCE_CAR = """() => {
  const q = s => document.querySelector(s);
  q('#distTile').classList.add('alert');
  q('#batTile').dataset.zone = 'bad';
  q('#banner').hidden = false;
  q('#bannerText').textContent = 'offline';
  q('#bannerBtn').hidden = false;
  q('#bannerBtn').textContent = 'retry';
  q('#link').dataset.state = 'bad';
  const avoid = q('#avoid');
  avoid.checked = false;
  avoid.dispatchEvent(new Event('change'));
}"""
FORCE_GATEWAY = """() => {
  const q = s => document.querySelector(s);
  const banner = q('#banner');
  banner.hidden = false;
  banner.textContent = 'offline';
  q('#link').dataset.state = 'warn';
  [['#bat', 'bad'], ['#mode', 'warn'], ['#goal', ''], ['#scan', '']].forEach(([s, cls]) => {
    const e = q(s);
    e.hidden = false;
    e.textContent = 'x 12%';
    e.className = ('badge ' + cls).trim();
  });
  const m = document.createElement('div');
  m.className = 'msg err';
  m.textContent = 'error';
  q('#log').append(m);
  // 地图位置不可靠的提示、驾驶键盘被锁的提示
  q('#mapWarn').hidden = false;
  q('#driveNote').hidden = false;
  q('#drivePad').classList.add('locked');
}"""


class EchoProvider:
    model = "fake"

    def __init__(self, toolbox):
        self.toolbox = toolbox

    def chat(self, text):
        self.toolbox.new_turn()
        self.toolbox.call("move", {"distance_cm": 10})
        return f"ok: {text}"

    def reset(self):
        pass


def axe_violations(page) -> list[str]:
    page.add_script_tag(path=AXE_PATH)
    found = page.evaluate("""async () => {
      const r = await axe.run(document, {resultTypes: ['violations']});
      return r.violations.map(v => v.id + ': ' + v.nodes.map(n => n.target.join(' ')).join(', '));
    }""")
    return list(found)


def sweep(page, label: str) -> list[str]:
    problems = []
    for theme in THEMES:
        for accent in ACCENTS:
            page.evaluate(
                "([t, a]) => Object.assign(document.documentElement.dataset, {theme: t, accent: a})",
                [theme, accent],
            )
            page.wait_for_timeout(450)  # 等颜色过渡结束
            problems += [f"{label}/{theme}/{accent}: {v}" for v in axe_violations(page)]
    return problems


def test_car_page_a11y(fake_car, probe):
    _, url = fake_car()
    problems = []
    for vp in ({"width": 390, "height": 844}, {"width": 844, "height": 390}):
        p = probe(viewport=vp, bypass_csp=True)
        p.page.goto(url)
        p.page.wait_for_selector("#link[data-state=ok]")
        problems += [f"car/{vp['width']}: {v}" for v in axe_violations(p.page)]
        p.page.click("#setBtn")
        p.page.wait_for_timeout(400)  # 等面板动画结束，否则半透明时的颜色会被误报
        problems += [f"car/{vp['width']}/settings: {v}" for v in axe_violations(p.page)]
        p.page.keyboard.press("Escape")
    for layout in ("split", "tank", "buttons"):
        p = probe(bypass_csp=True)
        p.page.goto(url)
        p.page.click("#setBtn")
        p.page.click(f"#layoutSeg [data-v={layout}]")
        p.page.keyboard.press("Escape")
        problems += [f"car/{layout}: {v}" for v in axe_violations(p.page)]
    p = probe(bypass_csp=True)
    p.page.goto(url)
    p.page.wait_for_selector("#link[data-state=ok]")
    p.page.evaluate(FORCE_CAR)
    problems += sweep(p.page, "car/forced")
    assert not problems, "\n".join(problems)


def test_gateway_page_a11y(gateway, probe):
    rt, url = gateway(EchoProvider)
    problems = []
    for vp in ({"width": 390, "height": 844}, {"width": 1280, "height": 800}):
        p = probe(viewport=vp, bypass_csp=True)
        p.page.goto(url)
        p.page.wait_for_selector("#link[data-state=ok]")
        problems += [f"gw/{vp['width']}: {v}" for v in axe_violations(p.page)]
        p.page.click("#setBtn")
        p.page.wait_for_timeout(400)  # 等面板动画结束，否则半透明时的颜色会被误报
        problems += [f"gw/{vp['width']}/settings: {v}" for v in axe_violations(p.page)]
    p = probe(viewport={"width": 1280, "height": 800}, bypass_csp=True)
    p.page.goto(url)
    p.page.wait_for_selector("#link[data-state=ok]")
    p.page.fill("#text", "前进")
    p.page.click("#send")
    p.page.wait_for_selector(".msg.ai")
    # 记住一个地点、在地图上点一个途经点，让地点按钮和路线按钮都处于可用状态
    rt.toolbox.new_turn()
    rt.toolbox.call("remember_place", {"name": "门口"})
    p.page.wait_for_selector("#places .chip")
    canvas = p.page.locator("#map")
    canvas.scroll_into_view_if_needed()
    box = canvas.bounding_box()
    p.page.mouse.click(box["x"] + box["width"] / 2, box["y"] + box["height"] / 3)
    p.page.wait_for_selector("#routeGo:enabled")
    p.page.evaluate(FORCE_GATEWAY)
    problems += sweep(p.page, "gw/forced")
    assert not problems, "\n".join(problems)
