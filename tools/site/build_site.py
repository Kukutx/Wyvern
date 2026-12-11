#!/usr/bin/env python3
"""把仓库里的文档汇成一个 MkDocs 站点：通用文档、三语 README、每个项目的说明和路线图。

只用 Python 标准库；生成的是站点源文件，再交给 MkDocs 构建：

    python tools/site/build_site.py                       # 生成 build/site-src/
    pip install -r tools/site/requirements.txt
    mkdocs build -f build/site-src/mkdocs.yml --strict    # 输出 build/site/，链接或锚点坏了会失败
    mkdocs serve -f build/site-src/mkdocs.yml             # 本地预览 http://127.0.0.1:8000/

文档仍然只在仓库里写一份。站点里的相对链接按新位置改写；指向源码、CSV 这类不进站点的文件时，
改成 GitHub 上的地址。
"""

from __future__ import annotations

import argparse
import os
import re
import shutil
import sys
from dataclasses import dataclass, field
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
REPO = os.environ.get("GITHUB_REPOSITORY", "Kukutx/Wyvern")
BRANCH = "master"
# GitHub Pages 的默认地址：https://<所有者小写>.github.io/<仓库名>/
_OWNER, _NAME = REPO.split("/", 1)
SITE_URL = f"https://{_OWNER.lower()}.github.io/{_NAME}/"

# 通用文档在导航里的顺序，和根 README 的文档表一致；其余的按文件名排在后面
GUIDE_ORDER = ["getting-started", "tutorial", "boards", "wiring-and-bom", "firmware-guide", "velxio", "troubleshooting"]
SKIP_DIRS = {".pio", "node_modules", "build", ".git", "test", "fuzz", "__pycache__", ".venv"}
ASSET_SUFFIXES = {".png", ".jpg", ".jpeg", ".gif", ".svg", ".webp"}

_FENCE_RE = re.compile(r"^(```|~~~).*?^\1[^\n]*$", re.DOTALL | re.MULTILINE)
_INLINE_CODE_RE = re.compile(r"`[^`\n]*`")
_MD_LINK_RE = re.compile(r"(!?\[[^\]\n]*\]\()([^)\s]+)((?:\s+\"[^\"]*\")?\))")
_BADGE_LINK_RE = re.compile(r"(\[!\[[^\]\n]*\]\([^)\s]+\)\]\()([^)\s]+)(\))")  # [![徽章](图)](链接)
_HTML_LINK_RE = re.compile(r"""((?:href|src)=["'])([^"']+)(["'])""")
_HEADING_RE = re.compile(r"^#\s+(.+?)\s*$", re.MULTILINE)


@dataclass
class Site:
    """源文件（仓库相对路径）到站点路径的对应关系。"""

    pages: dict[str, str] = field(default_factory=dict)   # "docs/boards.md" -> "guide/boards.md"
    assets: dict[str, str] = field(default_factory=dict)  # 图片

    def target(self, repo_path: str) -> str | None:
        return self.pages.get(repo_path) or self.assets.get(repo_path)


def _walk(base: Path):
    for dirpath, dirnames, filenames in os.walk(base):
        dirnames[:] = sorted(d for d in dirnames if d not in SKIP_DIRS)
        for f in sorted(filenames):
            yield Path(dirpath) / f


def collect(root: Path) -> Site:
    site = Site()
    for src, dst in (("README.md", "index.md"), ("README.en.md", "en.md"), ("README.it.md", "it.md"),
                     ("CONTRIBUTING.md", "contributing.md")):
        if (root / src).exists():
            site.pages[src] = dst
    for f in _walk(root / "docs"):
        rel = f.relative_to(root).as_posix()
        sub = f.relative_to(root / "docs").as_posix()
        if f.suffix == ".md":
            site.pages[rel] = f"guide/{sub}"
        elif f.suffix.lower() in ASSET_SUFFIXES:
            site.assets[rel] = f"guide/{sub}"
    projects = root / "projects"
    for project in sorted(p for p in projects.iterdir() if p.is_dir()) if projects.exists() else []:
        for f in _walk(project):
            rel = f.relative_to(root).as_posix()
            if f.suffix == ".md":
                site.pages[rel] = rel[: -len("README.md")] + "index.md" if f.name == "README.md" else rel
            elif f.suffix.lower() in ASSET_SUFFIXES:
                site.assets[rel] = rel
    return site


