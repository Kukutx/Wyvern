#!/usr/bin/env python3
"""查 PlatformIO 开发板平台和库有没有新版本（Dependabot 不支持 PlatformIO，用它补上）。

扫描仓库里所有 platformio.ini 和 templates/boards.json：
- 固定了确切版本的平台（如 espressif32@9.0.0）：注册表有更高版本就列出；写成 ^ 范围的（如 native@^1.2.1）按库的规则；
- 库（如 links2004/WebSockets@^2.6.1）：只在出了新的大版本时列出，同一大版本内 PlatformIO 自己会取最新；
- 固定到 GitHub 提交的平台（如 Pico 的 ...platform-raspberrypi.git#<sha>）：默认分支有新提交就列出。
没写版本或指向浮动地址的平台不检查。

只用 Python 标准库。
  python tools/pio_updates.py                    # 打印报告
  python tools/pio_updates.py --summary FILE     # 同时追加到文件（CI 里给 $GITHUB_STEP_SUMMARY）
  python tools/pio_updates.py --issue            # 在仓库里开或更新一个 issue，追平后自动关闭
                                                 # （需要环境变量 GH_TOKEN 和 GITHUB_REPOSITORY）
退出码：有查询失败时为 1，否则 0（有没有新版本都是 0）。
"""

from __future__ import annotations

import argparse
import json
import os
import re
import subprocess
import sys
import urllib.parse
import urllib.request
from collections.abc import Callable, Iterable
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

ROOT = Path(__file__).resolve().parent.parent
REGISTRY = "https://api.registry.platformio.org/v3/packages"
GITHUB_API = "https://api.github.com"
ISSUE_TITLE = "PlatformIO 平台和库有新版本"
USER_AGENT = "wyvern-pio-updates"

Fetch = Callable[[str], Any]  # 传入 URL，返回解析后的 JSON


@dataclass
class Dep:
    kind: str  # platform | library | git
    owner: str
    name: str
    spec: str  # 版本约束原文（"9.0.0"、"^2.6.1"）或提交 sha
    files: set[str] = field(default_factory=set)

    @property
    def key(self) -> tuple[str, str, str, str]:
        return (self.kind, self.owner.lower(), self.name.lower(), self.spec)

    @property
    def label(self) -> str:
        return f"{self.owner}/{self.name}"


@dataclass
class Row:
    dep: Dep
    latest: str | None = None
    error: str | None = None

    @property
    def outdated(self) -> bool:
        return self.latest is not None and is_outdated(self.dep, self.latest)


def version_tuple(text: str) -> tuple[int, ...]:
    return tuple(int(part) for part in re.findall(r"\d+", text)[:3])


def is_outdated(dep: Dep, latest: str) -> bool:
    if dep.kind == "git":
        return not latest.startswith(dep.spec) and not dep.spec.startswith(latest)
    spec = dep.spec
    current = version_tuple(spec)
    new = version_tuple(latest)
    if not current or not new:
        return False
    if spec.startswith("^"):
        # 和 semver 一致：^0.y.z 只在 0.y 范围内自动升级
        width = 2 if current[0] == 0 else 1
        return new[:width] > current[:width]
    if spec.startswith("~"):
        return new[:2] > current[:2]
    return new > current


def parse_platform(value: str) -> Dep | None:
    value = value.strip()
    git = re.fullmatch(r"https://github\.com/([^/\s]+)/([^/\s#]+?)(?:\.git)?#([0-9a-f]{7,40})", value)
    if git:
        return Dep("git", git.group(1), git.group(2), git.group(3))
    if "://" in value or value == "native":
        return None
    match = re.fullmatch(r"(?:([\w.-]+)/)?([\w.-]+)\s*@\s*(\S+)", value)
    if not match or not re.fullmatch(r"[\^~]?\d+(\.\d+)*", match.group(3)):
        return None  # 没写版本或版本写法认不出，不检查
    return Dep("platform", match.group(1) or "platformio", match.group(2), match.group(3))


def parse_library(value: str) -> Dep | None:
    match = re.fullmatch(r"([\w.-]+)/([\w.-]+)\s*@\s*([\^~]?\d+(?:\.\d+)*)", value.strip())
    return Dep("library", match.group(1), match.group(2), match.group(3)) if match else None


