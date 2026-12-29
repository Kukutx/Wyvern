#!/usr/bin/env python3
"""检查并应用仓库推荐的安全设置：GitHub 仓库设置里那些没法用仓库文件配置的开关。

只用 Python 标准库，通过已登录的 gh 命令行调用 GitHub 接口，需要仓库管理员权限。
默认只检查并报告；加 --apply 才修改。每一项单独执行，某一项失败不影响其他项。
标为“可选”的项可能需要付费许可，不可用时只提示，不算失败。
Copilot 自动审查按次消耗 Copilot 额度，默认不建，需要时加 --copilot-review。

用法：
  python tools/repo_settings.py              # 只检查
  python tools/repo_settings.py --apply      # 把不符合推荐的项改过来
  python tools/repo_settings.py --repo owner/name
  python tools/repo_settings.py --apply --copilot-review   # 同时建 Copilot 自动审查规则集

退出码：0 表示全部符合（或已改好），1 表示有必选项不符合或修改失败，2 表示 gh 不可用。
"""

from __future__ import annotations

import argparse
import json
import re
import shutil
import subprocess
import sys
from collections.abc import Callable
from dataclasses import dataclass
from typing import Any, ClassVar

# GitHub Actions 这个 GitHub App 的 id，必需状态检查用它限定来源，防止别的应用伪造同名检查
ACTIONS_APP_ID = 15368
# 仓库角色 admin 的 id：规则集允许管理员绕过（单人维护，紧急修复时不被自己的规则卡住）
ADMIN_ROLE_ID = 5

# 每个 PR 都会跑、不受路径过滤影响的检查（security.yml）。按路径触发的项目工作流不能设为必需，
# 否则没改那个项目的 PR 永远等不到这项检查。pip-audit 不放进来：已有依赖新出漏洞且还没有修复版本时，
# 它会卡住所有无关的 PR。名字必须和工作流里的 job name 完全一致。
REQUIRED_CHECKS = (
    "CodeQL (python)",
    "CodeQL (actions)",
    "CodeQL (c-cpp)",
    "Secret scan (gitleaks)",
    "Dependency review",
)

_ADMIN_BYPASS = [{"actor_id": ADMIN_ROLE_ID, "actor_type": "RepositoryRole", "bypass_mode": "always"}]
_DEFAULT_BRANCH = {"ref_name": {"include": ["~DEFAULT_BRANCH"], "exclude": []}}

RULESETS: tuple[tuple[dict[str, Any], bool], ...] = (
    (
        {
            "name": "默认分支保护",
            "target": "branch",
            "enforcement": "active",
            "conditions": _DEFAULT_BRANCH,
            "bypass_actors": _ADMIN_BYPASS,
            "rules": [
                {"type": "deletion"},
                {"type": "non_fast_forward"},
                {
                    "type": "pull_request",
                    "parameters": {
                        # 单人维护：要求走 PR，但不要求别人批准
                        "required_approving_review_count": 0,
                        "dismiss_stale_reviews_on_push": False,
                        "require_code_owner_review": False,
                        "require_last_push_approval": False,
                        "required_review_thread_resolution": False,
                    },
                },
                {
                    "type": "required_status_checks",
                    "parameters": {
                        # 不要求分支先同步 master，否则几个 PR 并行时每合一个其他都要重跑
                        "strict_required_status_checks_policy": False,
                        "required_status_checks": [
                            {"context": name, "integration_id": ACTIONS_APP_ID} for name in REQUIRED_CHECKS
                        ],
                    },
                },
            ],
        },
        False,
    ),
    (
        {
            "name": "代码扫描门槛",
            "target": "branch",
            "enforcement": "active",
            "conditions": _DEFAULT_BRANCH,
            "bypass_actors": _ADMIN_BYPASS,
            "rules": [
                {
                    "type": "code_scanning",
                    "parameters": {
                        "code_scanning_tools": [
                            {
                                "tool": "CodeQL",
                                "security_alerts_threshold": "high_or_higher",
                                "alerts_threshold": "errors",
                            }
                        ]
                    },
                }
            ],
        },
        False,
    ),
)

# 只在加 --copilot-review 时创建：每次审查消耗 Copilot 额度（额度用完时接口返回 402）。
# 只在 PR 开出来（或转为可审查）时审一次，不在每次推送后重审，省额度。
COPILOT_RULESET: dict[str, Any] = {
    "name": "Copilot 自动审查",
    "target": "branch",
    "enforcement": "active",
    "conditions": _DEFAULT_BRANCH,
    "rules": [
        {
            "type": "copilot_code_review",
            "parameters": {"review_on_push": False, "review_draft_pull_requests": False},
        }
    ],
}