def _relative(from_page: str, to: str) -> str:
    return os.path.relpath(to, os.path.dirname(from_page) or ".").replace(os.sep, "/")


def rewrite_target(target: str, src: str, site: Site, root: Path) -> str:
    """把 src（仓库相对路径）里的一个链接改成站点里能用的地址。"""
    if re.match(r"^[a-z][a-z0-9+.-]*:", target, re.IGNORECASE) or target.startswith("#"):
        return target  # 外链、mailto、页内锚点
    path, sep, anchor = target.partition("#")
    if not path:
        return target
    resolved = os.path.normpath(os.path.join(os.path.dirname(src), path)).replace(os.sep, "/")
    if resolved.startswith("../"):
        return target  # 仓库以外，原样保留（check 会报）
    if (root / resolved).is_dir() and site.target(f"{resolved}/README.md".lstrip("/")):
        resolved = f"{resolved}/README.md".lstrip("/")  # 目录链接：有 README 的进站点
    mapped = site.target(resolved)
    if mapped is not None:
        out = _relative(site.pages[src], mapped)
    else:
        kind = "tree" if (root / resolved).is_dir() else "blob"
        out = f"https://github.com/{REPO}/{kind}/{BRANCH}/{resolved}"
    return out + (sep + anchor if sep else "")


def rewrite_markdown(text: str, src: str, site: Site, root: Path) -> str:
    def fix_prose(chunk: str) -> str:
        codes: list[str] = []

        def keep(m: re.Match) -> str:
            codes.append(m.group(0))
            return f"\x00{len(codes) - 1}\x00"

        chunk = _INLINE_CODE_RE.sub(keep, chunk)
        fix = lambda m: m.group(1) + rewrite_target(m.group(2), src, site, root) + m.group(3)  # noqa: E731
        chunk = _BADGE_LINK_RE.sub(fix, chunk)
        chunk = _MD_LINK_RE.sub(fix, chunk)
        chunk = _HTML_LINK_RE.sub(fix, chunk)
        return re.sub(r"\x00(\d+)\x00", lambda m: codes[int(m.group(1))], chunk)

    out: list[str] = []
    pos = 0
    for m in _FENCE_RE.finditer(text):
        out.append(fix_prose(text[pos : m.start()]))
        out.append(m.group(0))  # 代码块原样保留
        pos = m.end()
    out.append(fix_prose(text[pos:]))
    return "".join(out)


def title_of(path: Path, fallback: str) -> str:
    m = _HEADING_RE.search(path.read_text(encoding="utf-8"))
    return m.group(1).strip() if m else fallback


def _yaml_str(s: str) -> str:
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'


def nav_yaml(site: Site, root: Path) -> list[str]:
    lines = ["nav:", "  - 首页: index.md"]
    for src, label in (("README.en.md", "English"), ("README.it.md", "Italiano")):
        if src in site.pages:
            lines.append(f"  - {label}: {site.pages[src]}")
    guides = sorted((s for s in site.pages if s.startswith("docs/")),
                    key=lambda s: (GUIDE_ORDER.index(Path(s).stem) if Path(s).stem in GUIDE_ORDER else 99, s))
    if guides:
        lines.append("  - 指南:")
        lines += [f"      - {_yaml_str(title_of(root / s, Path(s).stem))}: {site.pages[s]}" for s in guides]
    projects = sorted({s.split("/")[1] for s in site.pages if s.startswith("projects/")})
    if projects:
        lines.append("  - 项目:")
        for name in projects:
            pages = sorted(s for s in site.pages if s.startswith(f"projects/{name}/"))
            main = f"projects/{name}/README.md"
            ordered = ([main] if main in pages else []) + [s for s in pages if s != main]
            lines.append(f"      - {name}:")
            for s in ordered:
                label = "概览" if s == main else title_of(root / s, Path(s).stem)
                lines.append(f"          - {_yaml_str(label)}: {site.pages[s]}")
    if "CONTRIBUTING.md" in site.pages:
        lines.append("  - 参与贡献: contributing.md")
    return lines


