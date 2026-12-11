#!/usr/bin/env python3
"""不依赖 PlatformIO，直接用 g++/clang++ 编译运行固件的 native 单元测试。

用途：
  - CI 里额外开 AddressSanitizer / UndefinedBehaviorSanitizer 和 -Werror，抓越界、溢出、未定义行为；
  - 连不上 PlatformIO 注册表的环境（比如云端会话）也能跑单测。

用法：
  python tools/native_test.py projects/smart-car/firmware            # 跑全部 test/test_*/
  python tools/native_test.py projects/smart-car/firmware -k protocol  # 只跑名字含 protocol 的
  python tools/native_test.py <固件目录> --no-sanitize --cxx clang++
  python tools/native_test.py <固件目录> --all-envs     # 每个 native 环境各跑一遍（如共享库的 6 种模拟平台）
  python tools/native_test.py <固件目录> --flag=-m32     # 32 位 long，和 ARM、ESP32 一致（要装 g++-multilib）

头文件目录、宏定义和警告选项从 platformio.ini 的 [env:native] 读取：build_flags 里的 -I / -D / -U / -std / -W
（可引用 ${env:<名>.build_flags}），以及 lib_deps 里 symlink:// 或 file:// 指向的本地库。
和 `pio test -e native` 保持同一份配置。
--all-envs 时依次跑 platform = native 的每个环境，各自按 test_filter 选测试。
Unity 测试框架按固定版本下载到缓存目录（~/.cache/wyvern/）。
"""

from __future__ import annotations

import argparse
import configparser
import fnmatch
import io
import os
import re
import shlex
import shutil
import subprocess
import sys
import tarfile
import urllib.request
from pathlib import Path

UNITY_VERSION = "v2.6.1"
UNITY_GIT = "https://github.com/ThrowTheSwitch/Unity.git"
UNITY_URL = f"https://codeload.github.com/ThrowTheSwitch/Unity/tar.gz/refs/tags/{UNITY_VERSION}"
CACHE = Path(os.environ.get("WYVERN_CACHE", Path.home() / ".cache" / "wyvern"))

# -Wconversion 只报警告不算失败：隐式数值转换值得看一眼，但多数是无害的 int→float
WARNINGS = ["-Wall", "-Wextra", "-Wshadow", "-Wconversion", "-Wno-sign-conversion", "-Werror", "-Wno-error=conversion"]
SANITIZE = ["-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-fno-omit-frame-pointer"]


def fetch_unity() -> Path:
    """返回 Unity 源码目录：优先 WYVERN_UNITY_DIR，其次缓存，最后按固定版本下载（git，失败再试 tar 包）。"""
    if override := os.environ.get("WYVERN_UNITY_DIR"):
        return Path(override)
    dest = CACHE / f"unity-{UNITY_VERSION}"
    if (dest / "src" / "unity.c").exists():
        return dest
    tmp = dest.with_name(dest.name + ".tmp")
    shutil.rmtree(tmp, ignore_errors=True)
    tmp.parent.mkdir(parents=True, exist_ok=True)
    print(f"下载 Unity {UNITY_VERSION} …", flush=True)
    git = shutil.which("git")
    cloned = git is not None and subprocess.run(  # noqa: S603 固定的 git 命令和仓库地址
        [git, "clone", "-q", "-c", "advice.detachedHead=false", "--depth", "1", "--branch", UNITY_VERSION,
         UNITY_GIT, str(tmp)],
        check=False,
    ).returncode == 0
    if not cloned:
        shutil.rmtree(tmp, ignore_errors=True)
        _download_tarball(tmp)
    if not (tmp / "src" / "unity.c").exists():
        raise SystemExit("Unity 下载不完整")
    shutil.rmtree(dest, ignore_errors=True)
    tmp.rename(dest)
    print(f"Unity 已缓存到 {dest}")
    return dest


