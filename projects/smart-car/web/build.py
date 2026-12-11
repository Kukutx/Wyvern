#!/usr/bin/env python3
"""把 web/src/ 下的页面源码打包成单文件页面，是两个页面的唯一构建入口。

- 小车遥控页 src/car/     → firmware/SmartCar/web_page.h（gzip 字节数组）
- AI 网关页   src/gateway/ → ai-bridge/wyvern_ai/static/gateway.html

用法：
    python web/build.py            # 重新生成两个产物
    python web/build.py --check    # 只检查产物是否由当前源码生成（CI 用），不一致时退出码 1

只用标准库。压缩是保守的：去注释、去缩进、合并安全的换行，不改名、不改写语法，
出问题时看源码就能对上。产物里记录源码哈希，--check 比对哈希而不是字节，
不同 zlib 版本压出的字节不同也不影响检查。
"""

from __future__ import annotations

import argparse
import gzip
import hashlib
import json
import re
import sys
from dataclasses import dataclass
from pathlib import Path

WEB = Path(__file__).resolve().parent
SRC = WEB / "src"
PROJECT = WEB.parent
LANGS = ("zh", "en", "it")


@dataclass(frozen=True)
class Page:
    name: str          # src/ 下的子目录
    store: str         # localStorage 键，两个页面分开存
    out: Path
    kind: str          # "header"（固件头文件）或 "html"
    budget_gz: int     # gzip 后体积上限（字节），超了构建失败


PAGES = {
    "car": Page("car", "wyvern.car.v1", PROJECT / "firmware/SmartCar/web_page.h", "header", 22 * 1024),
    "gateway": Page(
        "gateway", "wyvern.gateway.v1", PROJECT / "ai-bridge/wyvern_ai/static/gateway.html", "html", 40 * 1024
    ),
}

FAVICON = (
    "data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 32 32'%3E"
    "%3Crect width='32' height='32' rx='8' fill='%232fbfa8'/%3E"
    "%3Cpath d='M7 10l4 13 5-9 5 9 4-13' fill='none' stroke='%2303211c' stroke-width='3' "
    "stroke-linecap='round' stroke-linejoin='round'/%3E%3C/svg%3E"
)


class BuildError(Exception):
    pass


# ---------------------------------------------------------------------------
# 压缩
# ---------------------------------------------------------------------------


def minify_css(src: str) -> str:
    src = re.sub(r"/\*.*?\*/", "", src, flags=re.S)
    src = re.sub(r"\s+", " ", src)
    src = re.sub(r"\s*([{};,>])\s*", r"\1", src)
    src = re.sub(r":\s+", ":", src)   # 源码约定：选择器里伪类前不留空格（写 .a:hover，不写 .a :hover）
    return src.replace(";}", "}").strip()


def strip_js_comments(src: str) -> str:
    """去掉 // 和 /* */ 注释，跳过字符串和模板字符串里的内容。

    不识别正则字面量：源码里的正则不要包含引号、// 或 /*（build 后的浏览器测试会兜底）。
    """
    out: list[str] = []
    i, n, quote = 0, len(src), ""
    while i < n:
        c = src[i]
        if quote:
            out.append(c)
            if c == "\\" and i + 1 < n:
                out.append(src[i + 1])
                i += 2
                continue
            if c == quote:
                quote = ""
            i += 1
            continue
        if c in "\"'`":
            quote = c
        elif src.startswith("/*", i):
            end = src.find("*/", i + 2)
            if end < 0:
                raise BuildError("JS 里有未闭合的 /* 注释")
            i = end + 2
            continue
        elif src.startswith("//", i) and (i == 0 or src[i - 1] in " \t\n;{}(),"):
            end = src.find("\n", i)
            i = n if end < 0 else end
            continue
        out.append(c)
        i += 1
    if quote:
        raise BuildError(f"JS 里有未闭合的字符串（{quote}）")
    return "".join(out)


def minify_js(src: str) -> str:
    lines = [ln.strip() for ln in strip_js_comments(src).splitlines()]
    lines = [ln for ln in lines if ln]
    # 只在不影响自动分号插入的地方合并换行：上一行以 { ; , ( [ 结尾，或下一行以 } ) ] 开头
    out: list[str] = []
    for ln in lines:
        if out and (out[-1][-1] in "{;,([" or ln[0] in "})]"):
            out[-1] += ln
        else:
            out.append(ln)
    return "\n".join(out)


