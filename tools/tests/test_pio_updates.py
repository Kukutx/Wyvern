"""tools/pio_updates.py：解析 platformio.ini / boards.json、判断是否过时、生成报告、同步 issue。"""

from __future__ import annotations

import importlib.util
import json
import sys
import tempfile
import unittest
from pathlib import Path
from typing import Any

TOOLS = Path(__file__).resolve().parent.parent
spec = importlib.util.spec_from_file_location("pio_updates", TOOLS / "pio_updates.py")
assert spec is not None
pu = importlib.util.module_from_spec(spec)
sys.modules[spec.name] = pu  # dataclass 需要在 sys.modules 里找到所在模块
assert spec.loader is not None
spec.loader.exec_module(pu)

SHA_OLD = "b106a2793bfc7d17ad6914f17bc8c8e2ddafb723"
SHA_NEW = "0123456789abcdef0123456789abcdef01234567"

CAR_INI = """
[platformio]
default_envs = esp32dev

[env]
platform = espressif32@9.0.0 ; 行尾注释
framework = arduino
lib_deps =
    links2004/WebSockets@^2.6.1
    Wyvern=symlink://../../libraries/Wyvern

[env:native]
platform = platformio/native @ ^1.2.1
lib_deps = Wyvern=symlink://../lib
"""

CI_INI = f"""
[env:uno]
platform = atmelavr
[env:pico]
platform = https://github.com/maxgerhardt/platform-raspberrypi.git#{SHA_OLD}
[env:core3]
platform = https://github.com/pioarduino/platform-espressif32/releases/download/stable/platform-espressif32.zip
[env:tpl]
platform = {{{{pio_platform}}}}
"""

BOARDS = {
    "_comment": "说明",
    "esp32": {"platform": "platformio/espressif32 @ 9.0.0"},
    "uno": {"platform": "platformio/atmelavr @ 5.3.0"},
}


def registry(versions: dict[str, str]) -> Any:
    def fetch(url: str) -> Any:
        name = url.rsplit("/", 1)[1]
        if name not in versions:
            raise OSError(f"404 {url}")
        return {"name": name, "version": {"name": versions[name]}}

    return fetch


def github(url: str) -> Any:
    assert url.endswith("/repos/maxgerhardt/platform-raspberrypi/commits?per_page=1")
    return [{"sha": SHA_NEW}]


class ParseTest(unittest.TestCase):
    def test_parse_platform(self) -> None:
        dep = pu.parse_platform("platformio/espressif32 @ 9.0.0")
        assert (dep.kind, dep.owner, dep.name, dep.spec) == ("platform", "platformio", "espressif32", "9.0.0")
        assert pu.parse_platform("espressif32@9.0.0").key == dep.key
        assert pu.parse_platform("atmelavr") is None
        assert pu.parse_platform("native") is None
        assert pu.parse_platform("https://example.com/platform.zip") is None
        git = pu.parse_platform(f"https://github.com/maxgerhardt/platform-raspberrypi.git#{SHA_OLD}")
        assert (git.kind, git.label, git.spec) == ("git", "maxgerhardt/platform-raspberrypi", SHA_OLD)

    def test_parse_library(self) -> None:
        dep = pu.parse_library("knolleary/PubSubClient@^2.8")
        assert (dep.label, dep.spec) == ("knolleary/PubSubClient", "^2.8")
        assert pu.parse_library("Wyvern=symlink://..") is None
        assert pu.parse_library("SomeLib") is None

    def test_collect_merges_files_and_skips_unpinned(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / "projects/car/firmware").mkdir(parents=True)
            (root / "projects/car/firmware/platformio.ini").write_text(CAR_INI, encoding="utf-8")
            (root / "libraries/ci").mkdir(parents=True)
            (root / "libraries/ci/platformio.ini").write_text(CI_INI, encoding="utf-8")
            (root / "templates").mkdir()
            (root / "templates/boards.json").write_text(json.dumps(BOARDS), encoding="utf-8")
            deps = {(d.kind, d.label, d.spec): sorted(d.files) for d in pu.collect(root)}
        assert deps == {
            ("platform", "platformio/espressif32", "9.0.0"): [
                "projects/car/firmware/platformio.ini",
                "templates/boards.json",
            ],
            ("platform", "platformio/native", "^1.2.1"): ["projects/car/firmware/platformio.ini"],
            ("platform", "platformio/atmelavr", "5.3.0"): ["templates/boards.json"],
            ("library", "links2004/WebSockets", "^2.6.1"): ["projects/car/firmware/platformio.ini"],
            ("git", "maxgerhardt/platform-raspberrypi", SHA_OLD): ["libraries/ci/platformio.ini"],
        }


