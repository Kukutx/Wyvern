"""命令行入口：用内置模拟器和假模型把各个子命令跑一遍，并检查配置错误时的提示。"""

import json

import pytest

from wyvern_ai import __main__ as cli
from wyvern_ai import runtime


class FakeProvider:
    name = "fake"
    model = "fake-1"

    def __init__(self, toolbox):
        self.toolbox = toolbox
        self.resets = 0

    def chat(self, text):
        self.toolbox.new_turn()
        self.toolbox.call("move", {"distance_cm": 10, "speed": 60})
        return f"收到：{text}"

    def reset(self):
        self.resets += 1


@pytest.fixture(autouse=True)
def isolated(tmp_path, monkeypatch):
    """标定文件写到临时目录；模型换成假的，不需要 SDK 和密钥。"""
    monkeypatch.setenv("WYVERN_CALIBRATION", str(tmp_path / "calibration.json"))
    monkeypatch.delenv("WYVERN_CAR_URL", raising=False)
    monkeypatch.setattr(runtime, "make_provider", lambda settings, toolbox: FakeProvider(toolbox))
    return tmp_path


def test_status_sim(capsys):
    cli.main(["status", "--car", "sim"])
    out = capsys.readouterr().out
    assert "固件" in out and "码盘" in out and "前方距离" in out and "电池" in out


def test_say_runs_tools_and_prints_pose(capsys):
    cli.main(["say", "--car", "sim", "前进一点"])
    out = capsys.readouterr().out
    assert "直行 10 cm" in out and "收到：前进一点" in out and "[模拟器] 位置" in out


def test_chat_reset_and_exit(capsys, monkeypatch):
    lines = iter(["前进", "/reset", ""])
    monkeypatch.setattr("builtins.input", lambda prompt="": next(lines))
    cli.main(["chat", "--car", "sim"])
    out = capsys.readouterr().out
    assert "fake-1" in out and "收到：前进" in out and "已清空对话" in out


def test_look_saves_image(isolated, capsys):
    out_file = isolated / "shot.png"
    cli.main(["look", "--car", "sim", "--out", str(out_file)])
    assert out_file.read_bytes().startswith(b"\x89PNG")
    assert "已保存" in capsys.readouterr().out


def test_look_without_camera_exits():
    with pytest.raises(SystemExit, match="没有摄像头"):
        cli.main(["look", "--car", "sim", "--camera", "none"])


def test_calibrate_validates_input_and_saves(isolated, monkeypatch, capsys):
    answers = iter(["", "abc", "0", "40", "", "-5", "180"])
    monkeypatch.setattr("builtins.input", lambda prompt="": next(answers))
    cli.main(["calibrate", "--car", "sim", "--seconds", "0.5"])
    out = capsys.readouterr().out
    assert "请输入数字" in out and "之间的数" in out
    saved = json.loads((isolated / "calibration.json").read_text(encoding="utf-8"))
    assert saved == {"speed": 60, "cm_per_s": 80.0, "deg_per_s": 360.0}


@pytest.mark.parametrize("seconds", ["0", "-1", "60", "abc"])
def test_calibrate_rejects_bad_seconds(seconds, capsys):
    with pytest.raises(SystemExit):
        cli.main(["calibrate", "--car", "sim", "--seconds", seconds])
    assert "--seconds" in capsys.readouterr().err


def test_bad_car_url_gives_one_line_error():
    with pytest.raises(SystemExit, match="http://"):
        cli.main(["status", "--car", "wyvern-car.local"])


def test_corrupt_calibration_gives_one_line_error(isolated):
    (isolated / "calibration.json").write_text('{"cm_per_s": 0}', encoding="utf-8")
    with pytest.raises(SystemExit, match="wyvern-ai calibrate"):
        cli.main(["status", "--car", "sim"])


def test_unreachable_car_reports_and_exits():
    with pytest.raises(SystemExit, match="小车通信失败"):
        cli.main(["status", "--car", "http://127.0.0.1:9"])


def test_runtime_ai_requires_provider():
    rt = runtime.build(runtime.Settings(car="sim"), with_provider=False)
    with pytest.raises(RuntimeError, match="with_provider"):
        _ = rt.ai