def minify_html(src: str) -> str:
    src = re.sub(r"<!--(?!@).*?-->", "", src, flags=re.S)   # 保留 <!--@占位符-->
    return "\n".join(ln.strip() for ln in src.splitlines() if ln.strip())


# ---------------------------------------------------------------------------
# 组装
# ---------------------------------------------------------------------------


def _read(path: Path) -> str:
    return path.read_text(encoding="utf-8")


SOURCE_SUFFIXES = {".html", ".css", ".js", ".json", ".svg"}


def source_files(page: Page) -> list[Path]:
    """参与构建的源码（只看这几种后缀，.DS_Store、编辑器备份文件不影响哈希），外加 build.py 自己。"""
    files = sorted((SRC / "shared").iterdir()) + sorted((SRC / page.name).iterdir())
    picked = [f for f in files if f.is_file() and f.suffix in SOURCE_SUFFIXES and not f.name.startswith(".")]
    return [*picked, Path(__file__).resolve()]


def source_hash(page: Page) -> str:
    h = hashlib.sha256()
    for f in source_files(page):
        h.update(f.relative_to(WEB).as_posix().encode())
        h.update(b"\0")
        h.update(f.read_bytes().replace(b"\r\n", b"\n"))
        h.update(b"\0")
    return h.hexdigest()


def load_strings(page: Page) -> dict[str, list[str]]:
    merged: dict[str, dict] = {}
    for path in (SRC / "shared/strings.json", SRC / page.name / "strings.json"):
        data = json.loads(_read(path))
        for key, tr in data.items():
            if key in merged:
                raise BuildError(f"{path.name}: 文案 {key} 重复定义")
            missing = [lang for lang in LANGS if not str(tr.get(lang, "")).strip()]
            if missing:
                raise BuildError(f"{path.relative_to(WEB)}: 文案 {key} 缺少 {', '.join(missing)}")
            merged[key] = tr
    return {k: [v[lang] for lang in LANGS] for k, v in merged.items()}


def check_keys(page: Page, html: str, js: str, strings: dict) -> None:
    used = set(re.findall(r'data-t(?:-tip|-aria|-ph)?="([^"]+)"', html))
    used |= set(re.findall(r"\bt\('([^']+)'\s*[,)]", js))   # t('key') 或 t('key', {...})；拼接的动态 key 不查
    used.add("title")
    missing = sorted(k for k in used if k not in strings)
    if missing:
        raise BuildError(f"{page.name}: 这些文案没有定义：{', '.join(missing)}")


def icons_for(text: str) -> str:
    """只保留页面里用到的图标，省体积。"""
    used = set(re.findall(r"#(i-[a-z]+)", text))
    sprite = _read(SRC / "shared/icons.svg")
    head, _, rest = sprite.partition("\n")
    symbols = re.findall(r'<symbol id="(i-[a-z]+)".*?</symbol>', rest, flags=re.S)
    unknown = used - set(symbols)
    if unknown:
        raise BuildError(f"图标不存在：{', '.join(sorted(unknown))}")
    kept = [m.group(0) for m in re.finditer(r'<symbol id="(i-[a-z]+)".*?</symbol>', rest, flags=re.S)
            if m.group(1) in used]
    return head + "".join(kept) + "</svg>"


def page_scripts(d: Path, name: str) -> list[Path]:
    """页面脚本：先 <页面>.js（公共状态、请求、事件钩子），再按文件名顺序加载其余模块。

    所有文件拼进同一个函数作用域：函数声明互相可见；模块顶层的 const/let 只能在加载完以后使用，
    所以模块之间通过主文件里的 hooks 或事件回调交互，不要在加载时同步调用后面文件里的函数。
    """
    main = d / f"{name}.js"
    return [main, *sorted(f for f in d.glob("*.js") if f != main)]


