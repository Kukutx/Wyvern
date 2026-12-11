"""固件是唯一真源：模拟器用到的固件逻辑和常量必须与固件源码一致。

- 用 g++ 编译固件的 drive.h / line.h，对一大批输入逐项比对 firmware_logic.py 的结果；
- 解析 config.h，比对模拟器常量和 CarInfo.DEFAULT_LIMITS。
改了固件忘了改网关（或反过来）时，这里会失败。没有 g++ 时只跳过编译比对那部分。
"""

from __future__ import annotations

import itertools
import re
import shutil
import subprocess
from pathlib import Path

import pytest

from wyvern_ai import firmware_logic as fw
from wyvern_ai import sim
from wyvern_ai.car import CLIENT_HEADER, CarInfo

PROJECT = Path(__file__).resolve().parents[2]          # projects/smart-car
REPO = PROJECT.parents[1]


def find_header(name: str) -> Path:
    """固件头文件可能在草图目录，也可能被抽到仓库的共享库里。"""
    candidates = [PROJECT / "firmware" / "SmartCar" / name]
    candidates += sorted((REPO / "libraries").glob(f"*/src/{name}")) + sorted((REPO / "libraries").glob(f"*/{name}"))
    for c in candidates:
        if c.exists():
            return c
    pytest.fail(f"找不到固件头文件 {name}（查过 {[str(c) for c in candidates]}）")


def config_defines() -> dict[str, str]:
    text = find_header("config.h").read_text(encoding="utf-8")
    out = {}
    for m in re.finditer(r"^\s*#define\s+(\w+)\s+([^\s/]+)", text, re.M):
        out.setdefault(m.group(1), m.group(2))
    return out


def num(v: str) -> float:
    return float(v.rstrip("fFuUlL"))


def test_sim_constants_match_config_h():
    d = config_defines()
    pairs = {
        "MAX_DUTY": sim.MAX_DUTY, "MIN_DUTY": sim.MIN_DUTY, "JOY_DEADZONE": sim.JOY_DEADZONE,
        "LINE_LOST_MS": sim.LINE_LOST_MS, "BAT_LOW_V": sim.BAT_LOW_V, "BAT_CRITICAL_V": sim.BAT_CRITICAL_V,
        "SERVO_SETTLE_MS": sim.SERVO_SETTLE_MS, "WHEEL_DIAMETER_MM": sim.WHEEL_DIAMETER_MM,
        "TRACK_WIDTH_MM": sim.TRACK_WIDTH_MM, "ENC_TICKS_PER_REV": sim.ENC_TICKS_PER_REV,
    }
    for key, value in pairs.items():
        assert num(d[key]) == value, f"config.h {key}={d[key]}，sim.py 是 {value}"
    assert d["CLIENT_HEADER"].strip('"') == CLIENT_HEADER


def test_default_limits_match_config_h():
    d = config_defines()
    names = {"api_max_ms": "API_MAX_MS", "failsafe_ms": "FAILSAFE_MS", "obstacle_cm": "OBSTACLE_CM",
             "goal_lease_ms": "GOAL_LEASE_MS", "goal_max_cm": "GOAL_MAX_CM", "goal_max_deg": "GOAL_MAX_DEG",
             "line_max_ms": "LINE_MAX_MS", "servo_max_deg": "SERVO_MAX_DEG"}
    for key, define in names.items():
        assert num(d[define]) == CarInfo.DEFAULT_LIMITS[key], f"{define} 与 CarInfo.DEFAULT_LIMITS[{key!r}] 不一致"
    # infoJson() 把 sonar_max_cm 写死为 400
    ino = (PROJECT / "firmware" / "SmartCar" / "SmartCar.ino").read_text(encoding="utf-8")
    assert f"sonar_max_cm\\\":{CarInfo.DEFAULT_LIMITS['sonar_max_cm']}" in ino