def _download_tarball(dest: Path) -> None:
    with urllib.request.urlopen(UNITY_URL, timeout=60) as resp:  # 固定的 https 地址
        data = resp.read()
    dest.mkdir(parents=True)
    with tarfile.open(fileobj=io.BytesIO(data), mode="r:gz") as tar:
        members = []
        for m in tar.getmembers():
            parts = Path(m.name).parts
            if len(parts) < 2 or parts[1] != "src" or not (m.isfile() or m.isdir()):
                continue
            rel = Path(*parts[1:])
            if rel.is_absolute() or ".." in rel.parts:
                raise SystemExit(f"Unity 压缩包里有可疑路径：{m.name}")
            m.name = str(rel)
            members.append(m)
        # 上面已逐个校验路径、只留普通文件和目录；Python 支持时再加 data 过滤做第二道保险
        safe = {"filter": "data"} if hasattr(tarfile, "data_filter") else {}
        tar.extractall(dest, members=members, **safe)  # noqa: S202 见上一行


def read_ini(firmware: Path) -> configparser.ConfigParser:
    ini = configparser.ConfigParser(interpolation=None, inline_comment_prefixes=(";",), strict=False)
    ini.read(firmware / "platformio.ini", encoding="utf-8")
    return ini


def _option(ini: configparser.ConfigParser, sec: str, key: str) -> str:
    """取环境的选项，环境里没写时用公共的 [env]（和 PlatformIO 一样）。"""
    return ini.get(sec, key, fallback=None) or ini.get("env", key, fallback="")


def _expand(ini: configparser.ConfigParser, value: str, depth: int = 0) -> str:
    """展开 ${env:<名>.<键>} 和 ${env.<键>}（只支持 PlatformIO 写法里引用其他环境这一种）。"""
    if depth > 8:
        raise SystemExit("platformio.ini 里 ${...} 引用层数太多（循环引用？）")

    def repl(m: re.Match[str]) -> str:
        sec = f"env:{m.group(1)}" if m.group(1) else "env"
        return _expand(ini, ini.get(sec, m.group(2), fallback=""), depth + 1)

    return re.sub(r"\$\{env(?::([\w-]+))?\.(\w+)\}", repl, value)


def _is_native(platform: str) -> bool:
    """platform 的几种写法都算：native、platformio/native、platformio/native @ ^1.2.1（新项目模板用这种）。"""
    return platform.split("@", 1)[0].strip().rsplit("/", 1)[-1] == "native"


def native_envs(ini: configparser.ConfigParser) -> list[str]:
    """platform = native 的环境名，[env:native] 排第一。"""
    names = [s[4:] for s in ini.sections() if s.startswith("env:") and _is_native(_option(ini, s, "platform"))]
    return sorted(names, key=lambda n: (n != "native", names.index(n)))


def test_filter(ini: configparser.ConfigParser, env: str) -> list[str]:
    return _option(ini, f"env:{env}", "test_filter").replace(",", " ").split()


def native_flags(firmware: Path, env: str = "native") -> tuple[list[str], list[str]]:
    """从 platformio.ini 的 [env:<env>] 取 include 目录和其余编译参数。"""
    ini = read_ini(firmware)
    sec = f"env:{env}"
    if not ini.has_section(sec):
        raise SystemExit(f"{firmware}/platformio.ini 里没有 [{sec}]")
    includes: list[str] = []
    other: list[str] = []
    tokens = shlex.split(_expand(ini, ini.get(sec, "build_flags", fallback="")))
    i = 0
    while i < len(tokens):
        t = tokens[i]
        if t == "-I" and i + 1 < len(tokens):
            includes.append(str((firmware / tokens[i + 1]).resolve()))
            i += 2
            continue
        if t.startswith("-I"):
            includes.append(str((firmware / t[2:]).resolve()))
        elif t.startswith(("-D", "-U", "-std=")) or (t.startswith("-W") and not t.startswith(("-Wl,", "-Wa,"))):
            other.append(t)
        i += 1
    for line in _expand(ini, _option(ini, sec, "lib_deps")).splitlines():
        line = line.strip()
        for scheme in ("symlink://", "file://"):
            if scheme in line:
                lib = (firmware / line.split(scheme, 1)[1].strip()).resolve()
                includes.append(str(lib / "src" if (lib / "src").is_dir() else lib))
    if not any(t.startswith("-std=") for t in other):
        other.append("-std=c++17")
    return includes, other


