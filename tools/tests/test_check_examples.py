"""tools/check_examples.py 的测试。"""

from __future__ import annotations

import shutil
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))

import check_examples

INI = """[env]
platform = native

[env:native]
build_flags = -std=c++11 -Wall -I src -I test/mock

[env:native_other]
build_flags = ${env:native.build_flags} -DMOCK_OTHER
"""

MOCK = """#pragma once
#include <stdint.h>
#if defined(MOCK_OTHER)
typedef uint8_t pin_t;
#else
typedef int pin_t;
#endif
inline void use(pin_t) {}
"""


def make_lib(tmp_path: Path, sketch: str) -> Path:
    lib = tmp_path / "Demo"
    (lib / "src").mkdir(parents=True)
    (lib / "test" / "mock").mkdir(parents=True)
    (lib / "examples" / "Blink").mkdir(parents=True)
    (lib / "platformio.ini").write_text(INI, encoding="utf-8")
    (lib / "test" / "mock" / "Arduino.h").write_text(MOCK, encoding="utf-8")
    (lib / "examples" / "Blink" / "Blink.ino").write_text(sketch, encoding="utf-8")
    return lib


def test_one_command_per_env_and_example(tmp_path):
    lib = make_lib(tmp_path, "void setup() {}\nvoid loop() {}\n")
    jobs = check_examples.commands(lib, "g++")
    assert [env for env, _, _ in jobs] == ["native", "native_other"]
    cmd = jobs[1][2]
    assert "-DMOCK_OTHER" in cmd and "-std=gnu++11" in cmd and "-std=c++11" not in cmd
    assert cmd[-4:] == ["-include", "Arduino.h", "-fsyntax-only", str(lib / "examples" / "Blink" / "Blink.ino")]


@pytest.mark.skipif(shutil.which("g++") is None, reason="需要 g++")
def test_reports_warning_on_one_platform(tmp_path, capsys):
    ok = make_lib(tmp_path / "ok", "void setup() { use(3); }\nvoid loop() {}\n")
    assert check_examples.main([str(ok)]) == 0
    # 只有 MOCK_OTHER 平台的参数是 uint8_t：int 变量传进去，-Wconversion -Werror 报错
    bad = make_lib(tmp_path / "bad", "int pin = 300;\nvoid setup() { use(pin); }\nvoid loop() {}\n")
    assert check_examples.main([str(bad)]) == 1
    err = capsys.readouterr().err
    assert "native_other" in err and "1/2" in err
