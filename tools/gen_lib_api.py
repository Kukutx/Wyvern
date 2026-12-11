#!/usr/bin/env python3
"""从共享库头文件的注释生成接口文档 API.md，并检查它和代码一致（CI 里用 --check）。

文档的唯一来源是头文件本身：
  - 每个头文件开头的注释是模块说明，缩进的注释行（"//   wyvern::Every tick(100);"）是示例代码；
  - namespace wyvern 里的公开声明（函数、类、结构体、枚举、typedef、public 成员）逐条列出，
    紧挨在声明上方的注释、或同一行末尾的注释作为说明；
  - namespace detail、private / protected 成员、= delete 的函数、函数体内部不进文档；
  - #if defined(ARDUINO) 里的声明标注“需要 Arduino”。
头文件开头注释的写法：普通注释是段落；缩进 3 格以上的是示例代码；“// - ”开头的是列表项，缩进更深的
列表项是子项，紧跟其后、缩进更深的普通行是续行（示例代码和列表之间空一行）。
模块分组和一句话简介取自主头文件（library.properties 的 includes=，如 Wyvern.h）开头的模块表；
--check 同时检查：每个有公开声明的 src/*.h 都在模块表里、都被主头文件 #include（只有 namespace detail
的内部头文件除外）；README.md 提到了每个公开头文件和每个示例（写成 `名字`）；API.md 与生成结果一致。
模块表里分组名含“单独包含”的头文件反过来：主头文件不能 #include 它（比如定义了全局符号、只能被一个源文件包含的
wyvern_ota.h），文档里注明要单独包含。嵌套命名空间（如 wyvern::ota）里的声明前面注明所在命名空间。

用法：
  python tools/gen_lib_api.py                         # 重新生成 libraries/*/API.md
  python tools/gen_lib_api.py --check                 # 只检查，不一致时返回 1
  python tools/gen_lib_api.py libraries/Wyvern --check
"""

from __future__ import annotations

import argparse
import re
import sys
from dataclasses import dataclass, field
from pathlib import Path

from check_libraries import read_properties

REPO = Path(__file__).resolve().parent.parent

ATTR_MACRO = re.compile(r"^[A-Z][A-Z0-9_]*\([^()]*\)\s*")  # 如 WYVERN_PRINTF_FMT(3, 4)
ACCESS = re.compile(r"^(public|private|protected)\s*:$")
DELETED = re.compile(r"\)\s*(const\s*)?=\s*delete\s*;")
OPERATOR = re.compile(r"\boperator\b")  # operator= 的等号在参数表前面，单靠“= 之前有没有括号”认不出是函数
CLASS_HEAD = re.compile(r"^(?:class|struct)\s+(\w+)")
ENUM_HEAD = re.compile(r"^enum\s+(?:class\s+)?(\w+)")
NAMESPACE_HEAD = re.compile(r"^namespace\s+(\w+)\s*\{")
TABLE_GROUP = re.compile(r"^//\s{2,3}(\S.*)$")
TABLE_ROW = re.compile(r"^//\s{4,}(\w+\.h)\s+(.+)$")
STANDALONE = "单独包含"  # 模块表里分组名含这几个字：主头文件不包含，用到时单独 #include
CJK_PUNCT = "。，；：、！？（）「」『』“”"


@dataclass
class Item:
    kind: str  # function / class / enum / field / typedef / constant
    signature: str
    doc: str = ""
    arduino: bool = False
    ns: str = ""  # 所在命名空间（如 wyvern::ota），只记命名空间一级的声明
    children: list[Item] = field(default_factory=list)
    enumerators: list[tuple[str, str]] = field(default_factory=list)


@dataclass
class Module:
    name: str
    intro: list[str]  # Markdown 行
    items: list[Item]
    arduino_only: bool


@dataclass
class Scope:
    kind: str  # file / namespace / class / enum / body
    depth: int  # 打开这个作用域之后的花括号深度
    documented: bool
    access: str = "public"
    item: Item | None = None
    name: str = ""  # 命名空间作用域：完整名字（如 wyvern::ota）


# ---------- 注释与代码的拆分 ----------


def split_code_comment(line: str) -> tuple[str, str]:
    """把一行拆成代码和行尾 // 注释，跳过字符串和字符字面量里的 //。"""
    quote = ""
    i = 0
    while i < len(line):
        c = line[i]
        if quote:
            if c == "\\":
                i += 2
                continue
            if c == quote:
                quote = ""
        elif c in "\"'":
            quote = c
        elif line.startswith("//", i):
            return line[:i].rstrip(), line[i + 2 :].strip()
        i += 1
    return line.rstrip(), ""


