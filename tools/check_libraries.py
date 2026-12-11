#!/usr/bin/env python3
"""检查 libraries/ 下每个共享库的元数据是否自洽，CI 里运行，失败即报错。

检查项：
  - 有 library.properties、library.json、README.md、LICENSE、src/（Arduino 库规范要求库目录里带许可证）
  - 两份清单里的库名与目录名一致，版本号一致且是 x.y.z 格式
  - 主头文件里的 <库名大写>_VERSION 宏（如果有）与版本号一致
  - library.properties 的 includes= 列出的头文件存在
  - 每个示例 examples/<名>/ 里有同名的 <名>.ino（Arduino IDE 的要求）
  - src/ 下的头文件都以 #pragma once 开头（注释之后）

用法：python tools/check_libraries.py [libraries 目录]
"""

from __future__ import annotations

import json
import re
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
SEMVER = re.compile(r"^\d+\.\d+\.\d+$")


def read_properties(path: Path) -> dict[str, str]:
    props: dict[str, str] = {}
    for line in path.read_text(encoding="utf-8").splitlines():
        line = line.strip()
        if not line or line.startswith("#") or "=" not in line:
            continue
        key, value = line.split("=", 1)
        props[key.strip()] = value.strip()
    return props


def first_code_line(path: Path) -> str:
    for line in path.read_text(encoding="utf-8").splitlines():
        s = line.strip()
        if s and not s.startswith("//"):
            return s
    return ""


def check_library(lib: Path) -> list[str]:
    errors: list[str] = []
    name = lib.name

    def err(msg: str) -> None:
        errors.append(f"{name}: {msg}")

    for required in ("library.properties", "library.json", "README.md", "LICENSE", "src"):
        if not (lib / required).exists():
            err(f"缺少 {required}")
    if errors:
        return errors

    props = read_properties(lib / "library.properties")
    try:
        manifest = json.loads((lib / "library.json").read_text(encoding="utf-8"))
    except json.JSONDecodeError as e:
        return [f"{name}: library.json 不是合法 JSON：{e}"]

    if props.get("name") != name:
        err(f"library.properties 的 name={props.get('name')!r}，应与目录名 {name!r} 一致")
    if manifest.get("name") != name:
        err(f"library.json 的 name={manifest.get('name')!r}，应与目录名 {name!r} 一致")

    version = props.get("version", "")
    if not SEMVER.match(version):
        err(f"library.properties 的 version={version!r} 不是 x.y.z 格式")
    if manifest.get("version") != version:
        err(f"版本号不一致：library.properties {version!r}，library.json {manifest.get('version')!r}")

    includes = [h.strip() for h in props.get("includes", "").split(",") if h.strip()]
    for header in includes:
        if not (lib / "src" / header).is_file():
            err(f"includes 里的 {header} 不在 src/ 下")

    macro = re.sub(r"\W", "_", name).upper() + "_VERSION"
    for header in includes or [f"{name}.h"]:
        path = lib / "src" / header
        if not path.is_file():
            continue
        m = re.search(rf'#define\s+{macro}\s+"([^"]*)"', path.read_text(encoding="utf-8"))
        if m and m.group(1) != version:
            err(f"{header} 里 {macro} 为 {m.group(1)!r}，与版本号 {version!r} 不一致")

    examples = lib / "examples"
    if examples.is_dir():
        for ex in sorted(p for p in examples.iterdir() if p.is_dir()):
            if not (ex / f"{ex.name}.ino").is_file():
                err(f"示例 {ex.name}/ 里应有 {ex.name}.ino")

    for header in sorted((lib / "src").rglob("*.h")):
        if first_code_line(header) != "#pragma once":
            err(f"{header.relative_to(lib)} 应以 #pragma once 开头")
    return errors


def main(argv: list[str] | None = None) -> int:
    argv = sys.argv[1:] if argv is None else argv
    root = Path(argv[0]) if argv else REPO / "libraries"
    libs = sorted(p for p in root.iterdir() if p.is_dir() and not p.name.startswith(".")) if root.is_dir() else []
    if not libs:
        print(f"{root} 下没有共享库")
        return 0
    errors = [e for lib in libs for e in check_library(lib)]
    for e in errors:
        print(f"✗ {e}")
    if errors:
        return 1
    print(f"✓ {len(libs)} 个共享库元数据一致：{', '.join(p.name for p in libs)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