# security_and_analysis 里的开关：(键名, 说明, 是否可选)
SECURITY_ANALYSIS = (
    ("secret_scanning", "密钥扫描", False),
    ("secret_scanning_push_protection", "密钥推送保护（推送含密钥的提交时直接拒绝）", False),
    ("secret_scanning_non_provider_patterns", "密钥扫描：非服务商格式（私钥、连接串等）", True),
    ("secret_scanning_validity_checks", "密钥扫描：检查泄露的密钥是否仍有效", True),
    ("secret_scanning_ai_detection", "密钥扫描：AI 识别通用口令（Copilot secret scanning）", True),
)


class GhError(RuntimeError):
    pass


@dataclass
class Response:
    status: int
    data: Any

    @property
    def ok(self) -> bool:
        return 200 <= self.status < 300

    @property
    def message(self) -> str:
        if isinstance(self.data, dict) and self.data.get("message"):
            return f"HTTP {self.status}：{self.data['message']}"
        return f"HTTP {self.status}"


Runner = Callable[[list[str], bytes | None], tuple[int, bytes, bytes]]


def _run(args: list[str], stdin: bytes | None) -> tuple[int, bytes, bytes]:
    proc = subprocess.run(args, input=stdin, capture_output=True, check=False)  # noqa: S603 参数是固定的 gh 命令
    return proc.returncode, proc.stdout, proc.stderr


def parse_include_output(raw: bytes) -> Response:
    """解析 `gh api --include` 的输出：状态行、响应头、空行、正文。"""
    text = raw.decode("utf-8", errors="replace").replace("\r\n", "\n")
    head, _, body = text.partition("\n\n")
    match = re.match(r"HTTP/[\d.]+ (\d{3})", head)
    if not match:
        raise GhError(f"无法解析 gh 的输出：{head[:200]!r}")
    body = body.strip()
    data: Any = None
    if body:
        try:
            data = json.loads(body)
        except json.JSONDecodeError:
            data = body
    return Response(int(match.group(1)), data)


class Gh:
    def __init__(self, repo: str, runner: Runner = _run) -> None:
        self.repo = repo
        self._runner = runner

    def api(self, method: str, path: str, body: Any = None) -> Response:
        args = ["gh", "api", "--include", "--method", method, path.format(repo=self.repo)]
        stdin = None
        if body is not None:
            args += ["--input", "-"]
            stdin = json.dumps(body, ensure_ascii=False).encode("utf-8")
        code, out, err = self._runner(args, stdin)
        if not out.strip():
            raise GhError(err.decode("utf-8", errors="replace").strip() or f"gh 退出码 {code}")
        return parse_include_output(out)


@dataclass
class Result:
    name: str
    # needs-change 和 failed 算“需要处理”；可选项没开是 optional-off，不可用是 unavailable，都不算
    state: str  # ok | changed | needs-change | optional-off | failed | unavailable | manual
    detail: str = ""

    LABELS: ClassVar[dict[str, str]] = {
        "ok": "已符合",
        "changed": "已修改",
        "needs-change": "需修改",
        "optional-off": "可选，未开",
        "failed": "失败",
        "unavailable": "不可用",
        "manual": "手动确认",
    }

    def line(self) -> str:
        tail = f" —— {self.detail}" if self.detail else ""
        return f"[{self.LABELS[self.state]}] {self.name}{tail}"


def _fail(name: str, resp: Response, optional: bool) -> Result:
    return Result(name, "unavailable" if optional else "failed", resp.message)


def check_toggle(gh: Gh, name: str, path: str, apply: bool, enabled: Callable[[Response], bool | None]) -> Result:
    """GET 读状态，没开就 PUT 打开。enabled 返回 None 表示读不出来。"""
    resp = gh.api("GET", path)
    state = enabled(resp)
    if state is None:
        return _fail(name, resp, False)
    if state:
        return Result(name, "ok")
    if not apply:
        return Result(name, "needs-change", "未开启")
    put = gh.api("PUT", path)
    return Result(name, "changed", "已开启") if put.ok else _fail(name, put, False)


def _json_flag(resp: Response) -> bool | None:
    return bool(resp.data.get("enabled")) if resp.ok and isinstance(resp.data, dict) else None


def _no_content_flag(resp: Response) -> bool | None:
    # 开着返回 204，关着返回 404
    if resp.status == 204:
        return True
    if resp.status == 404:
        return False
    return None