def brace_delta(code: str) -> list[str]:
    """按顺序返回代码里不在字面量中的 { 和 }。"""
    out = []
    quote = ""
    i = 0
    while i < len(code):
        c = code[i]
        if quote:
            if c == "\\":
                i += 2
                continue
            if c == quote:
                quote = ""
        elif c in "\"'":
            quote = c
        elif c in "{}":
            out.append(c)
        i += 1
    return out


def join_text(lines: list[str]) -> str:
    """把多行注释接成一段：两边都是中文时直接相连，否则加一个空格。"""
    text = ""
    for raw in lines:
        s = raw.strip()
        if not s:
            continue
        if text and (text[-1].isascii() or s[0].isascii()) and text[-1] not in CJK_PUNCT and s[0] not in CJK_PUNCT:
            text += " "
        text += s
    return text


def intro_markdown(comment: list[str]) -> list[str]:
    """头文件开头注释 → Markdown：普通行接成段落，缩进行是示例代码，“- ”开头的行是列表。

    列表项：“//”后至少一个空格再接“- ”。缩进比上一项深的列表项是它的子项；紧跟在列表项后面、
    缩进比它深的普通行是它的续行。示例代码和列表之间要空一行，否则会被当成续行。
    """
    out: list[str] = []
    para: list[str] = []
    code: list[str] = []
    items: list[int] = []  # 当前打开的各层列表项的缩进，外层在前

    def flush_para():
        if para:
            out.extend([join_text(para), ""])
            para.clear()

    def flush_code():
        if code:
            while code and not code[-1].strip():
                code.pop()
            out.extend(["```cpp", *code, "```", ""])
            code.clear()

    def after_list() -> bool:
        return bool(out) and out[-1].lstrip().startswith("- ")

    for line in comment:
        body = line[2:] if line.startswith("//") else line
        if not body.strip():
            flush_para()
            items.clear()
            if code:
                code.append("")
            continue
        indent = len(body) - len(body.lstrip(" "))
        text = body.strip()
        if indent >= 1 and text.startswith("- "):
            flush_para()
            flush_code()
            while items and items[-1] >= indent:
                items.pop()
            out.append("  " * len(items) + text)
            items.append(indent)
            continue
        if items and indent > items[-1]:
            item = out[-1].lstrip()
            out[-1] = out[-1][: len(out[-1]) - len(item)] + join_text([item, text])  # 列表项的续行，保留子项缩进
            continue
        items.clear()
        if indent >= 3:
            flush_para()
            if not code and out and out[-1]:
                out.append("")  # 列表后面接代码块要空一行
            code.append(body[3:] if body.startswith("   ") else text)
            continue
        flush_code()
        if after_list():
            out.append("")
        para.append(text)
    flush_para()
    flush_code()
    while out and not out[-1]:
        out.pop()
    return out


def block_doc(lines: list[str]) -> str:
    """类和枚举的说明单独成段，按开头注释的规则排版：可以有示例代码和列表。函数、成员的说明接成一行。"""
    return "\n".join(intro_markdown(["//" + s for s in lines]))


# ---------- 声明的整理 ----------


def match_paren(s: str, start: int) -> int:
    depth = 0
    for i in range(start, len(s)):
        if s[i] == "(":
            depth += 1
        elif s[i] == ")":
            depth -= 1
            if depth == 0:
                return i
    return -1


def clean_signature(stmt: str) -> str:
    """去掉函数体、构造函数初始化列表、多余空白，留下声明本身。"""
    s = " ".join(stmt.split())
    s = ATTR_MACRO.sub("", s)
    if "(" in s and not s.startswith(("class ", "struct ", "enum ", "typedef ")):
        p = s.index("(")
        # template <...> 里的括号不算参数表
        if s.startswith("template"):
            close_tpl = s.find(">")
            p = s.find("(", close_tpl)
        end = match_paren(s, p) if p >= 0 else -1
        if end >= 0:
            tail = s[end + 1 :]
            cut = len(tail)
            for mark in (" : ", "{", ";", " = default", " = delete"):
                k = tail.find(mark)
                if 0 <= k < cut:
                    cut = k
            s = s[: end + 1] + tail[:cut].rstrip()
    else:
        for mark in ("{", ";"):
            k = s.find(mark)
            if k >= 0:
                s = s[:k]
        s = s.rstrip()
    return s.strip()


def statement_complete(text: str) -> bool:
    """在圆括号外出现 { 或 ; 时，一条声明就读完了。"""
    depth = 0
    for c in text:
        if c == "(":
            depth += 1
        elif c == ")":
            depth -= 1
        elif c in "{;" and depth == 0:
            return True
    return False