def scan_ini(text: str) -> Iterable[tuple[str, str]]:
    """逐个给出 (键, 值)，处理 lib_deps 这类多行值和行尾 ; 注释。"""
    key = None
    for raw in text.splitlines():
        line = re.split(r"\s;", raw, maxsplit=1)[0].rstrip()
        if not line.strip() or line.lstrip().startswith((";", "#", "[")):
            key = None if line.lstrip().startswith("[") else key
            continue
        if raw[:1].isspace() and key:
            yield key, line.strip()
            continue
        name, sep, value = line.partition("=")
        if not sep:
            key = None
            continue
        key = name.strip()
        if value.strip():
            yield key, value.strip()


def collect(root: Path = ROOT) -> list[Dep]:
    found: dict[tuple[str, str, str, str], Dep] = {}

    def add(dep: Dep | None, where: str) -> None:
        if dep is None:
            return
        found.setdefault(dep.key, dep).files.add(where)

    for path in tracked_files(root, "platformio.ini"):
        rel = path.relative_to(root).as_posix()
        for key, value in scan_ini(path.read_text(encoding="utf-8")):
            if "{{" in value:
                continue  # 模板占位符
            if key == "platform":
                add(parse_platform(value), rel)
            elif key == "lib_deps":
                add(parse_library(value), rel)
    boards = root / "templates" / "boards.json"
    if boards.is_file():
        for preset in json.loads(boards.read_text(encoding="utf-8")).values():
            if isinstance(preset, dict) and isinstance(preset.get("platform"), str):
                add(parse_platform(preset["platform"]), "templates/boards.json")
    return sorted(found.values(), key=lambda d: (d.kind, d.label.lower(), d.spec))


def tracked_files(root: Path, name: str) -> list[Path]:
    try:
        out = subprocess.run(  # noqa: S603 固定的 git 命令
            ["git", "ls-files", "-z", f"*{name}"],  # noqa: S607 依赖 PATH 里的 git
            cwd=root,
            capture_output=True,
            check=True,
        ).stdout
        return [root / p for p in out.decode().split("\0") if p and p.rsplit("/", 1)[-1] == name]
    except (OSError, subprocess.CalledProcessError):
        return sorted(p for p in root.rglob(name) if ".pio" not in p.parts)


def http_json(url: str, token: str | None = None, method: str = "GET", body: Any = None) -> Any:
    if not url.startswith("https://"):
        raise ValueError(url)
    headers = {"User-Agent": USER_AGENT, "Accept": "application/json"}
    if token:
        headers["Authorization"] = f"Bearer {token}"
    data = None
    if body is not None:
        data = json.dumps(body, ensure_ascii=False).encode("utf-8")
        headers["Content-Type"] = "application/json"
    req = urllib.request.Request(url, data=data, headers=headers, method=method)  # noqa: S310 上面只允许 https
    with urllib.request.urlopen(req, timeout=30) as resp:  # noqa: S310 同上
        raw = resp.read()
    return json.loads(raw) if raw else None


def latest_registry_version(data: Any) -> str:
    """注册表 v3 的包信息：version 是最新版；没有时退回 versions 列表里最大的。"""
    if isinstance(data, dict):
        version = data.get("version")
        if isinstance(version, dict) and isinstance(version.get("name"), str):
            return str(version["name"])
        names: list[str] = []
        for item in data.get("versions") or []:
            name = item.get("name") if isinstance(item, dict) else None
            if isinstance(name, str) and version_tuple(name):
                names.append(name)
        if names:
            return max(names, key=version_tuple)
    raise ValueError("注册表返回里没有版本号")


def check(deps: list[Dep], registry: Fetch, github: Fetch) -> list[Row]:
    rows = []
    for dep in deps:
        row = Row(dep)
        try:
            if dep.kind == "git":
                commits = github(f"{GITHUB_API}/repos/{dep.owner}/{dep.name}/commits?per_page=1")
                row.latest = commits[0]["sha"]
            else:
                kind = "platform" if dep.kind == "platform" else "library"
                url = f"{REGISTRY}/{urllib.parse.quote(dep.owner)}/{kind}/{urllib.parse.quote(dep.name)}"
                row.latest = latest_registry_version(registry(url))
        except Exception as exc:  # noqa: BLE001 单个依赖查询失败只记进报告，不中断其他依赖
            row.error = f"{type(exc).__name__}: {exc}"
        rows.append(row)
    return rows


