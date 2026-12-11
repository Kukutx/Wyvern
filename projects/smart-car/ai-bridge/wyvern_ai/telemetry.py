"""记录与回放。

记录：网关加 --record，把每句用户指令、模型回复、每次工具调用（参数、结果、调用后的位置）按时间写进
JSON Lines 文件，一行一个事件。文件只在本机，里面有对话原文，分享前自己看一遍。

回放：
  wyvern-ai replay 文件.jsonl              按时间列出发生了什么
  wyvern-ai replay 文件.jsonl --svg 轨迹.svg  画出走过的路线（模拟器的录像还会画出房间）
  wyvern-ai replay 文件.jsonl --rerun       不调模型，把记录下来的工具调用在模拟器里重放一遍，
                                            对比每一步的结果和最终位置（改了动作层或导航之后查回归）
"""

from __future__ import annotations

import json
import math
import time
from collections.abc import Callable
from dataclasses import dataclass, field
from datetime import datetime
from pathlib import Path
from typing import Any
from xml.sax.saxutils import escape

from .guard import open_private

FORMAT_VERSION = 1


def default_path(target: str) -> Path:
    """target 是目录（或以 / 结尾）时在里面按时间起名，否则就是文件名。"""
    p = Path(target)
    if target.endswith(("/", "\\")) or p.is_dir():
        p.mkdir(parents=True, exist_ok=True)
        return p / f"wyvern-{datetime.now().strftime('%Y%m%d-%H%M%S')}.jsonl"
    return p


class Recorder:
    def __init__(self, path: Path, header: dict | None = None, clock: Callable[[], float] = time.monotonic):
        self.path = path
        self.clock = clock
        self.t0 = clock()
        path.parent.mkdir(parents=True, exist_ok=True)
        self._f = open_private(path, "a")       # 含用户原话和模型回复，只给自己读
        self.write("start", version=FORMAT_VERSION, wall_time=datetime.now().isoformat(timespec="seconds"),
                   **(header or {}))

    def write(self, kind: str, **data: Any) -> None:
        line = {"t": round(self.clock() - self.t0, 3), "type": kind, **data}
        self._f.write(json.dumps(line, ensure_ascii=False, default=str) + "\n")
        self._f.flush()

    def close(self) -> None:
        if not self._f.closed:
            self.write("end")
            self._f.close()


class RecordingProvider:
    """包一层模型：记下用户说的话和模型的回复，其余属性原样转给里面的 provider。"""

    def __init__(self, inner: Any, recorder: Recorder):
        self._inner = inner
        self._rec = recorder
        self.name = str(getattr(inner, "name", type(inner).__name__))

    def chat(self, user_text: str) -> str:
        self._rec.write("user", text=user_text)
        try:
            reply = self._inner.chat(user_text)
        except Exception as e:
            self._rec.write("error", error=f"{type(e).__name__}: {e}")
            raise
        self._rec.write("reply", text=reply)
        return reply

    def reset(self) -> None:
        self._rec.write("reset")
        self._inner.reset()

    def __getattr__(self, item: str) -> Any:
        return getattr(self._inner, item)


# ---------------------------------------------------------------------------
# 读取与展示
# ---------------------------------------------------------------------------

def load(path: Path) -> list[dict]:
    events = []
    with path.open(encoding="utf-8") as f:
        for n, raw in enumerate(f, 1):
            raw = raw.strip()
            if not raw:
                continue
            try:
                e = json.loads(raw)
            except json.JSONDecodeError as err:
                raise ValueError(f"{path} 第 {n} 行不是 JSON：{err}") from None
            if not isinstance(e, dict) or "type" not in e:
                raise ValueError(f"{path} 第 {n} 行缺少 type")
            events.append(e)
    if not events or events[0]["type"] != "start":
        raise ValueError(f"{path} 不是网关的记录文件（第一行应为 start）")
    return events


def timeline(events: list[dict], describe: Callable[[str, dict, dict], str]) -> list[str]:
    out = []
    for e in events:
        t = f"{e.get('t', 0):7.1f}s"
        kind = e["type"]
        if kind == "start":
            out.append(f"{t}  开始记录 {e.get('wall_time', '')}  小车 {e.get('car', '?')}"
                       + (f"  场景 {e['world']}" if e.get("world") else ""))
        elif kind == "user":
            out.append(f"{t}  用户：{e.get('text', '')}")
        elif kind == "reply":
            out.append(f"{t}  回复：{e.get('text', '')}")
        elif kind == "tool":
            out.append(f"{t}    · {describe(e.get('name', ''), e.get('args', {}), e.get('result', {}))}")
        elif kind == "error":
            out.append(f"{t}  出错：{e.get('error', '')}")
        elif kind == "reset":
            out.append(f"{t}  清空对话")
        elif kind == "end":
            out.append(f"{t}  结束")
    return out