def is_arduino(pp: list[str]) -> bool:
    return any("ARDUINO" in cond and not cond.startswith("!") for cond in pp)


# ---------- 解析一个头文件 ----------


def parse_header(path: Path) -> Module:
    """按行顺序扫描一个头文件：跟踪花括号深度、作用域（命名空间 / 类 / 枚举 / 函数体）和预处理条件。"""
    lines = path.read_text(encoding="utf-8").splitlines()
    i = 0
    while i < len(lines) and not lines[i].startswith("//"):
        i += 1  # 跳过 #pragma once
    intro_lines = []
    while i < len(lines) and lines[i].startswith("//"):
        intro_lines.append(lines[i])
        i += 1

    items: list[Item] = []
    scopes = [Scope("file", 0, documented=False)]
    depth = 0
    pp: list[str] = []
    pending_doc: list[str] = []
    stmt = ""
    stmt_doc: list[str] = []
    template_prefix = ""

    def current() -> Scope:
        return scopes[-1]

    def documenting() -> bool:
        s = current()
        if s.kind == "namespace":
            return s.documented
        if s.kind == "class":
            return s.documented and s.access == "public"
        return False

    def add(item: Item):
        parent = current()
        siblings = parent.item.children if parent.kind == "class" and parent.item is not None else items
        if parent.kind == "namespace":
            item.ns = parent.name
        for other in siblings:
            if other.kind == item.kind and other.signature == item.signature:
                # #if / #else 两个分支里的同一个声明：合并成一条，两边都有就不再标“需要 Arduino”
                other.arduino = other.arduino and item.arduino
                other.doc = other.doc or item.doc
                return
        siblings.append(item)

    for raw in lines[i:]:
        line = raw.strip()
        if line.startswith("#"):
            m = re.match(r"#\s*(if|ifdef|ifndef|elif|else|endif)\b(.*)", line)
            if m:
                kw, cond = m.group(1), m.group(2).strip()
                if kw in ("if", "ifdef"):
                    pp.append(cond)
                elif kw == "ifndef":
                    pp.append("!" + cond)
                elif kw in ("elif", "else") and pp:
                    pp[-1] = "!" + pp[-1] if kw == "else" else cond
                elif kw == "endif" and pp:
                    pp.pop()
            continue

        code, trailing = split_code_comment(line)
        if not code:
            if line.startswith("//"):
                pending_doc.append(line[2:].rstrip())  # 保留“//”后的缩进：类和枚举的说明里缩进行是示例代码
            else:
                pending_doc = []
            continue

        scope = current()
        if scope.kind == "enum" and scope.item is not None:
            names = [p.split("=")[0].strip() for p in code.replace("}", "").replace(";", "").split(",")]
            names = [n for n in names if n]
            scope.item.enumerators += [(n, "") for n in names]
            if names and trailing:  # 行尾注释属于这一行最后一个枚举值（通常一行一个）
                scope.item.enumerators[-1] = (names[-1], trailing)
        elif ACCESS.match(code) and scope.kind == "class":
            scope.access = ACCESS.match(code).group(1)
            pending_doc = []
        elif not code.startswith("}") and (
            documenting() or (scope.kind in ("file", "namespace") and NAMESPACE_HEAD.match(code))
        ):
            if not stmt:
                stmt_doc = pending_doc
            stmt = (stmt + " " + code).strip()
            if code.startswith("template") and code.endswith(">"):
                template_prefix = stmt
                stmt = ""
                pending_doc = stmt_doc  # 注释写在 template 行上方，留给下一行的类或函数
                continue
            if statement_complete(stmt):
                text = stmt
                stmt = ""
                doc_lines = stmt_doc + ([" " + trailing] if trailing else [])
                doc = join_text(doc_lines)
                ns = NAMESPACE_HEAD.match(text)
                arduino = is_arduino(pp)
                if ns:
                    outer = current().name if current().kind == "namespace" else ""
                    full = f"{outer}::{ns.group(1)}" if outer else ns.group(1)
                    new_scope = Scope("namespace", depth + 1, documented=ns.group(1) != "detail", name=full)
                elif CLASS_HEAD.match(text) and not text.rstrip().endswith(";"):
                    sig = (template_prefix + " " if template_prefix else "") + clean_signature(text)
                    item = Item("class", sig, block_doc(doc_lines), arduino)
                    add(item)
                    access = "public" if text.startswith("struct") else "private"
                    new_scope = Scope("class", depth + 1, documented=True, access=access, item=item)
                elif ENUM_HEAD.match(text):
                    item = Item("enum", clean_signature(text), block_doc(doc_lines), arduino)
                    add(item)
                    new_scope = Scope("enum", depth + 1, documented=False, item=item)
                    inner = text[text.find("{") + 1 :] if "{" in text else ""
                    for part in inner.replace("};", "").replace("}", "").split(","):
                        name = part.strip().split("=")[0].strip()
                        if name:
                            item.enumerators.append((name, ""))
                elif text.startswith(("typedef", "using ")):
                    add(Item("typedef", clean_signature(text), doc, arduino))
                    new_scope = None
                elif (
                    "(" in text.split("=")[0]
                    or OPERATOR.search(text)
                    or text.startswith(("explicit", "inline", "template"))
                ):
                    sig = (template_prefix + " " if template_prefix else "") + clean_signature(text)
                    if not DELETED.search(text):  # = delete 的函数不是接口
                        add(Item("function", sig, doc, arduino))
                    new_scope = Scope("body", depth + 1, documented=False)
                elif text.startswith(("const ", "constexpr ", "static const")) and current().kind == "namespace":
                    add(Item("constant", clean_signature(text), doc, arduino))
                    new_scope = None
                elif current().kind == "class" and not text.startswith(("friend",)):
                    kind = "constant" if text.startswith(("static const", "static constexpr")) else "field"
                    add(Item(kind, clean_signature(text), doc, arduino))
                    new_scope = None
                else:
                    new_scope = None
                template_prefix = ""
                pending_doc = []
                for b in brace_delta(code):
                    if b == "{":
                        depth += 1
                        if new_scope is not None and new_scope.depth == depth:
                            scopes.append(new_scope)
                            new_scope = None
                    else:
                        depth -= 1
                        while len(scopes) > 1 and scopes[-1].depth > depth:
                            scopes.pop()
                continue
            else:
                continue
        pending_doc = []
        for b in brace_delta(code):
            if b == "{":
                depth += 1
                if current().kind in ("body", "file"):
                    scopes.append(Scope("body", depth, documented=False))
            else:
                depth -= 1
                while len(scopes) > 1 and scopes[-1].depth > depth:
                    scopes.pop()

    arduino_only = bool(items) and all(it.arduino for it in items)
    return Module(path.name, intro_markdown(intro_lines), items, arduino_only)


