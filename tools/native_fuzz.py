#!/usr/bin/env python3
"""用 libFuzzer 对固件里的纯逻辑代码做模糊测试（解析器、鉴权等），同时开 ASan/UBSan。

约定：固件目录（含 platformio.ini 和 [env:native]）下的 fuzz/fuzz_<名字>.cpp 是一个模糊测试目标，
fuzz/corpus/<名字>/ 是提交进仓库的种子输入。头文件目录和宏定义与 native 单测相同（见 native_test.py），
语言标准固定为 C++17，可以用 <fuzzer/FuzzedDataProvider.h>。

用法：
  python tools/native_fuzz.py                                        # 发现仓库里所有目标，各跑 30 秒
  python tools/native_fuzz.py projects/smart-car/firmware -k protocol --time 300
  python tools/native_fuzz.py --regress                              # 只把种子和已积累的语料过一遍
  python tools/native_fuzz.py --jobs 4                               # 同时跑 4 个目标，每个的输出跑完再一起打印

需要带 compiler-rt 的 clang（Ubuntu：apt install clang libclang-rt-18-dev；macOS 自带的 Apple clang 不含 libFuzzer）。
运行中发现的新输入积累在 ~/.cache/wyvern/fuzz-corpus/，崩溃样本写到 --out 目录，复现：<可执行文件> <样本>。
"""

from __future__ import annotations

import argparse
import os
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from native_test import CACHE, native_flags

ROOT = Path(__file__).resolve().parent.parent
FLAGS = ["-g", "-O1", "-fsanitize=fuzzer,address,undefined", "-fno-sanitize-recover=all", "-fno-omit-frame-pointer",
         "-Wall", "-Wextra", "-Werror"]


def discover() -> list[Path]:
    """仓库里所有带 [env:native] 和 fuzz/ 目录的固件工程（跳过新项目模板）。"""
    found = []
    for ini in sorted(ROOT.glob("**/platformio.ini")):
        d = ini.parent
        if "templates" in d.relative_to(ROOT).parts or ".pio" in d.parts:
            continue
        if (d / "fuzz").is_dir() and "[env:native]" in ini.read_text(encoding="utf-8"):
            found.append(d)
    return found


def call(cmd: list[str], args, env: dict[str, str] | None = None) -> bool:
    """运行编译或模糊测试命令。同时跑几个目标时先收着输出，跑完一次打印，不和别的目标混在一起。"""
    together = args.jobs > 1
    r = subprocess.run(  # noqa: S603 命令由本脚本拼出
        cmd, check=False, env=env, stdout=subprocess.PIPE if together else None,
        stderr=subprocess.STDOUT if together else None)
    if together and r.stdout:
        print(r.stdout.decode("utf-8", "replace"), end="", flush=True)
    return r.returncode == 0


def build(firmware: Path, src: Path, args) -> Path | None:
    includes, other = native_flags(firmware)
    # 模糊测试一律按 C++17 编译：clang 19 起 libFuzzer 的 FuzzedDataProvider.h 需要 C++17，
    # 而固件 [env:native] 多是 -std=c++11。被测代码是否符合 C++11 由 native 单测和板子编译把关。
    other = [f for f in other if not f.startswith("-std=")] + ["-std=gnu++17"]
    out = CACHE / "fuzz-build"
    out.mkdir(parents=True, exist_ok=True)
    exe = out / f"{firmware.parent.name}-{src.stem}"
    cmd = [args.cxx, *FLAGS, *other, *(f"-I{i}" for i in includes), str(src), "-o", str(exe)]
    if args.verbose:
        print(" ".join(cmd))
    return exe if call(cmd, args) else None


def run(exe: Path, seeds: Path, args) -> bool:
    work = CACHE / "fuzz-corpus" / exe.name
    work.mkdir(parents=True, exist_ok=True)
    args.out.mkdir(parents=True, exist_ok=True)
    cmd = [str(exe), f"-artifact_prefix={args.out}/{exe.name}-", "-print_final_stats=1"]
    if args.regress:
        cmd.append("-runs=0")
    else:
        cmd += [f"-max_total_time={args.time}", "-timeout=10", "-rss_limit_mb=2048"]
    cmd.append(str(work))
    if seeds.is_dir():
        cmd.append(str(seeds))
    env = dict(os.environ, ASAN_OPTIONS="detect_leaks=1:abort_on_error=1", UBSAN_OPTIONS="print_stacktrace=1")
    return call(cmd, args, env)


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("firmware", type=Path, nargs="*", help="固件目录，默认自动发现")
    ap.add_argument("-k", dest="filter", default="", help="只跑名字包含该字符串的目标")
    ap.add_argument("--time", type=int, default=30, help="每个目标运行的秒数，默认 30")
    ap.add_argument("--regress", action="store_true", help="不生成新输入，只把已有语料过一遍")
    ap.add_argument("--jobs", type=int, default=1, help="同时跑几个目标，默认 1")
    ap.add_argument("--cxx", default=os.environ.get("CXX", "clang++"))
    ap.add_argument("--out", type=Path, default=Path("fuzz-artifacts"), help="崩溃样本目录，默认 ./fuzz-artifacts")
    ap.add_argument("-v", "--verbose", action="store_true")
    args = ap.parse_args(argv)
    args.out = args.out.resolve()

    if shutil.which(args.cxx) is None:
        print(f"找不到编译器 {args.cxx}：需要带 libFuzzer 的 clang")
        return 1
    projects = [p.resolve() for p in args.firmware] or discover()
    targets = [(fw, src) for fw in projects for src in sorted((fw / "fuzz").glob("fuzz_*.cpp"))
               if args.filter in src.stem]
    if not targets:
        print("没有找到匹配的 fuzz/fuzz_*.cpp")
        return 1

    def check(target: tuple[Path, Path]) -> str | None:
        """编译并跑一个目标；没过时返回它的名字。"""
        fw, src = target
        name = f"{fw.relative_to(ROOT) if fw.is_relative_to(ROOT) else fw}/fuzz/{src.name}"
        print(f"== {name}", flush=True)
        exe = build(fw, src, args)
        ok = exe is not None and run(exe, fw / "fuzz" / "corpus" / src.stem.removeprefix("fuzz_"), args)
        print(f"{'✓' if ok else '✗'} {name}", flush=True)
        return None if ok else name

    with ThreadPoolExecutor(max(1, args.jobs)) as pool:
        failed = [name for name in pool.map(check, targets) if name]
    print(f"\n{len(targets) - len(failed)}/{len(targets)} 个目标通过")
    if failed:
        print(f"崩溃样本在 {args.out}/")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