HARNESS = r"""
#include <cstdio>
#include <cstring>
#include "drive.h"
#include "line.h"
int main() {
  char op[8];
  while (std::scanf("%7s", op) == 1) {
    if (!std::strcmp(op, "mix")) {
      int x, y, s, dz, mx, mn;
      std::scanf("%d %d %d %d %d %d", &x, &y, &s, &dz, &mx, &mn);
      Wheels w = drive::mix(x, y, s, dz, mx, mn);
      std::printf("%d %d\n", w.left, w.right);
    } else if (!std::strcmp(op, "blk")) {
      int l, r, b;
      std::scanf("%d %d %d", &l, &r, &b);
      Wheels w = drive::blockForward(Wheels{l, r}, b != 0);
      std::printf("%d %d\n", w.left, w.right);
    } else if (!std::strcmp(op, "line")) {
      int l, c, r, last;
      std::scanf("%d %d %d %d", &l, &c, &r, &last);
      LineDecision d = lineSteer(l, c, r, (int8_t)last);
      std::printf("%d %d %d %d\n", d.x, d.y, (int)d.lastSide, d.lost ? 1 : 0);
    }
  }
  return 0;
}
"""


@pytest.fixture(scope="module")
def harness(tmp_path_factory):
    gxx = shutil.which("g++")
    if not gxx:
        pytest.skip("没有 g++，跳过固件逻辑比对")
    d = tmp_path_factory.mktemp("parity")
    src = d / "harness.cpp"
    src.write_text(HARNESS, encoding="utf-8")
    exe = d / "harness"
    includes = {find_header("drive.h").parent, find_header("line.h").parent}
    cmd = [gxx, "-std=c++17", "-O1", *[f"-I{p}" for p in includes], str(src), "-o", str(exe)]
    subprocess.run(cmd, check=True, capture_output=True)  # noqa: S603 命令由测试自己拼出，不含外部输入

    def run(lines: list[str]) -> list[str]:
        out = subprocess.run(  # noqa: S603 运行刚编译的测试程序
            [str(exe)], input="\n".join(lines) + "\n", capture_output=True, text=True, check=True
        )
        return out.stdout.split("\n")[: len(lines)]

    return run


def test_mix_matches_firmware(harness):
    axis = [-100, -99, -73, -50, -9, -8, -7, -1, 0, 1, 7, 8, 9, 33, 50, 64, 99, 100, 150, -150]
    cases = [(x, y, s, dz, mx, mn)
             for x, y in itertools.product(axis, axis)
             for s, dz, mx, mn in [(60, 8, 200, 60), (100, 8, 200, 60), (37, 0, 200, 60), (5, 8, 200, 60),
                                   (0, 8, 200, 60), (80, 12, 255, 90), (50, 8, 100, 120)]]
    got = harness([f"mix {' '.join(map(str, c))}" for c in cases])
    for c, line in zip(cases, got, strict=True):
        assert tuple(map(int, line.split())) == fw.mix(*c), f"mix{c}"


def test_block_forward_matches_firmware(harness):
    vals = [-200, -61, 0, 61, 200]
    cases = list(itertools.product(vals, vals, (0, 1)))
    got = harness([f"blk {lw} {rw} {b}" for lw, rw, b in cases])
    for (lw, rw, b), line in zip(cases, got, strict=True):
        assert tuple(map(int, line.split())) == fw.block_forward(lw, rw, bool(b)), f"blockForward{(lw, rw, b)}"


def test_line_steer_matches_firmware(harness):
    cases = list(itertools.product((0, 1), (0, 1), (0, 1), (-1, 0, 1)))
    got = harness([f"line {' '.join(map(str, c))}" for c in cases])
    for (lt, ct, rt, last), line in zip(cases, got, strict=True):
        x, y, side, lost = map(int, line.split())
        expected = fw.line_steer(bool(lt), bool(ct), bool(rt), last)
        assert (x, y, side, bool(lost)) == expected, f"lineSteer{(lt, ct, rt, last)}"
