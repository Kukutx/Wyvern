#!/usr/bin/env python3
"""把仓库 libraries/ 下的共享库链接进 Arduino IDE 的库目录，Arduino IDE 里就能 #include <Wyvern.h>。

链接而不是复制：仓库里改了库，Arduino IDE 立即用上新代码。
Windows 用目录联接（junction），不需要管理员权限，也不需要开启开发者模式；macOS / Linux 用符号链接。

用法：
  python tools/link_arduino_libs.py               链接全部共享库
  python tools/link_arduino_libs.py --dry-run     只显示会做什么
  python tools/link_arduino_libs.py --unlink      删除本脚本建的链接（只删链接，不动任何文件）
  python tools/link_arduino_libs.py --sketchbook D:/Arduino   指定 Arduino 项目文件夹

项目文件夹（sketchbook）按以下顺序确定：--sketchbook 参数 → 环境变量 ARDUINO_DIRECTORIES_USER
→ arduino-cli 配置 → Arduino IDE 2 的配置 → 系统默认位置（“文档/Arduino”，Linux 为 ~/Arduino）。
"""

from __future__ import annotations

import argparse
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
LIBRARIES = REPO / "libraries"


def shared_libraries(root: Path = LIBRARIES) -> list[Path]:
    """仓库里的共享库：libraries/ 下带 library.properties 的目录。"""
    if not root.is_dir():
        return []
    return sorted(p for p in root.iterdir() if p.is_dir() and (p / "library.properties").is_file())


# ---------------------------------------------------------------------------
# 找 Arduino 项目文件夹
# ---------------------------------------------------------------------------


def _windows_documents() -> Path | None:
    """Windows“文档”文件夹的真实位置（OneDrive 重定向、改过位置都能拿到）。"""
    if sys.platform != "win32":
        return None
    try:
        import ctypes
        from ctypes import wintypes

        class GUID(ctypes.Structure):
            _fields_ = [
                ("Data1", wintypes.DWORD),
                ("Data2", wintypes.WORD),
                ("Data3", wintypes.WORD),
                ("Data4", wintypes.BYTE * 8),
            ]

        # FOLDERID_Documents {FDD39AD0-238F-46AF-ADB4-6C85480369C7}
        fid = GUID(0xFDD39AD0, 0x238F, 0x46AF, (wintypes.BYTE * 8)(0xAD, 0xB4, 0x6C, 0x85, 0x48, 0x03, 0x69, 0xC7))
        out = ctypes.c_wchar_p()
        shell32 = ctypes.windll.shell32  # type: ignore[attr-defined]
        if shell32.SHGetKnownFolderPath(ctypes.byref(fid), 0, None, ctypes.byref(out)) != 0:
            return None
        try:
            return Path(out.value) if out.value else None
        finally:
            ctypes.windll.ole32.CoTaskMemFree(out)  # type: ignore[attr-defined]
    except (OSError, AttributeError):
        return None


def _from_arduino_cli() -> Path | None:
    exe = shutil.which("arduino-cli")
    if not exe:
        return None
    try:
        r = subprocess.run(  # noqa: S603 - PATH 上的 arduino-cli，参数固定
            [exe, "config", "get", "directories.user"], capture_output=True, text=True, timeout=10, check=False
        )
    except (OSError, subprocess.SubprocessError):
        return None
    value = r.stdout.strip()
    return Path(value) if r.returncode == 0 and value else None


def _from_ide2_config(home: Path) -> Path | None:
    """Arduino IDE 2 把设置存在 ~/.arduinoIDE/arduino-cli.yaml 的 directories.user。"""
    cfg = home / ".arduinoIDE" / "arduino-cli.yaml"
    if not cfg.is_file():
        return None
    in_dirs = False
    for line in cfg.read_text(encoding="utf-8", errors="replace").splitlines():
        if re.match(r"^directories:\s*$", line):
            in_dirs = True
            continue
        if in_dirs and line and not line[0].isspace():
            in_dirs = False
        m = re.match(r"^\s+user:\s*(.+?)\s*$", line) if in_dirs else None
        if m:
            return Path(m.group(1).strip("'\""))
    return None


def default_sketchbook(home: Path | None = None) -> Path:
    home = home or Path.home()
    if sys.platform == "win32":
        return (_windows_documents() or home / "Documents") / "Arduino"
    if sys.platform == "darwin":
        return home / "Documents" / "Arduino"
    return home / "Arduino"


