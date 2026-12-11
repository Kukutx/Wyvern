"""tools/check_libraries.py 的测试。"""

from __future__ import annotations

import importlib.util
import json
from pathlib import Path

TOOLS = Path(__file__).resolve().parent.parent
spec = importlib.util.spec_from_file_location("check_libraries", TOOLS / "check_libraries.py")
check = importlib.util.module_from_spec(spec)
assert spec.loader is not None
spec.loader.exec_module(check)


def make_lib(root: Path, name: str = "Demo", version: str = "1.2.3") -> Path:
    lib = root / name
    (lib / "src").mkdir(parents=True)
    (lib / "library.properties").write_text(f"name={name}\nversion={version}\nincludes={name}.h\n", encoding="utf-8")
    (lib / "library.json").write_text(json.dumps({"name": name, "version": version}), encoding="utf-8")
    (lib / "README.md").write_text("# demo\n", encoding="utf-8")
    (lib / "LICENSE").write_text("MIT License\n", encoding="utf-8")
    (lib / "src" / f"{name}.h").write_text(
        f'#pragma once\n#define {name.upper()}_VERSION "{version}"\n', encoding="utf-8"
    )
    return lib


def test_repo_libraries_are_consistent():
    assert check.main([]) == 0


def test_valid_library_passes(tmp_path):
    lib = make_lib(tmp_path)
    (lib / "examples" / "Blink").mkdir(parents=True)
    (lib / "examples" / "Blink" / "Blink.ino").write_text("void setup(){}\nvoid loop(){}\n", encoding="utf-8")
    assert check.check_library(lib) == []


def test_version_mismatch_is_reported(tmp_path):
    lib = make_lib(tmp_path)
    (lib / "library.json").write_text(json.dumps({"name": "Demo", "version": "1.2.4"}), encoding="utf-8")
    (lib / "src" / "Demo.h").write_text('#pragma once\n#define DEMO_VERSION "0.0.1"\n', encoding="utf-8")
    errors = check.check_library(lib)
    assert any("版本号不一致" in e for e in errors)
    assert any("DEMO_VERSION" in e for e in errors)


def test_name_example_and_pragma_rules(tmp_path):
    lib = make_lib(tmp_path)
    (lib / "library.properties").write_text("name=Other\nversion=1.2.3\nincludes=Missing.h\n", encoding="utf-8")
    (lib / "examples" / "Blink").mkdir(parents=True)
    (lib / "examples" / "Blink" / "main.ino").write_text("", encoding="utf-8")
    (lib / "src" / "util.h").write_text("// 说明\n#include <stdint.h>\n", encoding="utf-8")
    errors = "\n".join(check.check_library(lib))
    assert "name='Other'" in errors
    assert "Missing.h" in errors
    assert "Blink.ino" in errors
    assert "util.h 应以 #pragma once 开头" in errors


def test_missing_files_and_bad_semver(tmp_path):
    lib = tmp_path / "Empty"
    lib.mkdir()
    assert any("缺少 library.properties" in e for e in check.check_library(lib))
    assert any("缺少 LICENSE" in e for e in check.check_library(lib))
    lib2 = make_lib(tmp_path, "Ver", "1.0")
    assert any("x.y.z" in e for e in check.check_library(lib2))