class OutdatedTest(unittest.TestCase):
    def dep(self, spec: str, kind: str = "library") -> Any:
        return pu.Dep(kind, "o", "n", spec)

    def test_exact_version(self) -> None:
        assert pu.is_outdated(self.dep("9.0.0", "platform"), "9.0.1")
        assert not pu.is_outdated(self.dep("9.0.0", "platform"), "9.0.0")
        assert not pu.is_outdated(self.dep("10.0.0", "platform"), "9.9.9")  # 按数字比，不按字符串

    def test_caret_only_reports_new_major(self) -> None:
        assert not pu.is_outdated(self.dep("^2.6.1"), "2.9.0")
        assert pu.is_outdated(self.dep("^2.6.1"), "3.0.0")
        assert not pu.is_outdated(self.dep("^0.5.0"), "0.5.9")
        assert pu.is_outdated(self.dep("^0.5.0"), "0.6.0")

    def test_tilde_reports_new_minor(self) -> None:
        assert not pu.is_outdated(self.dep("~1.2.3"), "1.2.9")
        assert pu.is_outdated(self.dep("~1.2.3"), "1.3.0")

    def test_git_commit(self) -> None:
        assert pu.is_outdated(self.dep(SHA_OLD, "git"), SHA_NEW)
        assert not pu.is_outdated(self.dep(SHA_OLD[:10], "git"), SHA_OLD)

    def test_latest_registry_version_fallback(self) -> None:
        assert pu.latest_registry_version({"version": {"name": "6.9.0"}}) == "6.9.0"
        assert pu.latest_registry_version({"versions": [{"name": "6.10.0"}, {"name": "6.9.0"}]}) == "6.10.0"
        with self.assertRaises(ValueError):  # noqa: PT027 tools/tests 要能用 unittest 直接跑，不依赖 pytest
            pu.latest_registry_version({"name": "x"})


class ReportTest(unittest.TestCase):
    def test_check_and_render(self) -> None:
        deps = [
            pu.Dep("platform", "platformio", "espressif32", "9.0.0", {"a/platformio.ini"}),
            pu.Dep("library", "links2004", "WebSockets", "^2.6.1", {"a/platformio.ini"}),
            pu.Dep("library", "gone", "Missing", "^1.0.0", {"b/platformio.ini"}),
            pu.Dep("git", "maxgerhardt", "platform-raspberrypi", SHA_OLD, {"c/platformio.ini"}),
        ]
        rows = pu.check(deps, registry({"espressif32": "9.1.0", "WebSockets": "2.7.0"}), github)
        report = pu.render(rows)
        assert "共检查 4 项，2 项有新版本，1 项查询失败。" in report
        assert "| platformio/espressif32 | 平台 | `9.0.0` | `9.1.0` |" in report
        assert "已是最新：links2004/WebSockets ^2.6.1（最新 2.7.0）" in report  # 同一大版本内不算过时
        assert f"compare/{SHA_OLD}...{SHA_NEW}" in report
        assert "查询失败：gone/Missing" in report
        assert "templates/boards.json" in report  # 提醒平台要一起改

    def test_nothing_outdated(self) -> None:
        rows = pu.check(
            [pu.Dep("platform", "platformio", "espressif32", "9.0.0")], registry({"espressif32": "9.0.0"}), github
        )
        assert (
            pu.render(rows)
            == "共检查 1 项，0 项有新版本，0 项查询失败。\n\n已是最新：platformio/espressif32 9.0.0（最新 9.0.0）\n"
        )


class FakeIssues:
    def __init__(self, issues: list[dict[str, Any]]) -> None:
        self.issues = issues
        self.writes: list[tuple[str, str, Any]] = []

    def __call__(self, method: str, url: str, body: Any) -> Any:
        if method == "GET":
            assert "creator=github-actions%5Bbot%5D" in url
            return self.issues
        self.writes.append((method, url.rsplit("/repos/o/r", 1)[1], body))
        return {"number": 7}


class IssueTest(unittest.TestCase):
    def test_creates_issue_when_outdated(self) -> None:
        api = FakeIssues([{"number": 3, "title": "别的 issue"}])
        assert pu.sync_issue(api, "o/r", "报告") == "新建 #7"
        assert api.writes == [("POST", "/issues", {"title": pu.ISSUE_TITLE, "body": "报告"})]

    def test_updates_only_when_body_changes(self) -> None:
        api = FakeIssues([{"number": 5, "title": pu.ISSUE_TITLE, "body": "报告"}])
        assert pu.sync_issue(api, "o/r", "报告\n") == "#5 内容不变"
        assert pu.sync_issue(api, "o/r", "新报告") == "更新 #5"
        assert api.writes == [("PATCH", "/issues/5", {"body": "新报告"})]

    def test_closes_when_caught_up_and_ignores_pull_requests(self) -> None:
        api = FakeIssues([{"number": 9, "title": pu.ISSUE_TITLE, "pull_request": {}}])
        assert pu.sync_issue(api, "o/r", None) == "无更新"
        api = FakeIssues([{"number": 5, "title": pu.ISSUE_TITLE, "body": "旧"}])
        assert pu.sync_issue(api, "o/r", None) == "已追平，关闭 #5"
        assert api.writes == [("PATCH", "/issues/5", {"state": "closed"})]


if __name__ == "__main__":
    unittest.main()