def check_security_analysis(gh: Gh, apply: bool) -> list[Result]:
    resp = gh.api("GET", "repos/{repo}")
    saa = resp.data.get("security_and_analysis") if resp.ok and isinstance(resp.data, dict) else None
    if not isinstance(saa, dict):
        detail = "读不到 security_and_analysis（gh 登录的账号要有仓库管理员权限）" if resp.ok else resp.message
        return [Result(label, "failed", detail) for _, label, _ in SECURITY_ANALYSIS]
    results = []
    for key, label, optional in SECURITY_ANALYSIS:
        if (saa.get(key) or {}).get("status") == "enabled":
            results.append(Result(label, "ok"))
            continue
        if not apply:
            results.append(Result(label, "optional-off" if optional else "needs-change", "未开启"))
            continue
        patch = gh.api("PATCH", "repos/{repo}", {"security_and_analysis": {key: {"status": "enabled"}}})
        if not patch.ok:
            results.append(_fail(label, patch, optional))
            continue
        after = (patch.data.get("security_and_analysis") or {}) if isinstance(patch.data, dict) else {}
        if (after.get(key) or {}).get("status") == "enabled":
            results.append(Result(label, "changed", "已开启"))
        else:
            state = "unavailable" if optional else "failed"
            detail = (
                "接口接受了请求但状态没变：需要 GitHub Secret Protection 许可，个人账号没有时属正常"
                if optional
                else "接口接受了请求但状态没变，可能需要付费许可"
            )
            results.append(Result(label, state, detail))
    return results


def check_actions_token(gh: Gh, apply: bool) -> Result:
    name = "工作流默认令牌只读，且不能批准 PR"
    path = "repos/{repo}/actions/permissions/workflow"
    want = {"default_workflow_permissions": "read", "can_approve_pull_request_reviews": False}
    resp = gh.api("GET", path)
    if not resp.ok or not isinstance(resp.data, dict):
        return _fail(name, resp, False)
    if all(resp.data.get(k) == v for k, v in want.items()):
        return Result(name, "ok")
    if not apply:
        return Result(name, "needs-change", f"当前 {resp.data.get('default_workflow_permissions')}")
    put = gh.api("PUT", path, want)
    return Result(name, "changed", "已改为只读") if put.ok else _fail(name, put, False)


def check_default_setup(gh: Gh, apply: bool) -> Result:
    # security.yml 用的是 CodeQL 高级配置；默认配置打开时，高级配置上传的结果会被拒收
    name = "CodeQL 默认配置保持关闭（用 security.yml 的高级配置）"
    path = "repos/{repo}/code-scanning/default-setup"
    resp = gh.api("GET", path)
    if not resp.ok or not isinstance(resp.data, dict):
        return _fail(name, resp, False)
    if resp.data.get("state") != "configured":
        return Result(name, "ok")
    if not apply:
        return Result(name, "needs-change", "默认配置开着")
    patch = gh.api("PATCH", path, {"state": "not-configured"})
    return Result(name, "changed", "已关闭默认配置") if patch.ok else _fail(name, patch, False)


def check_delete_branch(gh: Gh, apply: bool) -> Result:
    name = "PR 合并后自动删除分支"
    resp = gh.api("GET", "repos/{repo}")
    if not resp.ok or not isinstance(resp.data, dict):
        return _fail(name, resp, False)
    if resp.data.get("delete_branch_on_merge"):
        return Result(name, "ok")
    if not apply:
        return Result(name, "needs-change", "未开启")
    patch = gh.api("PATCH", "repos/{repo}", {"delete_branch_on_merge": True})
    return Result(name, "changed", "已开启") if patch.ok else _fail(name, patch, False)


def is_subset(want: Any, have: Any) -> bool:
    """want 里的每个字段 have 里都有且相同；列表按顺序逐项比较（接口返回的列表可能带额外默认字段）。"""
    if isinstance(want, dict):
        return isinstance(have, dict) and all(k in have and is_subset(v, have[k]) for k, v in want.items())
    if isinstance(want, list):
        if not isinstance(have, list) or len(want) != len(have):
            return False
        return all(any(is_subset(w, h) for h in have) for w in want)
    return bool(want == have)


