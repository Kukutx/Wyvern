"""tools/repo_settings.py：用假的 gh 模拟 GitHub 接口，检查“只读报告”和“--apply 修改”的行为。"""

from __future__ import annotations

import copy
import importlib.util
import json
import sys
import unittest
from pathlib import Path
from typing import Any

TOOLS = Path(__file__).resolve().parent.parent
spec = importlib.util.spec_from_file_location("repo_settings", TOOLS / "repo_settings.py")
assert spec is not None
rs = importlib.util.module_from_spec(spec)
sys.modules[spec.name] = rs  # dataclass 需要在 sys.modules 里找到所在模块
assert spec.loader is not None
spec.loader.exec_module(rs)

REPO = "owner/name"


def http(status: int, data: Any = None) -> bytes:
    reason = {200: "OK", 201: "Created", 204: "No Content", 404: "Not Found", 422: "Unprocessable"}.get(status, "X")
    body = "" if data is None else json.dumps(data, ensure_ascii=False)
    return f"HTTP/2.0 {status} {reason}\r\nContent-Type: application/json\r\n\r\n{body}".encode()


class FakeGitHub:
    """按路径保存仓库设置的内存模型，响应 gh api --include 的调用。"""

    def __init__(self) -> None:
        self.pvr = False
        self.alerts = False
        self.fixes = False
        self.saa = {key: {"status": "disabled"} for key, _, _ in rs.SECURITY_ANALYSIS}
        self.licensed = {"secret_scanning", "secret_scanning_push_protection"}
        self.workflow = {"default_workflow_permissions": "write", "can_approve_pull_request_reviews": True}
        self.default_setup = "not-configured"
        self.delete_branch = False
        self.rulesets: dict[int, dict[str, Any]] = {}
        self.reject_rule_types: set[str] = set()
        self.calls: list[tuple[str, str, Any]] = []

    def repo_json(self) -> dict[str, Any]:
        return {"security_and_analysis": copy.deepcopy(self.saa), "delete_branch_on_merge": self.delete_branch}

    def __call__(self, args: list[str], stdin: bytes | None) -> tuple[int, bytes, bytes]:
        assert args[:4] == ["gh", "api", "--include", "--method"]
        method, path = args[4], args[5]
        body = json.loads(stdin.decode()) if stdin else None
        self.calls.append((method, path, body))
        out = self.handle(method, path.removeprefix(f"repos/{REPO}"), body)
        return (0 if b" 2" in out[:13] else 1), out, b""

    def handle(self, method: str, path: str, body: Any) -> bytes:
        if path == "/private-vulnerability-reporting":
            if method == "PUT":
                self.pvr = True
                return http(204)
            return http(200, {"enabled": self.pvr})
        if path == "/vulnerability-alerts":
            if method == "PUT":
                self.alerts = True
                return http(204)
            return http(204 if self.alerts else 404, None if self.alerts else {"message": "Not Found"})
        if path == "/automated-security-fixes":
            if method == "PUT":
                if not self.alerts:
                    return http(422, {"message": "需要先开 Dependabot 告警"})
                self.fixes = True
                return http(204)
            return http(200, {"enabled": self.fixes, "paused": False})
        if path == "":
            if method == "PATCH":
                for key, value in (body.get("security_and_analysis") or {}).items():
                    if key in self.licensed:  # 没许可的开关：接口接受但静默不生效
                        self.saa[key] = value
                if "delete_branch_on_merge" in body:
                    self.delete_branch = body["delete_branch_on_merge"]
            return http(200, self.repo_json())
        if path == "/actions/permissions/workflow":
            if method == "PUT":
                self.workflow = body
                return http(204)
            return http(200, self.workflow)
        if path == "/code-scanning/default-setup":
            if method == "PATCH":
                self.default_setup = body["state"]
                return http(202, {})
            return http(200, {"state": self.default_setup})
        if path.startswith("/rulesets"):
            return self.handle_rulesets(method, path, body)
        return http(404, {"message": "Not Found"})

    def handle_rulesets(self, method: str, path: str, body: Any) -> bytes:
        if method == "GET" and path.startswith("/rulesets?"):
            return http(200, [{"id": i, "name": r["name"]} for i, r in self.rulesets.items()])
        if method == "POST":
            if any(rule["type"] in self.reject_rule_types for rule in body["rules"]):
                return http(422, {"message": "Invalid rule"})
            new_id = len(self.rulesets) + 1
            # 真实接口返回时会补上默认字段，比较时要能容忍
            stored = copy.deepcopy(body) | {"id": new_id, "source_type": "Repository"}
            for rule in stored["rules"]:
                if rule["type"] == "pull_request":
                    rule["parameters"]["allowed_merge_methods"] = ["merge", "squash", "rebase"]
            self.rulesets[new_id] = stored
            return http(201, stored)
        ruleset_id = int(path.rsplit("/", 1)[1])
        if method == "PUT":
            self.rulesets[ruleset_id] = copy.deepcopy(body) | {"id": ruleset_id}
            return http(200, self.rulesets[ruleset_id])
        return http(200, self.rulesets[ruleset_id])