MKDOCS_HEAD = """# 由 tools/site/build_site.py 生成，不要手改
site_name: Wyvern
site_url: {site_url}
site_description: 硬件与嵌入式开发的项目仓库：开发板模板、接线规范、仿真和示范项目
repo_url: https://github.com/{repo}
repo_name: {repo}
docs_dir: docs
site_dir: {site_dir}
strict: true
validation:
  omitted_files: warn
  absolute_links: info
  unrecognized_links: warn
  anchors: warn
theme:
  name: material
  language: zh
  features:
    - navigation.sections
    - navigation.top
    - navigation.footer
    - search.highlight
    - content.code.copy
  palette:
    - media: "(prefers-color-scheme: light)"
      scheme: default
      toggle:
        icon: material/weather-night
        name: 切换到深色
    - media: "(prefers-color-scheme: dark)"
      scheme: slate
      toggle:
        icon: material/weather-sunny
        name: 切换到浅色
plugins:
  - search:
      lang: [zh, en]
markdown_extensions:
  - tables
  - admonition
  - attr_list
  - md_in_html
  - pymdownx.highlight
  - pymdownx.superfences
  - toc:
      permalink: true
      # 和 GitHub 一样保留中文标题的锚点，仓库里的 #锚点 链接在站点里照样能用
      slugify: !!python/object/apply:pymdownx.slugs.slugify {{kwds: {{case: lower}}}}
"""


def build(root: Path, out: Path, site_dir: Path) -> Site:
    site = collect(root)
    if out.exists():
        shutil.rmtree(out)
    docs = out / "docs"
    for src, dst in site.pages.items():
        target = docs / dst
        target.parent.mkdir(parents=True, exist_ok=True)
        text = (root / src).read_text(encoding="utf-8")
        target.write_text(rewrite_markdown(text, src, site, root), encoding="utf-8")
    for src, dst in site.assets.items():
        target = docs / dst
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(root / src, target)
    rel_site_dir = os.path.relpath(site_dir, out).replace(os.sep, "/")
    config = MKDOCS_HEAD.format(repo=REPO, site_url=SITE_URL, site_dir=rel_site_dir)
    (out / "mkdocs.yml").write_text(config + "\n".join(nav_yaml(site, root)) + "\n", encoding="utf-8")
    return site


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description="生成 MkDocs 站点源文件")
    ap.add_argument("--root", type=Path, default=ROOT, help=argparse.SUPPRESS)
    ap.add_argument("--out", type=Path, default=None, help="站点源文件目录，默认 build/site-src")
    ap.add_argument("--site-dir", type=Path, default=None, help="mkdocs build 的输出目录，默认 build/site")
    args = ap.parse_args(argv)
    root = args.root.resolve()
    out = (args.out or root / "build" / "site-src").resolve()
    site_dir = (args.site_dir or root / "build" / "site").resolve()
    site = build(root, out, site_dir)
    print(f"已生成 {out.relative_to(root) if out.is_relative_to(root) else out}："
          f"{len(site.pages)} 个页面，{len(site.assets)} 张图片")
    print(f"下一步：mkdocs build -f {out / 'mkdocs.yml'} --strict")
    return 0


if __name__ == "__main__":
    sys.exit(main())
