"""集成测试：固件原样编译到电脑上，连真的 Mosquitto，检查 MQTT 的整条链路。

    pip install "pytest>=9.2,<10"；系统里装 mosquitto 和 mosquitto-clients
    python -m pytest projects/env-node/firmware/host -v
"""

from __future__ import annotations

import json
import os
import re
import shutil
import socket
import subprocess
import sys
import threading
import time
import urllib.request
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))

import virtual_node

NODE = "kitchen-a1b2c3"
SPEED = 20  # 60 秒一次的发布变成 3 秒一次

needs = [t for t in ("mosquitto", "mosquitto_sub", "mosquitto_pub") if not shutil.which(t)]
if needs and os.environ.get("CI"):
    raise RuntimeError(f"CI 里缺少 {needs}")  # CI 里不许悄悄跳过
pytestmark = pytest.mark.skipif(bool(needs), reason=f"缺少 {needs}")


def free_port() -> int:
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def until(what, seconds: float = 10):
    """等到 what() 给出真值；超时就失败。"""
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        if found := what():
            return found
        time.sleep(0.05)
    raise AssertionError("等不到")


class Process:
    """一个子进程和它输出的每一行。"""

    def __init__(self, args: list[str], env: dict[str, str] | None = None):
        self.lines: list[str] = []
        self.p = subprocess.Popen(args, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,  # noqa: S603
                                  text=True, encoding="utf-8", env={**os.environ, **(env or {})})
        self.reader = threading.Thread(target=self._read, daemon=True)
        self.reader.start()

    def _read(self) -> None:
        for line in self.p.stdout:
            self.lines.append(line.rstrip("\n"))

    def say(self, line: str) -> None:
        self.p.stdin.write(line + "\n")
        self.p.stdin.flush()

    def find(self, pattern: str, start: int = 0):
        return next((m for line in self.lines[start:] if (m := re.search(pattern, line))), None)

    def stop(self) -> None:
        self.p.kill()
        self.p.wait()


class Broker:
    def __init__(self, folder: Path):
        self.port = free_port()
        self.conf = folder / "mosquitto.conf"
        self.conf.write_text(f"listener {self.port} 127.0.0.1\nallow_anonymous true\n", encoding="utf-8")
        self.start()

    def start(self) -> None:
        self.process = Process(["mosquitto", "-c", str(self.conf)])
        until(lambda: self._answers())

    def _answers(self) -> bool:
        with socket.socket() as s:
            return s.connect_ex(("127.0.0.1", self.port)) == 0

    def publish(self, topic: str, payload: str) -> None:
        args = ["mosquitto_pub", "-p", str(self.port), "-q", "1", "-t", topic, "-m", payload]
        subprocess.run(args, check=True)  # noqa: S603


class Watch:
    """订阅所有主题；latest 是每个主题最近一条。"""

    def __init__(self, port: int):
        self.process = Process(["mosquitto_sub", "-p", str(port), "-v", "-t", "#"])

    def all(self, topic: str) -> list[str]:
        return [line[len(topic) + 1:] for line in list(self.process.lines) if line.startswith(topic + " ")]

    def latest(self, topic: str) -> str | None:
        found = self.all(topic)
        return found[-1] if found else None


@pytest.fixture(scope="module")
def binary(tmp_path_factory):
    return virtual_node.build(tmp_path_factory.mktemp("build") / "node", sanitize=True)


@pytest.fixture
def broker(tmp_path):
    b = Broker(tmp_path)
    yield b
    b.process.stop()


@pytest.fixture
def watch(broker):
    w = Watch(broker.port)
    yield w
    w.process.stop()


@pytest.fixture
def node(binary, broker, watch):
    http = free_port()
    p = Process([str(binary)], {"NODE_MQTT_PORT": str(broker.port), "NODE_NAME": "Kitchen", "NODE_SPEED": str(SPEED),
                                "NODE_HTTP_PORT": str(http)})
    p.http = http
    until(lambda: watch.latest(f"wyvern/{NODE}/status") == "online")
    yield p
    p.stop()
    assert not p.find("Sanitizer|runtime error"), "\n".join(p.lines)


def state(watch: Watch) -> dict:
    return json.loads(watch.latest(f"wyvern/{NODE}/state") or "{}")