def find_sketchbook(explicit: str | None = None, home: Path | None = None) -> Path:
    if explicit:
        return Path(explicit).expanduser()
    if env := os.environ.get("ARDUINO_DIRECTORIES_USER"):
        return Path(env).expanduser()
    home = home or Path.home()
    return _from_arduino_cli() or _from_ide2_config(home) or default_sketchbook(home)


# ---------------------------------------------------------------------------
# 链接
# ---------------------------------------------------------------------------


def link_target(path: Path) -> Path | None:
    """path 是符号链接或目录联接时返回它指向的位置，否则返回 None。
    os.readlink 在 Windows 上也能读目录联接（Python 3.8 起）；普通文件夹或不存在时抛 OSError。"""
    try:
        raw = os.readlink(path)
    except (OSError, ValueError):
        return None
    if raw.startswith("\\\\?\\"):
        raw = raw[4:]
    target = Path(raw)
    if not target.is_absolute():
        target = path.parent / target
    return target.resolve()


def make_link(link: Path, target: Path) -> None:
    if sys.platform == "win32":
        import _winapi  # 标准库自带，提供 CreateJunction

        _winapi.CreateJunction(str(target), str(link))
    else:
        link.symlink_to(target, target_is_directory=True)


def remove_link(link: Path) -> None:
    """只删除链接本身，不会删除链接指向的内容。"""
    if sys.platform == "win32":
        os.rmdir(link)  # 目录联接和目录符号链接都用 rmdir 删除，目标不受影响
    else:
        link.unlink()


def link_all(libs: list[Path], dest: Path, *, force: bool, dry_run: bool, out=print) -> int:
    """返回失败（被跳过）的个数。"""
    problems = 0
    if not dry_run:
        dest.mkdir(parents=True, exist_ok=True)
    for lib in libs:
        link = dest / lib.name
        current = link_target(link) if (link.exists() or link.is_symlink()) else None
        if current is not None and current == lib.resolve():
            out(f"  已链接  {lib.name}")
            continue
        if current is not None:
            if not force:
                out(f"  跳过    {lib.name}：已链接到 {current}（加 --force 改为链接到本仓库）")
                problems += 1
                continue
            out(f"  替换    {lib.name}：原链接指向 {current}")
            if not dry_run:
                remove_link(link)
        elif link.exists():
            out(f"  跳过    {lib.name}：{link} 是普通文件夹，可能是手动安装的旧版本；确认不需要后自行移走再运行")
            problems += 1
            continue
        out(f"  链接    {link} → {lib}")
        if not dry_run:
            make_link(link, lib)
    return problems


def unlink_all(dest: Path, repo_libraries: Path, *, dry_run: bool, out=print) -> int:
    """删除 dest 里指向本仓库 libraries/ 的链接，返回删除个数。"""
    removed = 0
    if not dest.is_dir():
        return 0
    root = repo_libraries.resolve()
    for entry in sorted(dest.iterdir()):
        target = link_target(entry)
        if target is None or (target != root and root not in target.parents):
            continue
        out(f"  删除链接 {entry}")
        if not dry_run:
            remove_link(entry)
        removed += 1
    return removed


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--sketchbook", help="Arduino 项目文件夹（Arduino IDE：文件 → 首选项 → 项目文件夹位置）")
    ap.add_argument("--unlink", action="store_true", help="删除本仓库建的链接")
    ap.add_argument(
        "--force", action="store_true", help="已有同名链接指向别处时改为指向本仓库（只替换链接，不删文件夹）"
    )
    ap.add_argument("--dry-run", action="store_true", help="只显示，不改动")
    args = ap.parse_args(argv)

    sketchbook = find_sketchbook(args.sketchbook)
    dest = sketchbook / "libraries"
    print(f"Arduino 库目录：{dest}")
    if args.unlink:
        n = unlink_all(dest, LIBRARIES, dry_run=args.dry_run)
        print(f"共删除 {n} 个链接" if n else "没有本仓库建的链接")
        return 0
    libs = shared_libraries()
    if not libs:
        print(f"{LIBRARIES} 下没有共享库")
        return 1
    problems = link_all(libs, dest, force=args.force, dry_run=args.dry_run)
    if problems:
        print(f"{problems} 个库没有链接，原因见上")
        return 1
    print("完成。重启 Arduino IDE 后即可 #include <Wyvern.h>，示例在“文件 → 示例 → Wyvern”。")
    return 0


if __name__ == "__main__":
    sys.exit(main())