# ---------- 主头文件的模块表 ----------


def read_umbrella(path: Path) -> tuple[list[tuple[str, list[tuple[str, str]]]], set[str]]:
    """返回 [(分组名, [(头文件, 简介)])] 和主头文件 #include 的头文件集合。"""
    groups: list[tuple[str, list[tuple[str, str]]]] = []
    includes = set()
    for line in path.read_text(encoding="utf-8").splitlines():
        row = TABLE_ROW.match(line)
        if row:
            if groups:
                groups[-1][1].append((row.group(1), " ".join(row.group(2).split())))
            continue
        group = TABLE_GROUP.match(line)
        if group and groups is not None and line.startswith("//   ") and not line.startswith("//    "):
            groups.append((group.group(1).strip(), []))
            continue
        inc = re.match(r'#include\s+"([^"]+)"', line.strip())
        if inc:
            includes.add(inc.group(1))
    groups = [(g, rows) for g, rows in groups if rows]
    return groups, includes


def anchor(name: str) -> str:
    return name.replace(".", "").lower()


def render_item(item: Item, level: int) -> list[str]:
    tag = "（需要 Arduino）" if item.arduino else ""
    out = []
    if item.kind in ("class", "enum"):
        out.append(f"{'#' * level} `{item.signature}`{tag}")
        out.append("")
        if item.doc:
            out.extend([item.doc, ""])
        for name, doc in item.enumerators:
            out.append(f"- `{name}`" + (f"：{doc}" if doc else ""))
        if item.enumerators:
            out.append("")
        nested = [c for c in item.children if c.kind in ("class", "enum")]
        members = [c for c in item.children if c.kind not in ("class", "enum")]
        out.extend(f"- `{c.signature}`" + (f"：{c.doc}" if c.doc else "") for c in members)
        if members:
            out.append("")
        for c in nested:
            out.extend(render_item(c, level + 1))
    else:
        out.append(f"- `{item.signature}`{tag}" + (f"：{item.doc}" if item.doc else ""))
    return out