def led(node: Process) -> float:
    start = len(node.lines)
    node.say("!led")
    return float(until(lambda: node.find(r"\[host\] led ([\d.]+)", start)).group(1))


def test_reports_readings_and_describes_itself(node, watch):
    node.say("!t 23.4")
    node.say("!h 61.2")
    seen = until(lambda: (s := state(watch)).get("t") == 23.4 and s)
    assert seen["node"] == NODE
    assert seen["ok"] is True
    assert seen["h"] == 61.2
    assert seen["dew"] == pytest.approx(15.5, abs=0.2)

    for key in ("t", "h", "p", "dew", "rssi"):
        config = json.loads(watch.latest(f"homeassistant/sensor/{NODE}/{key}/config"))
        # 发现配置说的主题和字段，状态消息里确实有
        assert config["state_topic"] == f"wyvern/{NODE}/state"
        assert config["value_template"] == f"{{{{ value_json.{key} }}}}"
        assert key in seen
        assert config["availability_topic"] == f"wyvern/{NODE}/status"
        assert config["device"]["identifiers"] == [NODE]
        assert config["device"]["name"] == "Kitchen"
    button = json.loads(watch.latest(f"homeassistant/button/{NODE}/identify/config"))
    assert button["device"]["identifiers"] == [NODE]
    assert button["device_class"] == "identify"


def test_configs_and_state_are_retained(node, broker, watch):
    until(lambda: state(watch).get("ok"))
    late = Watch(broker.port)
    try:
        until(lambda: late.latest(f"homeassistant/button/{NODE}/identify/config"))
        until(lambda: late.latest(f"wyvern/{NODE}/state"))
        assert late.latest(f"wyvern/{NODE}/status") == "online"
    finally:
        late.process.stop()


def test_identify_lights_the_led_and_ends(node, broker, watch):
    button = json.loads(until(lambda: watch.latest(f"homeassistant/button/{NODE}/identify/config")))
    until(lambda: state(watch).get("ok"))
    # 内容不对的不理会
    for wrong in ("press", "PRESS ", "PRES", "x" * 900):
        broker.publish(button["command_topic"], wrong)
    time.sleep(0.3)
    assert not node.find("收到 identify")
    assert led(node) < 0.4

    broker.publish(button["command_topic"], button["payload_press"])
    until(lambda: node.find("收到 identify"))
    until(lambda: led(node) > 0.6)
    until(lambda: led(node) < 0.4)  # 30 秒后自己结束（测试里 1.5 秒）


def test_sensor_fault_is_reported_at_once_with_no_readings(node, watch):
    until(lambda: state(watch).get("ok"))
    node.say("!sensor off")
    fault = until(lambda: (s := state(watch)).get("ok") is False and s)
    assert [fault[k] for k in ("t", "h", "p", "dew")] == [None] * 4
    node.say("!sensor on")
    until(lambda: state(watch).get("ok") is True)


def test_power_loss_shows_as_offline(node, watch):
    node.say("!quit")
    until(lambda: watch.latest(f"wyvern/{NODE}/status") == "offline")


def test_comes_back_after_the_broker_restarts(node, broker):
    broker.process.stop()
    until(lambda: node.find("连接断开"))
    broker.start()
    again = Watch(broker.port)
    try:
        until(lambda: again.latest(f"wyvern/{NODE}/status") == "online", 30)
        # 重新订阅了指令
        start = len(node.lines)
        broker.publish(f"wyvern/{NODE}/identify", "PRESS")
        until(lambda: node.find("收到 identify", start))
    finally:
        again.process.stop()


def test_web_and_serial_say_the_same(node, watch):
    node.say("!t 19.5")
    until(lambda: state(watch).get("t") == 19.5)
    with urllib.request.urlopen(f"http://127.0.0.1:{node.http}/api/now", timeout=5) as r:
        assert json.load(r)["t"] == 19.5
    start = len(node.lines)
    node.say("identify")
    until(lambda: node.find("状态灯长亮短灭半分钟", start))
    with urllib.request.urlopen(f"http://127.0.0.1:{node.http}/metrics", timeout=5) as r:
        assert f'wyvern_temperature_celsius{{node="{NODE}"}} 19.50' in r.read().decode()
