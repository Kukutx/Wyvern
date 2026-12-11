"""记录与回放。"""

import json
import xml.etree.ElementTree as ET

import pytest

from wyvern_ai import telemetry
from wyvern_ai.__main__ import main
from wyvern_ai.car import FakeClock
from wyvern_ai.runtime import Settings, build, describe_event, sim_toolbox
from wyvern_ai.tools import ToolEvent


class ScriptedProvider:
    """按固定剧本调用工具的假模型。"""

    name = "scripted"
    model = "fake"

    def __init__(self, toolbox, script):
        self.toolbox = toolbox
        self.script = script

    def chat(self, text):
        self.toolbox.new_turn()
        for tool, args in self.script.get(text, []):
            self.toolbox.call(tool, args)
        if text == "boom":
            raise RuntimeError("模型挂了")
        return f"好的：{text}"

    def reset(self):
        pass


SCRIPT = {
    "走个 L": [("move", {"distance_cm": 40, "speed": 60}), ("turn", {"degrees": 90, "speed": 60}),
              ("move", {"distance_cm": 30, "speed": 60})],
    "去蓝球那儿": [("approach_object", {"color": "blue", "stop_cm": 30, "speed": 60})],
}


def test_record_and_replay(tmp_path):
    rt = build(Settings(car="sim", world="living-room", record=str(tmp_path) + "/", map="none"),
               with_provider=False, clock=FakeClock())
    path = rt.settings.record
    assert path.endswith(".jsonl") and str(tmp_path) in path
    from wyvern_ai.telemetry import Recorder, RecordingProvider

    recorder = next(c.cell_contents for c in rt.toolbox.on_event.__closure__ if isinstance(c.cell_contents, Recorder))
    ai = RecordingProvider(ScriptedProvider(rt.toolbox, SCRIPT), recorder)
    assert ai.chat("走个 L") == "好的：走个 L"
    assert ai.chat("去蓝球那儿").startswith("好的")
    with pytest.raises(RuntimeError):
        ai.chat("boom")
    ai.reset()
    assert ai.name == "scripted" and ai.model == "fake"
    recorder.close()

    events = telemetry.load(__import__("pathlib").Path(path))
    kinds = [e["type"] for e in events]
    assert kinds[0] == "start" and kinds[-1] == "end"
    assert kinds.count("user") == 3 and kinds.count("reply") == 2 and "error" in kinds and "reset" in kinds
    tools = [e for e in events if e["type"] == "tool"]
    assert [t["name"] for t in tools] == ["move", "turn", "move", "approach_object"]
    assert tools[1]["pose"]["h"] == pytest.approx(90, abs=1) and "truth" in tools[1]
    assert events[0]["world"] == "living-room"

    lines = telemetry.timeline(events, lambda n, a, r: describe_event(ToolEvent(n, a, r)))
    assert any("用户：走个 L" in x for x in lines) and any("直行 40" in x for x in lines)

    svg = telemetry.render_svg(events, [(0, 0, 10, 10)], [(0, 0), (5, 5)])
    root = ET.fromstring(svg)  # noqa: S314 - 解析的是本测试刚生成的 SVG，不是外部输入
    assert root.tag.endswith("svg") and len(root) > 4

    car, box = sim_toolbox("living-room", FakeClock())
    rep = telemetry.rerun(events, box, car.pose)
    assert rep.steps == 4 and rep.same == 4 and not rep.diffs
    assert rep.drift_cm is not None and rep.drift_cm < 5
    assert "一致 4 次" in rep.lines()[0]


def test_rerun_reports_differences():
    events = [{"t": 0, "type": "start"}, {"t": 1, "type": "user", "text": "x"},
              {"t": 2, "type": "tool", "name": "move", "args": {"distance_cm": 500}, "result": {"ok": True,
                                                                                                "result": "done"}}]
    car, box = sim_toolbox("room", FakeClock())
    rep = telemetry.rerun(events, box, car.pose)
    assert rep.steps == 1 and rep.same == 0 and "记录" in rep.diffs[0]


@pytest.mark.parametrize(("content", "msg"), [("", "start"), ("{bad", "JSON"), ('{"t": 0}', "type"),
                                          ('{"t": 0, "type": "user"}', "start")])
def test_load_rejects_bad_files(tmp_path, content, msg):
    f = tmp_path / "x.jsonl"
    f.write_text(content, encoding="utf-8")
    with pytest.raises(ValueError, match=msg):
        telemetry.load(f)


def test_default_path(tmp_path):
    assert telemetry.default_path(str(tmp_path / "a.jsonl")) == tmp_path / "a.jsonl"
    p = telemetry.default_path(str(tmp_path / "logs") + "/")
    assert p.parent == tmp_path / "logs" and p.name.startswith("wyvern-")


def test_cli_replay(tmp_path, capsys):
    f = tmp_path / "s.jsonl"
    rec = telemetry.Recorder(f, {"car": "sim", "world": "room", "truth": {"x": 0, "y": 0, "heading": 0}})
    rec.write("user", text="前进")
    rec.write("tool", name="move", args={"distance_cm": 30, "speed": 60}, result={"ok": True, "result": "done"},
              pose={"x": 0, "y": 30, "h": 0}, truth={"x": 0, "y": 30, "heading": 0})
    rec.write("reply", text="走完了")
    rec.close()
    svg = tmp_path / "t.svg"
    main(["replay", str(f), "--svg", str(svg), "--rerun"])
    out = capsys.readouterr().out
    assert "用户：前进" in out and "直行 30 cm" in out and "一致 1 次" in out and "相差 0.0 cm" in out
    ET.parse(svg)  # noqa: S314 - 同上，命令行刚写出的文件


def test_cli_replay_missing_file(tmp_path):
    with pytest.raises(SystemExit, match="读不了"):
        main(["replay", str(tmp_path / "nope.jsonl")])


def test_cli_worlds(capsys):
    main(["worlds"])
    assert "living-room" in capsys.readouterr().out
    main(["worlds", "--export", "maze"])
    assert json.loads(capsys.readouterr().out)["name"] == "maze"
    with pytest.raises(SystemExit):
        main(["worlds", "--export", "nope"])


def test_cli_map(tmp_path, capsys, monkeypatch):
    import wyvern_ai.__main__ as cli

    real_build = cli.build
    monkeypatch.setattr(cli, "build", lambda *a, **k: real_build(*a, **k, clock=FakeClock()))
    out = tmp_path / "m.png"
    main(["map", "--car", "sim", "--world", "maze", "--explore", "20", "--out", str(out), "--map", "none"])
    text = capsys.readouterr().out
    assert "探索结束" in text and "已探明空地" in text and out.read_bytes()[:4] == b"\x89PNG"
