"""tools/link_arduino_libs.py 的测试（在 Linux / macOS 上用符号链接验证同一套逻辑）。"""

from __future__ import annotations

import importlib.util
import sys
from pathlib import Path

import pytest

TOOLS = Path(__file__).resolve().parent.parent
spec = importlib.util.spec_from_file_location("link_arduino_libs", TOOLS / "link_arduino_libs.py")
link = importlib.util.module_from_spec(spec)
assert spec.loader is not None
spec.loader.exec_module(link)

pytestmark = pytest.mark.skipif(sys.platform == "win32", reason="Windows 上走目录联接分支，CI 在 Linux 上验证逻辑")


def make_lib(root: Path, name: str) -> Path:
    lib = root / name
    (lib / "src").mkdir(parents=True)
    (lib / "library.properties").write_text(f"name={name}\n", encoding="utf-8")
    return lib


def quiet(*_args) -> None:
    pass


def test_shared_libraries_only_lists_real_libraries(tmp_path):
    make_lib(tmp_path, "B")
    make_lib(tmp_path, "A")
    (tmp_path / "notes").mkdir()
    assert [p.name for p in link.shared_libraries(tmp_path)] == ["A", "B"]
    assert link.shared_libraries(tmp_path / "missing") == []


def test_link_is_idempotent(tmp_path):
    repo = tmp_path / "repo"
    lib = make_lib(repo, "Wyvern")
    dest = tmp_path / "sketchbook" / "libraries"
    assert link.link_all([lib], dest, force=False, dry_run=False, out=quiet) == 0
    assert link.link_target(dest / "Wyvern") == lib.resolve()
    lines: list[str] = []
    assert link.link_all([lib], dest, force=False, dry_run=False, out=lines.append) == 0
    assert "已链接" in lines[0]


def test_dry_run_changes_nothing(tmp_path):
    lib = make_lib(tmp_path / "repo", "Wyvern")
    dest = tmp_path / "sketchbook" / "libraries"
    link.link_all([lib], dest, force=False, dry_run=True, out=quiet)
    assert not dest.exists()


def test_never_touches_real_folders(tmp_path):
    lib = make_lib(tmp_path / "repo", "Wyvern")
    dest = tmp_path / "libraries"
    old = dest / "Wyvern"
    old.mkdir(parents=True)
    (old / "keep.txt").write_text("用户手动装的旧版本", encoding="utf-8")
    assert link.link_all([lib], dest, force=True, dry_run=False, out=quiet) == 1
    assert (old / "keep.txt").read_text(encoding="utf-8") == "用户手动装的旧版本"


def test_foreign_link_needs_force(tmp_path):
    lib = make_lib(tmp_path / "repo", "Wyvern")
    other = make_lib(tmp_path / "other-clone", "Wyvern")
    dest = tmp_path / "libraries"
    dest.mkdir()
    (dest / "Wyvern").symlink_to(other, target_is_directory=True)
    assert link.link_all([lib], dest, force=False, dry_run=False, out=quiet) == 1
    assert link.link_target(dest / "Wyvern") == other.resolve()
    assert link.link_all([lib], dest, force=True, dry_run=False, out=quiet) == 0
    assert link.link_target(dest / "Wyvern") == lib.resolve()
    assert (other / "library.properties").exists()  # 只换链接，原目录不受影响


def test_unlink_removes_only_our_links(tmp_path):
    repo_libs = tmp_path / "repo" / "libraries"
    lib = make_lib(repo_libs, "Wyvern")
    other = make_lib(tmp_path / "elsewhere", "Servo")
    dest = tmp_path / "libraries"
    dest.mkdir()
    (dest / "Wyvern").symlink_to(lib, target_is_directory=True)
    (dest / "Servo").symlink_to(other, target_is_directory=True)
    (dest / "Manual").mkdir()
    assert link.unlink_all(dest, repo_libs, dry_run=False, out=quiet) == 1
    assert not (dest / "Wyvern").exists()
    assert (dest / "Servo").is_symlink()
    assert (dest / "Manual").is_dir()
    assert (lib / "library.properties").exists()  # 删链接不删库


def test_find_sketchbook_precedence(tmp_path, monkeypatch):
    monkeypatch.setattr(link, "_from_arduino_cli", lambda: None)
    monkeypatch.delenv("ARDUINO_DIRECTORIES_USER", raising=False)
    assert link.find_sketchbook(str(tmp_path / "x")) == tmp_path / "x"
    ide = tmp_path / ".arduinoIDE"
    ide.mkdir()
    (ide / "arduino-cli.yaml").write_text(
        "board_manager:\n  additional_urls: []\ndirectories:\n  data: /tmp/data\n  user: '/home/me/My Sketches'\n",
        encoding="utf-8",
    )
    assert link.find_sketchbook(home=tmp_path) == Path("/home/me/My Sketches")
    monkeypatch.setenv("ARDUINO_DIRECTORIES_USER", str(tmp_path / "env"))
    assert link.find_sketchbook(home=tmp_path) == tmp_path / "env"


def test_default_sketchbook_without_config(tmp_path, monkeypatch):
    monkeypatch.setattr(link, "_from_arduino_cli", lambda: None)
    monkeypatch.delenv("ARDUINO_DIRECTORIES_USER", raising=False)
    expected = tmp_path / ("Documents/Arduino" if sys.platform == "darwin" else "Arduino")
    assert link.find_sketchbook(home=tmp_path) == expected


def test_repo_has_wyvern_library():
    assert "Wyvern" in [p.name for p in link.shared_libraries()]