def render(rows: list[Row]) -> str:
    outdated = [r for r in rows if r.outdated]
    errors = [r for r in rows if r.error]
    lines = [f"共检查 {len(rows)} 项，{len(outdated)} 项有新版本，{len(errors)} 项查询失败。", ""]
    if outdated:
        lines += ["| 依赖 | 类型 | 当前 | 最新 | 用到的文件 |", "|---|---|---|---|---|"]
        for row in outdated:
            dep = row.dep
            latest = row.latest or ""
            if dep.kind == "git":
                current = f"`{dep.spec[:10]}`"
                latest = f"[`{latest[:10]}`](https://github.com/{dep.owner}/{dep.name}/compare/{dep.spec}...{latest})"
            else:
                current, latest = f"`{dep.spec}`", f"`{latest}`"
            kind = {"platform": "平台", "library": "库（新大版本）", "git": "平台（GitHub 提交）"}[dep.kind]
            files = "<br>".join(f"`{f}`" for f in sorted(dep.files))
            lines.append(f"| {dep.label} | {kind} | {current} | {latest} | {files} |")
        lines += [
            "",
            "平台全仓库用同一个确切版本：升级时 `templates/boards.json` 和表里所有 `platformio.ini` 一起改，"
            "推上去看 CI 全绿；核心大版本升级（例如 Arduino ESP32 3.x → 4.x）先读发行说明，OTA、看门狗等行为可能变化。",
            "",
        ]
    fresh = [r for r in rows if r.latest is not None and not r.outdated]
    if fresh:
        items = "、".join(f"{r.dep.label} {r.dep.spec[:10]}（最新 {(r.latest or '')[:10]}）" for r in fresh)
        lines.append(f"已是最新：{items}")
    for row in errors:
        lines.append(f"- 查询失败：{row.dep.label}（{row.dep.spec}）—— {row.error}")
    return "\n".join(lines).rstrip() + "\n"


def sync_issue(api: Callable[[str, str, Any], Any], repo: str, body: str | None) -> str:
    """有更新时开或更新 issue，没有更新时关闭已开的那个。返回做了什么。"""
    query = urllib.parse.urlencode({"state": "open", "creator": "github-actions[bot]", "per_page": 100})
    issues = api("GET", f"{GITHUB_API}/repos/{repo}/issues?{query}", None) or []
    existing = next((i for i in issues if i.get("title") == ISSUE_TITLE and "pull_request" not in i), None)
    if body is None:
        if existing is None:
            return "无更新"
        api("PATCH", f"{GITHUB_API}/repos/{repo}/issues/{existing['number']}", {"state": "closed"})
        return f"已追平，关闭 #{existing['number']}"
    if existing is None:
        created = api("POST", f"{GITHUB_API}/repos/{repo}/issues", {"title": ISSUE_TITLE, "body": body})
        return f"新建 #{created['number']}"
    if (existing.get("body") or "").strip() == body.strip():
        return f"#{existing['number']} 内容不变"
    api("PATCH", f"{GITHUB_API}/repos/{repo}/issues/{existing['number']}", {"body": body})
    return f"更新 #{existing['number']}"


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--summary", type=Path, help="把报告追加到这个文件")
    parser.add_argument("--issue", action="store_true", help="同步到仓库 issue（需要 GH_TOKEN、GITHUB_REPOSITORY）")
    args = parser.parse_args(argv)
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8")

    token = os.environ.get("GH_TOKEN") or os.environ.get("GITHUB_TOKEN")
    rows = check(collect(), http_json, lambda url: http_json(url, token))
    report = render(rows)
    print(report)
    if args.summary:
        with args.summary.open("a", encoding="utf-8") as fh:
            fh.write(f"## {ISSUE_TITLE}\n\n{report}")
    if args.issue:
        repo = os.environ.get("GITHUB_REPOSITORY")
        if not token or not repo:
            print("--issue 需要环境变量 GH_TOKEN 和 GITHUB_REPOSITORY")
            return 1
        outdated = any(r.outdated for r in rows)
        if outdated or not any(r.error for r in rows):  # 查询失败又没查到更新时不动 issue，免得误关
            body = f"由 `tools/pio_updates.py` 每周自动生成，追平后自动关闭。\n\n{report}" if outdated else None
            print(sync_issue(lambda m, u, b: http_json(u, token, m, b), repo, body))
    return 1 if any(r.error for r in rows) else 0


if __name__ == "__main__":
    sys.exit(main())