def check_rulesets(gh: Gh, apply: bool, copilot: bool = False) -> list[Result]:
    specs = list(RULESETS) + ([(COPILOT_RULESET, True)] if copilot else [])
    listing = gh.api("GET", "repos/{repo}/rulesets?includes_parents=false&per_page=100")
    if not listing.ok or not isinstance(listing.data, list):
        return [_fail(f"规则集：{spec['name']}", listing, optional) for spec, optional in specs]
    existing = {item.get("name"): item.get("id") for item in listing.data if isinstance(item, dict)}
    results = []
    if not copilot:
        name = f"规则集：{COPILOT_RULESET['name']}（可选）"
        if COPILOT_RULESET["name"] in existing:
            results.append(Result(name, "ok", "已存在；没加 --copilot-review，不检查内容"))
        else:
            results.append(
                Result(name, "optional-off", "默认不建：每次审查消耗 Copilot 额度，需要时加 --copilot-review")
            )
    for spec, optional in specs:
        name = f"规则集：{spec['name']}" + ("（可选）" if optional else "")
        ruleset_id = existing.get(spec["name"])
        if ruleset_id is not None:
            current = gh.api("GET", f"repos/{{repo}}/rulesets/{ruleset_id}")
            if not current.ok:
                results.append(_fail(name, current, optional))
                continue
            if is_subset(spec, current.data):
                results.append(Result(name, "ok"))
                continue
            if not apply:
                results.append(Result(name, "optional-off" if optional else "needs-change", "内容和推荐不一致"))
                continue
            resp = gh.api("PUT", f"repos/{{repo}}/rulesets/{ruleset_id}", spec)
            results.append(Result(name, "changed", "已更新") if resp.ok else _fail(name, resp, optional))
            continue
        if not apply:
            results.append(Result(name, "optional-off" if optional else "needs-change", "还没有"))
            continue
        resp = gh.api("POST", "repos/{repo}/rulesets", spec)
        results.append(Result(name, "changed", "已创建") if resp.ok else _fail(name, resp, optional))
    return results


MANUAL = (
    Result(
        "Copilot Autofix（CodeQL 告警附带修复建议）",
        "manual",
        "Settings → Advanced Security → Copilot Autofix 应为开启；没有找到仓库级接口，脚本无法检查",
    ),
)


def run_all(gh: Gh, apply: bool, copilot: bool = False) -> list[Result]:
    results: list[Result] = []
    steps: list[Callable[[], list[Result]]] = [
        lambda: [check_toggle(gh, "私密漏洞报告", "repos/{repo}/private-vulnerability-reporting", apply, _json_flag)],
        lambda: [check_toggle(gh, "Dependabot 告警", "repos/{repo}/vulnerability-alerts", apply, _no_content_flag)],
        # 安全更新依赖告警，所以排在告警后面
        lambda: [
            check_toggle(
                gh, "Dependabot 安全更新（自动开修复 PR）", "repos/{repo}/automated-security-fixes", apply, _json_flag
            )
        ],
        lambda: check_security_analysis(gh, apply),
        lambda: [check_actions_token(gh, apply)],
        lambda: [check_default_setup(gh, apply)],
        lambda: [check_delete_branch(gh, apply)],
        lambda: check_rulesets(gh, apply, copilot),
    ]
    for step in steps:
        try:
            results.extend(step())
        except GhError as exc:
            results.append(Result("调用 gh", "failed", str(exc)))
    results.extend(MANUAL)
    return results


def repo_from_remote(runner: Runner = _run) -> str | None:
    code, out, _ = runner(["git", "remote", "get-url", "origin"], None)
    if code != 0:
        return None
    match = re.search(r"github\.com[:/]([^/\s]+/[^/\s]+?)(?:\.git)?/?$", out.decode().strip())
    return match.group(1) if match else None


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--apply", action="store_true", help="把不符合推荐的项改过来（默认只检查）")
    parser.add_argument("--repo", help="owner/name，默认取 git remote origin")
    parser.add_argument(
        "--copilot-review", action="store_true", help="同时检查或创建 Copilot 自动审查规则集（消耗 Copilot 额度）"
    )
    args = parser.parse_args(argv)

    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8")  # Windows 控制台默认编码可能不是 UTF-8
    if shutil.which("gh") is None:
        print("找不到 gh 命令行：先安装 GitHub CLI 并运行 gh auth login")
        return 2
    repo = args.repo or repo_from_remote()
    if not repo:
        print("认不出仓库，用 --repo owner/name 指定")
        return 2

    print(f"仓库 {repo}，{'检查并修改' if args.apply else '只检查'}\n")
    results = run_all(Gh(repo), args.apply, args.copilot_review)
    for result in results:
        print(result.line())
    bad = [r for r in results if r.state in ("failed", "needs-change")]
    print(f"\n共 {len(results)} 项，{len(bad)} 项需要处理。")
    if bad and not args.apply:
        print("加 --apply 修改。")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