def render(lib: Path) -> tuple[str, list[str]]:
    """生成 API.md 的内容，并返回发现的不一致（模块表或 #include 缺漏）。"""
    props = read_properties(lib / "library.properties")
    umbrella_name = props.get("includes", "").split(",")[0].strip()
    umbrella = lib / "src" / umbrella_name
    groups, includes = read_umbrella(umbrella)
    listed = {h for _, rows in groups for h, _ in rows}
    standalone = {h for g, rows in groups if STANDALONE in g for h, _ in rows}
    modules = {p.name: parse_header(p) for p in sorted((lib / "src").glob("*.h")) if p.name != umbrella_name}
    # 只有 namespace detail 的头文件是库内部用的（如 wyvern_isr.h），不进模块表和文档
    headers = [h for h, m in modules.items() if m.items or h in listed]
    problems = []
    for h in headers:
        if h not in listed:
            problems.append(f"{umbrella_name} 开头的模块表里没有 {h}")
        if h in standalone:
            if h in includes:
                problems.append(f"{umbrella_name} 不该 #include {h}（模块表里它在“{STANDALONE}”一组）")
        elif h not in includes:
            problems.append(f"{umbrella_name} 没有 #include {h}")
    problems += [f"{umbrella_name} 的模块表列了不存在的 {h}" for h in sorted(listed - set(headers))]
    readme = lib / "README.md"
    if readme.is_file():
        text = readme.read_text(encoding="utf-8")
        problems += [f"README.md 没有提到 `{h}`" for h in headers if f"`{h}`" not in text]
        examples = sorted(p.name for p in (lib / "examples").glob("*/") if p.is_dir())
        problems += [f"README.md 没有提到示例 `{e}`" for e in examples if f"`{e}`" not in text]

    version = props.get("version", "?")
    root_ns = props.get("name", lib.name).lower()
    except_note = f"（模块表里“{STANDALONE}”的头文件除外）" if standalone else ""
    out = [
        f"# {props.get('name', lib.name)} {version} 接口文档",
        "",
        "<!-- 本文件由 tools/gen_lib_api.py 从 src/ 的头文件注释生成，请改头文件后重新生成，不要手改。 -->",
        "",
        f"所有内容在命名空间 `{props.get('name', lib.name).lower()}::` 里。"
        f"草图里 `#include <{umbrella_name}>` 即可全部使用{except_note}；单元测试可以只包含单个头文件。",
        "",
        "## 目录",
        "",
    ]
    order = []
    for group, rows in groups:
        out.append(f"**{group}**")
        out.append("")
        for h, desc in rows:
            if h in headers:
                out.append(f"- [{h}](#{anchor(h)})：{desc}")
                order.append(h)
        out.append("")
    order += [h for h in headers if h not in order]

    for h in order:
        mod = modules[h]
        out.append(f"## {h}")
        out.append("")
        if h in standalone:
            out.extend([f"不在 {umbrella_name} 里，用到时单独 `#include <{h}>`。", ""])
        if mod.intro:
            out.extend([*mod.intro, ""])
        shown_ns = root_ns
        for item in mod.items:
            if item.ns and item.ns != shown_ns:
                if out[-1] != "":
                    out.append("")
                out.extend([f"以下在命名空间 `{item.ns}::` 里：", ""])
                shown_ns = item.ns
            for line in render_item(item, 3):
                if line.startswith("#") and out[-1] != "":
                    out.append("")  # 标题前空一行
                if line.startswith("- ") and out[-1].startswith("#"):
                    out.append("")
                out.append(line)
        if out[-1] != "":
            out.append("")
    while out and not out[-1]:
        out.pop()
    return "\n".join(out) + "\n", problems


def libraries(paths: list[str]) -> list[Path]:
    if paths:
        return [Path(p).resolve() for p in paths]
    return sorted(p.parent for p in (REPO / "libraries").glob("*/library.properties"))


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description="从头文件注释生成共享库的 API.md")
    ap.add_argument("libs", nargs="*", help="库目录，默认 libraries/ 下全部")
    ap.add_argument("--check", action="store_true", help="只检查 API.md 是否最新、模块表是否完整")
    args = ap.parse_args(argv)
    failed = False
    for lib in libraries(args.libs):
        text, problems = render(lib)
        for p in problems:
            print(f"✗ {lib.name}: {p}")
            failed = True
        target = lib / "API.md"
        old = target.read_text(encoding="utf-8") if target.exists() else ""
        if args.check:
            if old != text:
                print(f"✗ {lib.name}: API.md 不是最新的，运行 python tools/gen_lib_api.py 重新生成")
                failed = True
            elif not problems:
                print(f"✓ {lib.name}: API.md 与头文件一致")
        elif old != text:
            target.write_text(text, encoding="utf-8")
            print(f"已更新 {target.relative_to(REPO) if target.is_relative_to(REPO) else target}")
        else:
            print(f"{lib.name}: API.md 已是最新")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
