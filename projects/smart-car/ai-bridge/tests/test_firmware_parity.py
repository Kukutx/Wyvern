"""固件是唯一真源：模拟器用到的固件逻辑和常量必须与固件源码一致。

- 用 g++ 编译固件所用的共享库 libraries/Wyvern（wyvern_diff_drive.h、wyvern_line_follow.h），
  对一大批输入逐项比对 firmware_logic.py 的结果；
- 解析固件的 config.h，比对模拟器常量和 CarInfo.DEFAULT_LIMITS。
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
SKETCH = PROJECT / "firmware" / "SmartCar"
LIB_SRC = REPO / "libraries" / "Wyvern" / "src"         # 固件通过 platformio.ini 的 lib_deps 引用


def config_defines() -> dict[str, str]:
    text = (SKETCH / "config.h").read_text(encoding="utf-8")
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
             "line_max_ms": "LINE_MAX_MS", "servo_max_deg": "SERVO_MAX_DEG", "sonar_max_cm": "SONAR_MAX_CM"}
    for key, define in names.items():
        assert num(d[define]) == CarInfo.DEFAULT_LIMITS[key], f"{define} 与 CarInfo.DEFAULT_LIMITS[{key!r}] 不一致"
    # infoJson() 要报 config.h 里的值，不能写死数字
    ino = (SKETCH / "SmartCar.ino").read_text(encoding="utf-8")
    for define in names.values():
        assert define in ino, f"infoJson() 没有使用 {define}"


HARNESS = r"""
#include <cstdio>
#include <cstring>
#include <wyvern_diff_drive.h>
#include <wyvern_line_follow.h>
int main() {
  char op[8];
  while (std::scanf("%7s", op) == 1) {
    if (!std::strcmp(op, "mix")) {
      int x, y, s, dz, mx, mn;
      if (std::scanf("%d %d %d %d %d %d", &x, &y, &s, &dz, &mx, &mn) != 6) return 1;
      wyvern::Wheels w = wyvern::arcadeMix(x, y, s, wyvern::DriveLimits{dz, mx, mn});
      std::printf("%d %d\n", w.left, w.right);
    } else if (!std::strcmp(op, "blk")) {
      int l, r, b;
      if (std::scanf("%d %d %d", &l, &r, &b) != 3) return 1;
      wyvern::Wheels w = wyvern::blockForward(wyvern::Wheels{l, r}, b != 0);
      std::printf("%d %d\n", w.left, w.right);
    } else if (!std::strcmp(op, "line")) {
      int l, c, r, last;
      if (std::scanf("%d %d %d %d", &l, &c, &r, &last) != 4) return 1;
      wyvern::LineDecision d = wyvern::lineSteer(l, c, r, (int8_t)last);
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
    # 与固件相同按 C++11 编译
    cmd = [gxx, "-std=c++11", "-O1", "-Wall", "-Wextra", "-Werror", f"-I{LIB_SRC}", str(src), "-o", str(exe)]
    built = subprocess.run(cmd, capture_output=True, text=True, check=False)  # noqa: S603 命令由测试自己拼出，不含外部输入
    if built.returncode:
        pytest.fail(f"编译固件逻辑失败：\n{built.stderr}")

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