def trajectory(events: list[dict], key: str = "pose") -> list[tuple[float, float]]:
    """每次工具调用后的位置。key=pose 用网关推算/里程计，key=truth 用模拟器真实位置。"""
    pts = [(0.0, 0.0)] if key == "pose" else []
    for e in events:
        p = e.get(key)
        # 模拟器的记录在 start 里也有起始真实位置
        if isinstance(p, dict) and (e["type"] == "tool" or (e["type"] == "start" and key == "truth")):
            pts.append((float(p["x"]), float(p["y"])))
    return pts


def render_svg(events: list[dict], walls: list[tuple[float, float, float, float]] | None = None,
               line: list[tuple[float, float]] | None = None) -> str:
    """俯视轨迹图：蓝线=网关推算的位置，橙线=模拟器真实位置（有的话），灰线=墙和家具，黑线=地上的线。"""
    est, truth = trajectory(events), trajectory(events, "truth")
    xs = [p[0] for p in est + truth] + [c for w in walls or [] for c in (w[0], w[2])]
    ys = [p[1] for p in est + truth] + [c for w in walls or [] for c in (w[1], w[3])]
    pad = 30.0
    x0, x1, y0, y1 = min(xs) - pad, max(xs) + pad, min(ys) - pad, max(ys) + pad

    def pt(x: float, y: float) -> str:
        return f"{x - x0:.1f},{y1 - y:.1f}"        # SVG 的 y 向下，翻过来让 +y 朝上

    parts = [f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {x1 - x0:.0f} {y1 - y0:.0f}" '
             f'width="{(x1 - x0) * 2:.0f}" height="{(y1 - y0) * 2:.0f}" font-family="sans-serif" font-size="8">',
             '<rect width="100%" height="100%" fill="#faf8f4"/>']
    parts += [f'<line x1="{w[0] - x0:.1f}" y1="{y1 - w[1]:.1f}" x2="{w[2] - x0:.1f}" y2="{y1 - w[3]:.1f}" '
              'stroke="#888" stroke-width="2"/>' for w in walls or []]
    if line and len(line) > 1:
        parts.append(f'<polyline points="{" ".join(pt(*p) for p in line)}" fill="none" stroke="#222" '
                     'stroke-width="2"/>')
    if len(truth) > 1:
        parts.append(f'<polyline points="{" ".join(pt(*p) for p in truth)}" fill="none" stroke="#e08a00" '
                     'stroke-width="1.5" stroke-dasharray="4 2"/>')
    if len(est) > 1:
        parts.append(f'<polyline points="{" ".join(pt(*p) for p in est)}" fill="none" stroke="#2860d0" '
                     'stroke-width="1.5"/>')
    parts.append(f'<circle cx="{-x0:.1f}" cy="{y1:.1f}" r="3" fill="#2a2"/>')
    n = tools = 0
    for e in events:
        if e["type"] == "tool":
            tools += 1
        elif e["type"] == "user":
            n += 1
            x, y = est[min(len(est) - 1, tools)]
            parts.append(f'<text x="{x - x0 + 4:.1f}" y="{y1 - y - 4:.1f}" fill="#333">'
                         f'{n}. {escape(str(e.get("text", ""))[:24])}</text>')
    parts.append("</svg>")
    return "\n".join(parts) + "\n"


# ---------------------------------------------------------------------------
# 重放
# ---------------------------------------------------------------------------

@dataclass
class RerunReport:
    steps: int = 0
    same: int = 0
    diffs: list[str] = field(default_factory=list)
    end_recorded: tuple[float, float] | None = None
    end_rerun: tuple[float, float] | None = None

    @property
    def drift_cm(self) -> float | None:
        if self.end_recorded is None or self.end_rerun is None:
            return None
        return math.dist(self.end_recorded, self.end_rerun)

    def lines(self) -> list[str]:
        out = [f"重放 {self.steps} 次工具调用，结果一致 {self.same} 次"]
        out += [f"  不一致：{d}" for d in self.diffs]
        if self.drift_cm is not None:
            out.append(f"最终位置：记录 {self.end_recorded}，重放 {self.end_rerun}，相差 {self.drift_cm:.1f} cm")
        return out


def rerun(events: list[dict], toolbox: Any, pose: Callable[[], dict]) -> RerunReport:
    """把记录里的工具调用依次交给 toolbox（通常是新建的模拟器），逐条比较 ok/result。"""
    rep = RerunReport()
    last_pose = None
    for e in events:
        if e["type"] == "user":
            toolbox.new_turn()
        if e["type"] != "tool":
            continue
        rep.steps += 1
        got = json.loads(toolbox.call(e.get("name", ""), dict(e.get("args") or {})).text)
        want = e.get("result") or {}
        a = (want.get("ok"), want.get("result"))
        b = (got.get("ok"), got.get("result"))
        if a == b:
            rep.same += 1
        else:
            rep.diffs.append(f"第 {rep.steps} 步 {e.get('name')}：记录 {a}，重放 {b}")
        if isinstance(e.get("pose"), dict):
            last_pose = (float(e["pose"]["x"]), float(e["pose"]["y"]))
    if last_pose is not None:
        p = pose()
        rep.end_recorded = (round(last_pose[0], 1), round(last_pose[1], 1))
        rep.end_rerun = (round(float(p["x"]), 1), round(float(p["y"]), 1))
    return rep
