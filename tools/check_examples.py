#!/usr/bin/env python3
"""在电脑上用模拟层编译共享库的全部示例：只做语法和类型检查，不链接、不运行。

每个示例在库的 platformio.ini 里每个 native 环境（各模拟平台，和单元测试同一份配置）上各编一遍，
按 Arduino 的 gnu++11 编译，警告当错误（环境里的 -W 选项再加 -Wconversion -Werror）。
几秒钟就能发现平台接口的类型错误（ArduinoCore-API 的 PinStatus 枚举、各核心不同的引脚类型）、
和 AVR 宏（bit、round、min……）重名、调用处的 float → double 提升等问题；真板编译仍由 libraries
工作流的 examples 任务负责。

用法：
  python tools/check_examples.py                          # libraries/ 下所有带模拟层的库，用 g++
  python tools/check_examples.py libraries/Wyvern --cxx clang++
"""

from __future__ import annotations

import argparse
import os
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(Path(__file__).resolve().parent))

from native_test import native_envs, native_flags, read_ini  # noqa: E402  依赖上一行的 sys.path

EXTRA = ["-std=gnu++11", "-Wconversion", "-Werror"]


def libraries(paths: list[str]) -> list[Path]:
    if paths:
        return [Path(p).resolve() for p in paths]
    return sorted(
        p
        for p in (ROOT / "libraries").iterdir()
        if (p / "test" / "mock" / "Arduino.h").is_file() and (p / "examples").is_dir()
    )


def commands(lib: Path, cxx: str) -> list[tuple[str, Path, list[str]]]:
    """(环境名, 示例, 编译命令)：每个 native 环境 × 每个示例。"""
    out = []
    sketches = sorted(lib.glob("examples/*/*.ino"))
    for env in native_envs(read_ini(lib)):
        includes, other = native_flags(lib, env)
        flags = [f for f in other if not f.startswith("-std=")] + EXTRA
        inc = [f"-I{d}" for d in includes]
        for ino in sketches:
            cmd = [cxx, *flags, *inc, "-x", "c++", "-include", "Arduino.h", "-fsyntax-only", str(ino)]
            out.append((env, ino, cmd))
    return out


def compile_one(lib: Path, job: tuple[str, Path, list[str]]) -> tuple[str, Path, subprocess.CompletedProcess[str]]:
    env, ino, cmd = job
    # 命令由本仓库的 platformio.ini 和示例路径拼成，不含外部输入
    return env, ino, subprocess.run(cmd, capture_output=True, text=True, cwd=lib, check=False)  # noqa: S603


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("libs", nargs="*", help="库目录（默认 libraries/ 下所有带 test/mock 的库）")
    ap.add_argument("--cxx", default="g++", help="C++ 编译器（默认 g++）")
    args = ap.parse_args(argv)

    failed = 0
    for lib in libraries(args.libs):
        jobs = commands(lib, args.cxx)
        if not jobs:
            print(f"{lib.name}：没有示例或 native 环境", file=sys.stderr)
            return 1

        with ThreadPoolExecutor(max_workers=os.cpu_count() or 2) as pool:
            results = list(pool.map(lambda job, lib=lib: compile_one(lib, job), jobs))
        bad = [(env, ino, r) for env, ino, r in results if r.returncode != 0]
        for env, ino, r in bad:
            print(f"✗ {ino.relative_to(lib)}（{env}）", file=sys.stderr)
            errors = [line for line in r.stderr.splitlines() if "error" in line] or r.stderr.splitlines()
            for line in errors[:5]:
                print(f"    {line}", file=sys.stderr)
        envs = len({env for env, _, _ in jobs})
        sketches = len({ino for _, ino, _ in jobs})
        if bad:
            print(f"{lib.name}：{len(bad)}/{len(jobs)} 次编译失败（{args.cxx}）", file=sys.stderr)
            failed += 1
        else:
            print(f"✓ {lib.name}：{sketches} 个示例 × {envs} 个模拟平台（{args.cxx}）")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
