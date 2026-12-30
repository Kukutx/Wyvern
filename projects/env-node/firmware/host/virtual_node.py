#!/usr/bin/env python3
"""在电脑上运行 env-node 固件（虚拟节点），不需要开发板，用来试 MQTT 和网页、跑集成测试。

固件源码原样编译：采样、MQTT、网页、串口命令都是真的，只有 Wi-Fi、传感器、闪存是替身（shim/）。
读数是编出来的，别当成测量结果。需要 g++ 或 clang++，仅限 Linux、macOS、WSL。

    python projects/env-node/firmware/host/virtual_node.py --broker 127.0.0.1 --name kitchen --http 8081

启动后在终端里输入串口命令（status、identify …），或 !t 28.5、!sensor off、!wifi off、!quit，见 main.cpp。
"""

from __future__ import annotations

import argparse
import hashlib
import io
import os
import re
import shutil
import subprocess
import sys
import tarfile
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent
FIRMWARE = HERE.parent
CACHE = Path(os.environ.get("WYVERN_CACHE", Path.home() / ".cache" / "wyvern"))

# 和 platformio.ini 的 lib_deps 同一个主版本；固定内容，换版本时两行一起改
PUBSUB_VERSION = "2.8"
PUBSUB_URL = f"https://codeload.github.com/knolleary/pubsubclient/tar.gz/refs/tags/v{PUBSUB_VERSION}"
PUBSUB_FILES = {
    "PubSubClient.h": "376ddb9ecda5816dfeff344f8742253d487adc16272455ebe2dfa4c071cdd348",
    "PubSubClient.cpp": "c5ab036263d514791b1955fe44aacca103b2eea4ca07cd539bff25dd88cc4ede",
}


def fetch_pubsubclient() -> Path:
    """下载 PubSubClient 的两个源文件到缓存目录，按 SHA-256 核对。"""
    dest = CACHE / f"pubsubclient-{PUBSUB_VERSION}"
    if not all((dest / name).exists() for name in PUBSUB_FILES):
        with urllib.request.urlopen(PUBSUB_URL, timeout=60) as resp:  # 固定的 https 地址
            data = resp.read()
        dest.mkdir(parents=True, exist_ok=True)
        with tarfile.open(fileobj=io.BytesIO(data), mode="r:gz") as tar:
            for name in PUBSUB_FILES:
                source = tar.extractfile(f"pubsubclient-{PUBSUB_VERSION}/src/{name}")
                if source is None:
                    raise SystemExit(f"PubSubClient 压缩包里没有 {name}")
                (dest / name).write_bytes(source.read())
    for name, expected in PUBSUB_FILES.items():
        if hashlib.sha256((dest / name).read_bytes()).hexdigest() != expected:
            raise SystemExit(f"{dest / name} 和固定的校验值不符，删掉这个目录后重试")
    return dest


def build(out: Path, sanitize: bool = False) -> Path:
    cxx = os.environ.get("CXX") or shutil.which("g++") or shutil.which("clang++")
    if not cxx:
        raise SystemExit("找不到 g++ 或 clang++")
    pubsub = fetch_pubsubclient()
    out.parent.mkdir(parents=True, exist_ok=True)
    fresh = out.with_name(f"{out.name}.{os.getpid()}")
    flags = ["-fsanitize=address,undefined", "-fno-sanitize-recover=all"] if sanitize else []
    subprocess.run(  # noqa: S603 固定的编译命令
        [cxx, "-std=gnu++17", "-Wall", "-Wextra", "-O1", "-g", *flags,
         "-I", str(HERE / "shim"), "-I", str(FIRMWARE / "EnvNode"), "-isystem", str(pubsub),
         "-x", "c++", str(HERE / "main.cpp"), str(pubsub / "PubSubClient.cpp"), "-pthread", "-o", str(fresh)],
        check=True,
    )
    # 换上去而不是写进去：另一个节点可能正在运行旧的，或同时在编译
    fresh.replace(out)
    return out


def mac(text: str) -> str:
    """12 位十六进制，写成 24:6F:28:A1:B2:C3 也认；别的报错，免得几个节点悄悄用了同一个 ID。"""
    digits = re.sub(r"[:-]", "", text).lower()
    if not re.fullmatch(r"[0-9a-f]{12}", digits):
        raise argparse.ArgumentTypeError(f"不是 MAC 地址：{text}")
    return digits


def main() -> int:
    ap = argparse.ArgumentParser(description="在电脑上运行 env-node 固件")
    ap.add_argument("--broker", default="127.0.0.1", help="MQTT 服务器地址")
    ap.add_argument("--port", type=int, default=1883)
    ap.add_argument("--user", default="", help="MQTT 用户名；密码放环境变量 NODE_MQTT_PASS")
    ap.add_argument("--name", default="env-node", help="节点名")
    ap.add_argument("--mac", type=mac, default="246f28a1b2c3", help="12 位十六进制；同时运行几个节点时要各不相同")
    ap.add_argument("--http", type=int, default=0, help="网页端口（只在本机），0 为不开")
    ap.add_argument("--speed", type=float, default=1, help="时间走得快多少倍")
    ap.add_argument("--temperature", type=float, default=21.5)
    ap.add_argument("--humidity", type=float, default=48)
    a = ap.parse_args()
    node = build(CACHE / "env-node-host")
    env = {**os.environ, "NODE_MQTT_HOST": a.broker, "NODE_MQTT_PORT": str(a.port), "NODE_MQTT_USER": a.user,
           "NODE_NAME": a.name, "NODE_MAC": a.mac, "NODE_HTTP_PORT": str(a.http), "NODE_SPEED": str(a.speed),
           "NODE_TEMPERATURE": str(a.temperature), "NODE_HUMIDITY": str(a.humidity)}
    try:
        return subprocess.run([str(node)], env=env, check=False).returncode  # noqa: S603
    except KeyboardInterrupt:
        return 0


if __name__ == "__main__":
    sys.exit(main())