def render(name: str, minify: bool = True) -> str:
    """生成单文件页面（字符串）。dev_server.py 也调用它，改了源码刷新即可看到。"""
    page = PAGES[name]
    d = SRC / page.name
    strings = load_strings(page)
    build_id = source_hash(page)[:10]
    html = _read(d / "index.html")
    css = _read(SRC / "shared/base.css") + "\n" + _read(d / f"{page.name}.css")
    js_body = "\n".join(_read(f) for f in [SRC / "shared/core.js", *page_scripts(d, page.name)])
    check_keys(page, html, js_body, strings)
    prelude = (
        "'use strict';\n"
        f"const STRINGS = {json.dumps(strings, ensure_ascii=False, separators=(',', ':'))};\n"
        f"const BUILD = '{build_id}';\n"
        f"const STORE_KEY = '{page.store}';\n"
    )
    js = "(() => {\n" + prelude + js_body + "\n})();"
    boot = _read(SRC / "shared/boot.js").replace("__STORE__", page.store)
    if minify:
        html, css, js, boot = minify_html(html), minify_css(css), minify_js(js), minify_js(boot)
    for marker in ("<!--@boot-->", "<!--@css-->", "<!--@js-->", "<!--@icons-->", "<!--@favicon-->"):
        if html.count(marker) != 1:
            raise BuildError(f"{page.name}/index.html 里 {marker} 应该正好出现一次")
    icons = icons_for(html + js)
    if minify:
        icons = re.sub(r">\s+<", "><", icons)
    if "</script" in js.lower() or "</style" in css.lower():
        raise BuildError("脚本或样式里不能出现 </script 或 </style")
    return (html.replace("<!--@favicon-->", FAVICON)
                .replace("<!--@boot-->", boot)
                .replace("<!--@css-->", css)
                .replace("<!--@icons-->", icons)
                .replace("<!--@js-->", js))


# ---------------------------------------------------------------------------
# 输出
# ---------------------------------------------------------------------------

def to_header(html: str, digest: str) -> str:
    raw = html.encode("utf-8")
    gz = gzip.compress(raw, compresslevel=9, mtime=0)
    if gz[:2] != b"\x1f\x8b" or gzip.decompress(gz) != raw:
        raise BuildError("gzip 自检失败")
    rows = [",".join(f"0x{b:02x}" for b in gz[i:i + 20]) for i in range(0, len(gz), 20)]
    return (
        "#pragma once\n"
        "// 手机遥控页面。由 projects/smart-car/web/build.py 从 web/src/car/ 生成，不要手改。\n"
        "// 改页面：编辑 web/src/ 下的源码，再运行 python projects/smart-car/web/build.py\n"
        f"// source: {digest}\n"
        f"// 原文 {len(raw)} 字节，gzip 后 {len(gz)} 字节。固件带 Content-Encoding: gzip 发送，浏览器自己解压。\n"
        "\n"
        "#include <Arduino.h>\n"
        "\n"
        f"static const size_t INDEX_HTML_GZ_LEN = {len(gz)};\n"
        "static const uint8_t INDEX_HTML_GZ[] PROGMEM = {\n"
        + ",\n".join(rows)
        + "\n};\n"
    )


def to_html(html: str, digest: str) -> str:
    head = "<!DOCTYPE html>"
    if not html.startswith(head):
        raise BuildError("页面必须以 <!DOCTYPE html> 开头")
    note = f"\n<!-- 由 projects/smart-car/web/build.py 生成，不要手改。source: {digest} -->"
    return head + note + html[len(head):] + "\n"


def recorded_digest(page: Page) -> str | None:
    if not page.out.exists():
        return None
    m = re.search(r"source: ([0-9a-f]{64})", page.out.read_text(encoding="utf-8")[:2000])
    return m.group(1) if m else None


def build(page: Page) -> tuple[int, int]:
    html = render(page.name)
    digest = source_hash(page)
    gz_len = len(gzip.compress(html.encode("utf-8"), compresslevel=9, mtime=0))
    if gz_len > page.budget_gz:
        raise BuildError(f"{page.name} gzip 后 {gz_len} 字节，超出预算 {page.budget_gz}")
    text = to_header(html, digest) if page.kind == "header" else to_html(html, digest)
    page.out.parent.mkdir(parents=True, exist_ok=True)
    page.out.write_text(text, encoding="utf-8", newline="\n")
    return len(html.encode("utf-8")), gz_len


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--check", action="store_true", help="只检查产物是否与源码一致")
    args = ap.parse_args(argv)
    try:
        if args.check:
            stale = [p for p in PAGES.values() if recorded_digest(p) != source_hash(p)]
            for p in PAGES.values():
                render(p.name)   # 顺带跑一遍文案、图标、占位符检查
            for p in stale:
                print(f"过期：{p.out.relative_to(PROJECT)} 不是由当前源码生成的，"
                      f"请运行 python projects/smart-car/web/build.py 后提交", file=sys.stderr)
            if not stale:
                print("产物与源码一致")
            return 1 if stale else 0
        for p in PAGES.values():
            raw, gz = build(p)
            print(f"{p.out.relative_to(PROJECT)}：原文 {raw / 1024:.1f} KB，gzip {gz / 1024:.1f} KB")
        return 0
    except BuildError as e:
        print(f"构建失败：{e}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
