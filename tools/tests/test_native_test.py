"""tools/native_test.py 读 platformio.ini 的逻辑：选环境、展开引用、取编译参数、按 test_filter 选测试。"""

from __future__ import annotations

import importlib.util
from pathlib import Path

import pytest

TOOLS = Path(__file__).resolve().parent.parent
spec = importlib.util.spec_from_file_location("native_test", TOOLS / "native_test.py")
nt = importlib.util.module_from_spec(spec)
assert spec.loader is not None
spec.loader.exec_module(nt)

INI = """
[platformio]
default_envs = native

[env]
platform = native
lib_deps = Lib=symlink://../lib

; 本机测试
[env:native]
build_flags = -std=c++11 -Wall -Wdouble-promotion -Wl,--gc-sections -O2 -I src -Iinclude -DFOO=1

[env:native_alt]
build_flags = ${env:native.build_flags} -DMOCK_ALT ; 行尾注释
test_filter = test_hw, test_io*

[env:board]
platform = espressif32
build_flags = -DBOARD
"""


@pytest.fixture
def firmware(tmp_path: Path) -> Path:
    fw = tmp_path / "fw"
    (fw / "src").mkdir(parents=True)
    (tmp_path / "lib" / "src").mkdir(parents=True)
    (fw / "platformio.ini").write_text(INI, encoding="utf-8")
    return fw


def test_native_envs_only_native_platform_and_native_first(firmware: Path) -> None:
    assert nt.native_envs(nt.read_ini(firmware)) == ["native", "native_alt"]


def test_platform_with_owner_and_version_is_native(tmp_path: Path) -> None:
    # 新项目模板写的是 platformio/native @ ^1.2.1，不能因为写法不同就漏测
    fw = tmp_path / "fw"
    fw.mkdir()
    (fw / "platformio.ini").write_text(
        "[env:nano]\nplatform = platformio/atmelavr @ 5.3.0\n"
        "[env:native]\nplatform = platformio/native @ ^1.2.1\n"
        "[env:mock]\nplatform = native@1.2.1\n",
        encoding="utf-8",
    )
    assert nt.native_envs(nt.read_ini(fw)) == ["native", "mock"]


def test_nothing_selected_is_an_error(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    fw = tmp_path / "fw"
    (fw / "test" / "test_a").mkdir(parents=True)
    (fw / "platformio.ini").write_text("[env:board]\nplatform = espressif32\n", encoding="utf-8")
    monkeypatch.setattr(nt, "fetch_unity", lambda: pytest.fail("没有要跑的测试时不该下载 Unity"))
    assert nt.main([str(fw), "--all-envs"]) == 1


def test_flags_keep_includes_defines_std_and_warnings(firmware: Path) -> None:
    includes, other = nt.native_flags(firmware)
    assert includes == [str(firmware / "src"), str(firmware / "include"), str(firmware.parent / "lib" / "src")]
    # -W 警告选项保留（配合 -Werror 才真正生效），链接参数和优化级别不带
    assert other == ["-std=c++11", "-Wall", "-Wdouble-promotion", "-DFOO=1"]


def test_env_reference_is_expanded(firmware: Path) -> None:
    _, other = nt.native_flags(firmware, "native_alt")
    assert other == ["-std=c++11", "-Wall", "-Wdouble-promotion", "-DFOO=1", "-DMOCK_ALT"]


def test_test_filter_reads_patterns(firmware: Path) -> None:
    ini = nt.read_ini(firmware)
    assert nt.test_filter(ini, "native") == []
    assert nt.test_filter(ini, "native_alt") == ["test_hw", "test_io*"]


def test_missing_env_is_an_error(firmware: Path) -> None:
    with pytest.raises(SystemExit):
        nt.native_flags(firmware, "nope")


def test_default_std_is_added(tmp_path: Path) -> None:
    (tmp_path / "platformio.ini").write_text("[env:native]\nplatform = native\nbuild_flags = -DX\n", encoding="utf-8")
    _, other = nt.native_flags(tmp_path)
    assert other == ["-DX", "-std=c++17"]


def test_reference_loop_is_reported(tmp_path: Path) -> None:
    ini = "[env:native]\nplatform = native\nbuild_flags = ${env:native.build_flags}\n"
    (tmp_path / "platformio.ini").write_text(ini, encoding="utf-8")
    with pytest.raises(SystemExit):
        nt.native_flags(tmp_path)