def build_and_run(
    test_dir: Path, unity: Path, includes: list[str], other: list[str], args, env: str = "native"
) -> bool:
    out_dir = CACHE / "native-build"
    out_dir.mkdir(parents=True, exist_ok=True)
    exe = out_dir / f"{test_dir.parent.parent.name}-{env}-{test_dir.name}"
    sources = sorted(p for p in test_dir.rglob("*") if p.suffix in (".c", ".cpp", ".cc"))
    flags = ["-g", "-O1", *other, *args.flag, *WARNINGS]
    if not args.no_sanitize:
        flags += SANITIZE
    inc = [f"-I{d}" for d in (*includes, str(unity / "src"), str(test_dir))]
    objs = []
    # Unity 本身用 C 编译、不开 -Werror（第三方代码）
    unity_obj = out_dir / "unity.o"
    cc = args.cc
    unity_src = unity / "src"
    cmd = [cc, "-c", "-g", "-O1", *args.flag, str(unity_src / "unity.c"), "-o", str(unity_obj), f"-I{unity_src}"]
    if not args.no_sanitize:
        cmd += SANITIZE
    subprocess.run(cmd, check=True)  # noqa: S603 编译命令由本脚本拼出
    objs.append(str(unity_obj))
    cmd = [args.cxx, *flags, *inc, *map(str, sources), *objs, "-o", str(exe)]
    if args.verbose:
        print(" ".join(shlex.quote(c) for c in cmd))
    r = subprocess.run(cmd, check=False)  # noqa: S603 编译命令由本脚本拼出
    if r.returncode != 0:
        print(f"✗ {test_dir.name}" + ("" if env == "native" else f"（{env}）") + "：编译失败")
        return False
    run_env = dict(os.environ, ASAN_OPTIONS="detect_leaks=1:abort_on_error=1", UBSAN_OPTIONS="print_stacktrace=1")
    r = subprocess.run([str(exe)], check=False, env=run_env)  # noqa: S603 运行刚编译的测试程序
    ok = r.returncode == 0
    print(f"{'✓' if ok else '✗'} {test_dir.name}" + ("" if env == "native" else f"（{env}）"))
    return ok


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("firmware", type=Path, help="含 platformio.ini 和 test/ 的固件目录")
    ap.add_argument("-k", dest="filter", default="", help="只跑名字包含该字符串的测试")
    ap.add_argument("--cxx", default=os.environ.get("CXX", "g++"))
    ap.add_argument("--cc", default=os.environ.get("CC", ""), help="编译 Unity 的 C 编译器，默认按 --cxx 推断")
    ap.add_argument("--no-sanitize", action="store_true", help="不开 ASan/UBSan（Windows/MSVC 等不支持时用）")
    ap.add_argument(
        "--flag",
        action="append",
        default=[],
        help="追加给编译器的参数（C 和 C++ 都加），可重复，如 --flag=-m32 --flag=-DMOCK_ARCH_STM32",
    )
    ap.add_argument("--all-envs", action="store_true", help="跑 platformio.ini 里每个 platform = native 的环境")
    ap.add_argument("-v", "--verbose", action="store_true")
    args = ap.parse_args(argv)

    if not args.cc:
        args.cc = {"clang++": "clang", "g++": "gcc", "c++": "cc"}.get(Path(args.cxx).name, "cc")
    firmware = args.firmware.resolve()
    tests = sorted(d for d in (firmware / "test").glob("test_*") if d.is_dir() and args.filter in d.name)
    if not tests:
        print(f"{firmware}/test 下没有匹配的 test_* 目录")
        return 1
    ini = read_ini(firmware)
    envs = native_envs(ini) if args.all_envs else ["native"]
    plan = []
    for env in envs:
        patterns = test_filter(ini, env)
        plan += [(env, t) for t in tests if not patterns or any(fnmatch.fnmatch(t.name, p) for p in patterns)]
    if not plan:
        # 一组都没跑却报“通过”，CI 会把漏测当成全绿
        print(f"{firmware}/platformio.ini 里没有选中任何测试：检查 platform = native 的环境和 test_filter")
        return 1
    unity = fetch_unity()
    results = []
    for env in envs:
        chosen = [t for e, t in plan if e == env]
        if not chosen:
            continue
        includes, other = native_flags(firmware, env)
        results += [build_and_run(t, unity, includes, other, args, env) for t in chosen]
    failed = results.count(False)
    print(f"\n{len(results) - failed}/{len(results)} 组测试通过")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