def states(results: list[Any]) -> dict[str, str]:
    return {r.name: r.state for r in results}


class RepoSettingsTest(unittest.TestCase):
    def setUp(self) -> None:
        self.fake = FakeGitHub()
        self.gh = rs.Gh(REPO, runner=self.fake)

    def test_check_only_reports_and_changes_nothing(self) -> None:
        results = rs.run_all(self.gh, apply=False)
        assert all(method == "GET" for method, _, _ in self.fake.calls)
        assert states(results)["私密漏洞报告"] == "needs-change"
        assert states(results)["规则集：默认分支保护"] == "needs-change"
        assert states(results)["Copilot Autofix（CodeQL 告警附带修复建议）"] == "manual"
        # 可选项没开只提示，不算需要处理
        assert states(results)["规则集：Copilot 自动审查（可选）"] == "optional-off"
        assert states(results)["密钥扫描：AI 识别通用口令（Copilot secret scanning）"] == "optional-off"

    def test_apply_then_check_is_clean(self) -> None:
        applied = states(rs.run_all(self.gh, apply=True))
        assert applied["私密漏洞报告"] == "changed"
        assert applied["Dependabot 安全更新（自动开修复 PR）"] == "changed"
        assert applied["密钥推送保护（推送含密钥的提交时直接拒绝）"] == "changed"
        # 没许可的可选项：接口接受但没生效，算“不可用”而不是失败
        assert applied["密钥扫描：检查泄露的密钥是否仍有效"] == "unavailable"
        # 默认不建 Copilot 审查规则集（消耗额度）
        assert applied["规则集：Copilot 自动审查（可选）"] == "optional-off"
        assert all(r["name"] != "Copilot 自动审查" for r in self.fake.rulesets.values())
        assert applied["规则集：默认分支保护"] == "changed"
        assert self.fake.workflow["default_workflow_permissions"] == "read"
        assert self.fake.delete_branch

        self.fake.calls.clear()
        again = rs.run_all(self.gh, apply=True)
        writes = [(m, p) for m, p, _ in self.fake.calls if m != "GET"]
        # 第二次只会重试不可用的可选项，必选项全部已符合，不再写入
        assert all("rulesets" in p or p == f"repos/{REPO}" for _, p in writes), writes
        assert not [r for r in again if r.state in ("failed", "needs-change")]

    def test_codeql_default_setup_is_turned_off(self) -> None:
        # 默认配置开着时，security.yml 的高级配置上传结果会被拒收
        self.fake.default_setup = "configured"
        assert rs.check_default_setup(self.gh, apply=False).state == "needs-change"
        assert rs.check_default_setup(self.gh, apply=True).state == "changed"
        assert self.fake.default_setup == "not-configured"
        assert rs.check_default_setup(self.gh, apply=False).state == "ok"

    def test_copilot_review_only_with_flag(self) -> None:
        self.fake.reject_rule_types = {"copilot_code_review"}  # 额度用完时接口返回 402/422
        results = states(rs.check_rulesets(self.gh, apply=True, copilot=True))
        assert results["规则集：Copilot 自动审查（可选）"] == "unavailable"
        assert results["规则集：默认分支保护"] == "changed"

        self.fake.reject_rule_types = set()
        results = states(rs.check_rulesets(self.gh, apply=True, copilot=True))
        assert results["规则集：Copilot 自动审查（可选）"] == "changed"
        copilot = next(r for r in self.fake.rulesets.values() if r["name"] == "Copilot 自动审查")
        assert copilot["rules"][0]["parameters"]["review_on_push"] is False  # 只在开 PR 时审一次

        # 建好之后不加参数运行：报告已存在，不去动它
        results = states(rs.check_rulesets(self.gh, apply=True))
        assert results["规则集：Copilot 自动审查（可选）"] == "ok"

    def test_ruleset_drift_is_updated_in_place(self) -> None:
        rs.run_all(self.gh, apply=True)
        protect_id = next(i for i, r in self.fake.rulesets.items() if r["name"] == "默认分支保护")
        self.fake.rulesets[protect_id]["rules"] = [{"type": "deletion"}]
        assert states(rs.check_rulesets(self.gh, apply=False))["规则集：默认分支保护"] == "needs-change"
        assert states(rs.check_rulesets(self.gh, apply=True))["规则集：默认分支保护"] == "changed"
        assert len(self.fake.rulesets[protect_id]["rules"]) == 4

    def test_required_checks_use_actions_app(self) -> None:
        protect = rs.RULESETS[0][0]
        checks = next(r for r in protect["rules"] if r["type"] == "required_status_checks")
        contexts = checks["parameters"]["required_status_checks"]
        assert {c["integration_id"] for c in contexts} == {rs.ACTIONS_APP_ID}
        assert "Secret scan (gitleaks)" in [c["context"] for c in contexts]

    def test_required_checks_match_security_workflow(self) -> None:
        # 必需检查的名字必须和 security.yml 里的 job name 一致，否则 PR 会一直等一个不存在的检查
        workflow = (TOOLS.parent / ".github" / "workflows" / "security.yml").read_text(encoding="utf-8")
        names = {line.split("name:", 1)[1].strip() for line in workflow.splitlines() if line.startswith("    name:")}
        languages = workflow.split("language:", 1)[1].split("\n", 1)[0]
        expanded = set()
        for name in names:
            if "${{ matrix.language }}" in name:
                for lang in languages.strip(" []").split(","):
                    expanded.add(name.replace("${{ matrix.language }}", lang.strip()))
            else:
                expanded.add(name)
        for check in rs.REQUIRED_CHECKS:
            assert check in expanded

    def test_unreadable_security_analysis_is_reported(self) -> None:
        def no_admin(args: list[str], stdin: bytes | None) -> tuple[int, bytes, bytes]:
            return 0, http(200, {"security_and_analysis": None}), b""

        results = rs.check_security_analysis(rs.Gh(REPO, runner=no_admin), apply=True)
        assert all(r.state == "failed" and "管理员" in r.detail for r in results)

    def test_gh_failure_without_output_does_not_abort(self) -> None:
        def broken(args: list[str], stdin: bytes | None) -> tuple[int, bytes, bytes]:
            return 1, b"", b"gh: not logged in"

        results = rs.run_all(rs.Gh(REPO, runner=broken), apply=False)
        assert "not logged in" in results[0].detail
        assert results[-1].state == "manual"

    def test_parse_include_output(self) -> None:
        resp = rs.parse_include_output(b'HTTP/1.1 403 Forbidden\nX: y\n\n{"message": "nope"}')
        assert (resp.status, resp.ok, resp.message) == (403, False, "HTTP 403：nope")
        assert rs.parse_include_output(b"HTTP/2.0 204 No Content\r\n\r\n").data is None
        with self.assertRaises(rs.GhError):  # noqa: PT027 tools/tests 要能用 unittest 直接跑，不依赖 pytest
            rs.parse_include_output(b"garbage")

    def test_is_subset(self) -> None:
        assert rs.is_subset({"a": [{"x": 1}]}, {"a": [{"x": 1, "y": 2}], "b": 3})
        assert not rs.is_subset({"a": [{"x": 1}]}, {"a": [{"x": 1}, {"x": 2}]})
        assert not rs.is_subset({"a": 1}, {})

    def test_repo_from_remote(self) -> None:
        for url in (
            "https://github.com/Kukutx/Wyvern.git",
            "git@github.com:Kukutx/Wyvern.git",
            "https://github.com/Kukutx/Wyvern",
        ):
            assert rs.repo_from_remote(lambda a, s, u=url: (0, u.encode() + b"\n", b"")) == "Kukutx/Wyvern"
        assert rs.repo_from_remote(lambda a, s: (128, b"", b"no remote")) is None


if __name__ == "__main__":
    unittest.main()
