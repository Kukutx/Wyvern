#!/usr/bin/env python3
"""Wyvern 仓库工具：新建项目、检查仓库、渲染物料清单、打包和运行仿真。

只用 Python 标准库（3.10 及以上），Windows、macOS、Linux 通用。

    python tools/wyvern.py boards                          # 列出开发板预设
    python tools/wyvern.py new weather-node --board esp32  # 从模板新建项目
    python tools/wyvern.py check                           # 检查整个仓库
    python tools/wyvern.py check --fix                     # 顺便重新生成 README 里的物料表
    python tools/wyvern.py bom projects/env-node           # 打印某个项目的物料表
    python tools/wyvern.py sim-pack projects/env-node      # 打包成 Velxio 网页版可导入的 zip
    python tools/wyvern.py sim plant-waterer               # 本机跑 Uno / Nano 项目的仿真场景

规则的出处见 CONTRIBUTING.md 和 docs/wiring-and-bom.md。
"""

from __future__ import annotations

import argparse
import csv
import datetime as _dt
import io
import json
import os
import re
import shutil
import subprocess
import sys
from dataclasses import dataclass, field
from pathlib import Path

try:  # Python 3.11+
    import tomllib as _toml
except ModuleNotFoundError:  # pragma: no cover - Python 3.10
    _toml = None

ROOT = Path(__file__).resolve().parent.parent

NAME_RE = re.compile(r"^[a-z][a-z0-9]*(?:-[a-z0-9]+)*$")
NAME_MAX = 40

# 模板占位符：{{key}}、{{#flag}}…{{/flag}}、{{^flag}}…{{/flag}}。
# 键名只允许小写字母、数字和下划线且不含空格，所以 GitHub Actions 的 ${{ github.ref }} 不受影响。
_VAR_RE = re.compile(r"\{\{([a-z_][a-z0-9_]*)\}\}")
_BLOCK_LINE_RE = re.compile(
    r"^[ \t]*\{\{([#^])([a-z_][a-z0-9_]*)\}\}[ \t]*\r?\n(.*?)^[ \t]*\{\{/\2\}\}[ \t]*(?:\r?\n|\Z)",
    re.DOTALL | re.MULTILINE,
)
_BLOCK_INLINE_RE = re.compile(r"\{\{([#^])([a-z_][a-z0-9_]*)\}\}(.*?)\{\{/\2\}\}", re.DOTALL)

SKETCH_DIR_TOKEN = "__sketch__"  # noqa: S105 模板里草图目录的占位名，不是口令
COND_SUFFIX_RE = re.compile(r"\.if-([a-z_][a-z0-9_]*)$")

PROJECTS_START = "<!-- projects:start -->"
PROJECTS_END = "<!-- projects:end -->"
BOM_START = "<!-- bom:start -->"
BOM_END = "<!-- bom:end -->"
BOM_NOTE = "<!-- 本表由 hardware/bom.csv 生成，改表请改 CSV 后运行 python tools/wyvern.py check --fix -->"
BOM_COLUMNS = ("ref", "name", "qty", "spec", "optional", "note", "link")
BOM_REQUIRED = ("name", "qty")
TEMPLATE_TODO = "TODO(new-project)"
DEFAULT_LIB = "Wyvern"  # 新项目默认引用的共享库，模板固件依赖它
LOCAL_INCLUDE_RE = re.compile(r"^([ \t]*#[ \t]*include[ \t]*)<([^<>\n]+)>", re.MULTILINE)

BOARD_KEYS = {
    "label": str,
    "mcu": str,
    "family": str,
    "platform": str,
    "board": str,
    "env_extra": list,
    "build_flags": list,
    "logic_voltage": str,
    "led_pin": str,
    "led_active_low": bool,
    "led_note": str,
    "wifi": bool,
    "serial_wait": bool,
    "upload": str,
    "velxio_kind": str,
    "diagram_type": str,
    "diagram_id": str,
}

# 能用 tools/sim/avr-run.mjs 免费本地仿真的 Velxio 开发板，和 avr-run.mjs 的 BOARDS、
# .github/actions/firmware 里的判断保持一致（tools/tests 里有一致性测试）
LOCAL_SIM_BOARDS = ("arduino-uno", "arduino-nano")

SKIP_DIRS = {".git", ".pio", ".venv", "venv", "node_modules", "__pycache__", ".pytest_cache", "build"}


class WyvernError(Exception):
    """可预期的用户错误：打印信息后以非零状态退出，不打印堆栈。"""


# ---------------------------------------------------------------------------
# 模板渲染
# ---------------------------------------------------------------------------


def render(text: str, ctx: dict) -> str:
    """渲染模板文本。未知占位符直接报错，避免生成带 {{xxx}} 的半成品。"""

    def block(m: re.Match) -> str:
        kind, key, body = m.group(1), m.group(2), m.group(3)
        if key not in ctx:
            raise WyvernError(f"模板里的条件块 {{{{{kind}{key}}}}} 没有对应的值")
        keep = bool(ctx[key]) if kind == "#" else not bool(ctx[key])
        return body if keep else ""

    # 独占一行的块优先（连同标记行一起删掉，不留空行），全部处理完再处理行内块；可多层嵌套。
    for _ in range(50):
        new = _BLOCK_LINE_RE.sub(block, text)
        if new == text:
            new = _BLOCK_INLINE_RE.sub(block, text)
        if new == text:
            break
        text = new

    def var(m: re.Match) -> str:
        key = m.group(1)
        if key not in ctx:
            raise WyvernError(f"模板占位符 {{{{{key}}}}} 没有对应的值")
        value = ctx[key]
        if isinstance(value, bool):
            return "1" if value else "0"
        return str(value)

    text = _VAR_RE.sub(var, text)
    leftover = re.search(r"\{\{[#^/]?[a-z_][a-z0-9_]*\}\}", text)
    if leftover:
        raise WyvernError(f"模板标记没有配对：{leftover.group(0)}")
    return text


def sketch_name(project: str) -> str:
    """env-node → EnvNode：Arduino 草图目录名，必须以字母开头、只含字母数字。"""
    return "".join(part[:1].upper() + part[1:] for part in project.split("-"))


def validate_name(name: str) -> None:
    if not NAME_RE.match(name):
        raise WyvernError(
            f"项目名 {name!r} 不合规：只能用小写字母、数字和连字符，以字母开头，如 weather-node"
        )
    if len(name) > NAME_MAX:
        raise WyvernError(f"项目名太长（{len(name)} 个字符），不超过 {NAME_MAX} 个")


# ---------------------------------------------------------------------------
# 开发板预设
# ---------------------------------------------------------------------------


def load_boards(root: Path = ROOT) -> dict:
    path = root / "templates" / "boards.json"
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except FileNotFoundError:
        raise WyvernError(f"找不到开发板预设文件 {path}") from None
    except json.JSONDecodeError as e:
        raise WyvernError(f"{path} 不是合法 JSON：{e}") from None
    boards = {k: v for k, v in data.items() if not k.startswith("_")}
    for key, preset in boards.items():
        for field_name, typ in BOARD_KEYS.items():
            if field_name not in preset:
                raise WyvernError(f"开发板预设 {key} 缺少字段 {field_name}")
            if not isinstance(preset[field_name], typ):
                raise WyvernError(f"开发板预设 {key} 的 {field_name} 应为 {typ.__name__}")
        if bool(preset["velxio_kind"]) != bool(preset["diagram_type"]):
            raise WyvernError(f"开发板预设 {key}：velxio_kind 和 diagram_type 要么都填，要么都空")
    return boards


# ---------------------------------------------------------------------------
# new：从模板新建项目
# ---------------------------------------------------------------------------


def _ini_list(lines: list[str], indent: str = "    ") -> str:
    return "\n".join(indent + line for line in lines)


def build_context(name: str, title: str, board_key: str, preset: dict, libs: list[str]) -> dict:
    sketch = sketch_name(name)
    lib_lines = [f"{lib}=symlink://../../../libraries/{lib}" for lib in libs]
    build_flags = list(preset["build_flags"])
    # Velxio 读取的编译产物：AVR 用 .hex，ESP32 用 .bin（旁边要有 bootloader.bin 和 partitions.bin），
    # RP2040 用 .elf（PlatformIO 一定会生成）。
    fw_key, fw_ext = {"avr": ("firmware", "hex"), "esp32": ("firmware", "bin")}.get(
        preset["family"], ("elf", "elf")
    )
    return {
        "name": name,
        "title": title,
        "has_title": title != name,
        "sketch": sketch,
        "board_key": board_key,
        "env_name": board_key,
        "board_label": preset["label"],
        "mcu": preset["mcu"],
        "family": preset["family"],
        "pio_platform": preset["platform"],
        "pio_board": preset["board"],
        "env_extra": "\n".join(preset["env_extra"]),
        "has_env_extra": bool(preset["env_extra"]),
        "build_flags": _ini_list(build_flags),
        "has_build_flags": bool(build_flags),
        "logic_voltage": preset["logic_voltage"],
        "logic_5v": preset["logic_voltage"].startswith("5V"),
        "led_pin": preset["led_pin"],
        "led_active_low": preset["led_active_low"],
        "led_note": preset["led_note"],
        "upload": preset["upload"],
        "wifi": preset["wifi"],
        "serial_wait": preset["serial_wait"],
        "sim": bool(preset["velxio_kind"]),
        "local_sim": preset["velxio_kind"] in LOCAL_SIM_BOARDS,
        "velxio_kind": preset["velxio_kind"],
        "diagram_type": preset["diagram_type"],
        "diagram_id": preset["diagram_id"],
        "fw_key": fw_key,
        "fw_ext": fw_ext,
        "libs": bool(libs),
        "lib_deps": _ini_list(lib_lines),
        "lib_list": ", ".join(libs),
        "lib_paths": "\n".join(f'      - "libraries/{lib}/**"' for lib in libs),
        "year": _dt.date.today().year,
        "date": _dt.date.today().isoformat(),
        "todo": TEMPLATE_TODO,
    }


def _template_files(template_dir: Path):
    for path in sorted(template_dir.rglob("*")):
        if path.is_file() and not any(part in SKIP_DIRS for part in path.parts):
            yield path


def render_tree(template_dir: Path, dest: Path, ctx: dict) -> list[Path]:
    """把模板目录渲染到 dest。文件名以 .if-<flag> 结尾的只在 flag 为真时生成。"""
    written = []
    for src in _template_files(template_dir):
        rel = src.relative_to(template_dir)
        parts = list(rel.parts)
        m = COND_SUFFIX_RE.search(parts[-1])
        if m:
            flag = m.group(1)
            if flag not in ctx:
                raise WyvernError(f"模板文件 {rel} 的条件 {flag} 没有对应的值")
            if not ctx[flag]:
                continue
            parts[-1] = parts[-1][: m.start()]
        parts = [p.replace(SKETCH_DIR_TOKEN, ctx["sketch"]) for p in parts]
        out = dest.joinpath(*parts)
        text = src.read_text(encoding="utf-8")
        try:
            rendered = render(text, ctx)
        except WyvernError as e:
            raise WyvernError(f"{rel}: {e}") from None
        out.parent.mkdir(parents=True, exist_ok=True)
        with open(out, "w", encoding="utf-8", newline="\n") as f:
            f.write(rendered)
        written.append(out)
    return written


def add_project_row(readme: Path, name: str, platform: str, summary: str) -> bool:
    """在根 README 的项目表里追加一行；已存在时不重复添加。返回是否改动了文件。"""
    text = readme.read_text(encoding="utf-8")
    if PROJECTS_START not in text or PROJECTS_END not in text:
        raise WyvernError(f"{readme} 里找不到项目表标记 {PROJECTS_START} / {PROJECTS_END}")
    link = f"(projects/{name}/)"
    head, rest = text.split(PROJECTS_START, 1)
    table, tail = rest.split(PROJECTS_END, 1)
    if link in table:
        return False
    row = f"| [{name}]{link} | {platform} | {summary} |\n"
    table = table.rstrip("\n") + "\n" + row
    with open(readme, "w", encoding="utf-8", newline="\n") as f:
        f.write(head + PROJECTS_START + table + PROJECTS_END + tail)
    return True


def cmd_new(args, root: Path = ROOT) -> int:
    name = args.name
    validate_name(name)
    boards = load_boards(root)
    if args.board not in boards:
        raise WyvernError(f"没有开发板预设 {args.board!r}，可选：{', '.join(boards)}")
    preset = boards[args.board]
    # 模板固件本身就用共享库 Wyvern（按行读串口、开机秒数等），所以总是引用；--lib 再加别的
    libs = [DEFAULT_LIB, *(lib for lib in dict.fromkeys(args.lib or []) if lib != DEFAULT_LIB)]
    for lib in libs:
        if not (root / "libraries" / lib).is_dir():
            raise WyvernError(f"共享库 libraries/{lib} 不存在")
    dest = root / "projects" / name
    workflow = root / ".github" / "workflows" / f"{name}.yml"
    if dest.exists():
        raise WyvernError(f"{dest.relative_to(root)} 已存在，换个名字或先删掉")
    if workflow.exists():
        raise WyvernError(f"{workflow.relative_to(root)} 已存在")
    title = args.title or name
    ctx = build_context(name, title, args.board, preset, libs)

    written = render_tree(root / "templates" / "project", dest, ctx)
    sync_bom(dest, fix=True)  # 模板 README 里的物料表按 bom.csv 生成
    wf_text = render((root / "templates" / "workflow.yml").read_text(encoding="utf-8"), ctx)
    workflow.parent.mkdir(parents=True, exist_ok=True)
    with open(workflow, "w", encoding="utf-8", newline="\n") as f:
        f.write(wf_text)
    written.append(workflow)

    if not args.no_readme:
        for readme in root_readmes(root):
            # 中文 README 直接用标题；其他语言的表先放占位，提醒补上译文
            summary = title if readme.name == "README.md" else f"{TEMPLATE_TODO}: {title}"
            if add_project_row(readme, name, preset["label"], summary):
                written.append(readme)

    out = sys.stdout
    print(f"已新建 projects/{name}/（{preset['label']}），写入 {len(written)} 个文件：", file=out)
    for p in written:
        print(f"  {p.relative_to(root).as_posix()}", file=out)
    print(
        "\n下一步：\n"
        f"  1. 搜索 {TEMPLATE_TODO}，把模板里的占位内容换成你的项目内容"
        "（包括根目录英文、意大利语 README 项目表里的说明）\n"
        f"  2. 在 projects/{name}/hardware/bom.csv 里写物料，然后运行 python tools/wyvern.py check --fix\n"
        f"  3. cd projects/{name}/firmware && pio run   # 编译\n"
        "  4. 提交前运行 python tools/wyvern.py check",
        file=out,
    )
    return 0


# ---------------------------------------------------------------------------
# BOM：hardware/bom.csv → Markdown 表
# ---------------------------------------------------------------------------


@dataclass
class BomRow:
    ref: str
    name: str
    qty: int
    spec: str
    optional: bool
    note: str
    link: str


_TRUE = {"yes", "y", "true", "1", "是", "可选", "x"}
_FALSE = {"", "no", "n", "false", "0", "否"}


def read_bom(path: Path) -> list[BomRow]:
    """读取 BOM CSV。接受 UTF-8 和带 BOM 的 UTF-8（Excel 另存为 CSV UTF-8 的格式）。"""
    text = path.read_text(encoding="utf-8-sig")
    reader = csv.DictReader(io.StringIO(text))
    if reader.fieldnames is None:
        raise WyvernError(f"{path}: 空文件，至少要有表头 {','.join(BOM_COLUMNS)}")
    header = [h.strip() for h in reader.fieldnames]
    unknown = [h for h in header if h not in BOM_COLUMNS]
    missing = [h for h in BOM_REQUIRED if h not in header]
    if unknown:
        raise WyvernError(f"{path}: 不认识的列 {unknown}，可用的列：{','.join(BOM_COLUMNS)}")
    if missing:
        raise WyvernError(f"{path}: 缺少必填列 {missing}")
    rows = []
    for lineno, raw in enumerate(reader, start=2):
        rec = {k.strip(): (v or "").strip() for k, v in raw.items() if k is not None}
        if not any(rec.values()):
            continue
        if not rec.get("name"):
            raise WyvernError(f"{path}:{lineno}: name（物料名）不能为空")
        try:
            qty = int(rec.get("qty", ""))
        except ValueError:
            raise WyvernError(f"{path}:{lineno}: qty 应为正整数，实际是 {rec.get('qty')!r}") from None
        if qty <= 0:
            raise WyvernError(f"{path}:{lineno}: qty 应为正整数，实际是 {qty}")
        opt_raw = rec.get("optional", "").lower()
        if opt_raw in _TRUE:
            optional = True
        elif opt_raw in _FALSE:
            optional = False
        else:
            raise WyvernError(f"{path}:{lineno}: optional 只能填 yes/no，实际是 {rec.get('optional')!r}")
        link = rec.get("link", "")
        if link and not re.match(r"^https?://", link):
            raise WyvernError(f"{path}:{lineno}: link 应以 http:// 或 https:// 开头")
        rows.append(
            BomRow(
                ref=rec.get("ref", ""),
                name=rec["name"],
                qty=qty,
                spec=rec.get("spec", ""),
                optional=optional,
                note=rec.get("note", ""),
                link=link,
            )
        )
    refs = [r.ref for r in rows if r.ref]
    dup = sorted({r for r in refs if refs.count(r) > 1})
    if dup:
        raise WyvernError(f"{path}: 编号重复 {dup}")
    return rows


def _cell(text: str) -> str:
    return text.replace("|", "\\|").replace("\n", " ")


def render_bom(rows: list[BomRow]) -> str:
    has_ref = any(r.ref for r in rows)
    head = (["编号"] if has_ref else []) + ["物料", "规格", "数量", "说明"]
    lines = ["| " + " | ".join(head) + " |", "|" + "|".join([" --- "] * len(head)) + "|"]
    for r in rows:
        name = f"[{_cell(r.name)}]({r.link})" if r.link else _cell(r.name)
        if r.optional:
            name += "（可选）"
        cells = ([_cell(r.ref)] if has_ref else []) + [name, _cell(r.spec), str(r.qty), _cell(r.note)]
        lines.append("| " + " | ".join(cells) + " |")
    return "\n".join(lines) + "\n"


def bom_block(rows: list[BomRow]) -> str:
    return f"{BOM_START}\n{BOM_NOTE}\n\n{render_bom(rows)}{BOM_END}"


def sync_bom(project: Path, fix: bool) -> list[str]:
    """检查（或修复）README 里的物料表与 hardware/bom.csv 一致。返回问题描述。"""
    csv_path = project / "hardware" / "bom.csv"
    readme = project / "README.md"
    if not csv_path.exists():
        return []
    rows = read_bom(csv_path)
    if not readme.exists():
        return []
    text = readme.read_text(encoding="utf-8")
    if BOM_START not in text or BOM_END not in text:
        return [f"README.md 里没有物料表标记 {BOM_START} / {BOM_END}，无法同步 hardware/bom.csv"]
    pattern = re.compile(re.escape(BOM_START) + r".*?" + re.escape(BOM_END), re.DOTALL)
    expected = bom_block(rows)
    current = pattern.search(text).group(0)
    if current == expected:
        return []
    if fix:
        new_text = pattern.sub(lambda _m: expected, text, count=1)
        with open(readme, "w", encoding="utf-8", newline="\n") as f:
            f.write(new_text)
        return []
    return ["README.md 的物料表和 hardware/bom.csv 不一致，运行 python tools/wyvern.py check --fix"]


def resolve_project(arg: str, root: Path) -> Path:
    """接受路径（projects/env-node）或项目名（env-node）。"""
    path = Path(arg)
    if not path.is_absolute():
        path = Path.cwd() / path
    if not path.exists() and (root / "projects" / arg).is_dir():
        path = root / "projects" / arg
    return path.resolve()


def cmd_bom(args, root: Path = ROOT) -> int:
    project = resolve_project(args.project, root)
    csv_path = project / "hardware" / "bom.csv"
    if not csv_path.exists():
        raise WyvernError(f"找不到 {csv_path}")
    rows = read_bom(csv_path)
    sys.stdout.write(render_bom(rows))
    return 0


# ---------------------------------------------------------------------------
# sim-pack：打包成 Velxio 网页版可导入的 zip（Wokwi 项目格式）
# ---------------------------------------------------------------------------

CODE_EXTS = {".ino", ".h", ".hpp", ".cpp", ".cc", ".c"}
NEVER_PACK = {"secrets.h", "secrets.example.h"}
_PIO_REF_RE = re.compile(r"\$\{(env(?::[A-Za-z0-9_.-]+)?)\.([a-z_]+)\}")


def read_pio_ini(path: Path):
    import configparser

    cfg = configparser.ConfigParser(interpolation=None, strict=False, inline_comment_prefixes=(";",))
    cfg.optionxform = str  # 保留大小写
    cfg.read(path, encoding="utf-8")
    return cfg


def _pio_lines(value: str) -> list[str]:
    return [line.strip() for line in value.splitlines() if line.strip() and not line.strip().startswith(";")]


def pio_option(cfg, env: str, option: str, _depth: int = 0) -> list[str]:
    """读取某个环境的多行选项，处理 extends 继承、[env] 公共段和 ${env:xxx.option} 引用。"""
    if _depth > 10:
        raise WyvernError(f"platformio.ini 里 {env} 的 extends 或引用层级过深")
    section = f"env:{env}"
    if not cfg.has_section(section):
        raise WyvernError(f"platformio.ini 里没有 [{section}]")
    if cfg.has_option(section, option):
        raw = cfg.get(section, option)
    else:
        parent = cfg.get(section, "extends", fallback="").strip()
        if parent:
            return pio_option(cfg, parent.split(":", 1)[-1], option, _depth + 1)
        raw = cfg.get("env", option, fallback="") if cfg.has_section("env") else ""
    out: list[str] = []
    for line in _pio_lines(raw):
        m = _PIO_REF_RE.fullmatch(line)
        if m:
            ref_section, ref_option = m.group(1), m.group(2)
            if ref_section == "env":
                out.extend(_pio_lines(cfg.get("env", ref_option, fallback="")))
            else:
                out.extend(pio_option(cfg, ref_section.split(":", 1)[1], ref_option, _depth + 1))
        else:
            out.append(line)
    return out


def parse_defines(flags: list[str]) -> list[tuple[str, str]]:
    """从 build_flags 里取出 -D 宏，其余参数忽略。"""
    import shlex

    tokens: list[str] = []
    for line in flags:
        tokens.extend(shlex.split(line))
    defines = []
    i = 0
    while i < len(tokens):
        tok = tokens[i]
        if tok == "-D" and i + 1 < len(tokens):
            body = tokens[i + 1]
            i += 2
        elif tok.startswith("-D") and len(tok) > 2:
            body = tok[2:]
            i += 1
        else:
            i += 1
            continue
        name, _, value = body.partition("=")
        defines.append((name, value if value else "1"))
    return defines


def library_names(lib_deps: list[str]) -> list[str]:
    """PlatformIO 的 owner/Name@^1.2 → Arduino 库名 Name；本地 symlink:// 和 file:// 库不在此列。"""
    names = []
    for dep in lib_deps:
        if "://" in dep:
            continue
        name = dep.split("@", 1)[0].strip()
        name = name.split("/", 1)[-1].strip()
        if name and name not in names:
            names.append(name)
    return names


def sim_pack(project: Path, out: Path | None = None) -> Path:
    import zipfile

    project = project.resolve()
    sim = project / "sim"
    diagram = sim / "diagram.json"
    ini_path = project / "firmware" / "platformio.ini"
    if not diagram.exists():
        raise WyvernError(f"{project.name} 没有 sim/diagram.json，不能打包仿真工程")
    if not ini_path.exists():
        raise WyvernError(f"找不到 {ini_path}")
    cfg = read_pio_ini(ini_path)
    src_dir = project / "firmware" / cfg.get("platformio", "src_dir", fallback="src").strip()
    default_env = cfg.get("platformio", "default_envs", fallback="").split(",")[0].strip()
    env = "sim" if cfg.has_section("env:sim") else default_env
    if not env:
        raise WyvernError("platformio.ini 里既没有 [env:sim] 也没有 default_envs")

    defines = parse_defines(pio_option(cfg, env, "build_flags"))
    lib_deps = pio_option(cfg, env, "lib_deps")
    libs_txt = sim / "libraries.txt"
    if libs_txt.exists():
        libraries = [
            line.strip()
            for line in libs_txt.read_text(encoding="utf-8").splitlines()
            if line.strip() and not line.strip().startswith("#")
        ]
    else:
        libraries = library_names(lib_deps)

    files: dict[str, str] = {}

    def add_sources(directory: Path, origin: str) -> None:
        for f in sorted(directory.iterdir()):
            if not f.is_file() or f.suffix.lower() not in CODE_EXTS or f.name in NEVER_PACK:
                continue
            if f.name in files:
                raise WyvernError(f"{origin} 里的 {f.name} 与已有文件重名，网页版工程是平铺的，无法打包")
            files[f.name] = f.read_text(encoding="utf-8")

    add_sources(src_dir, src_dir.name)
    # 本地共享库（symlink:// 或 file://）的源码一并平铺进去
    for dep in lib_deps:
        if "://" not in dep:
            continue
        rel = dep.split("://", 1)[1]
        lib_dir = (ini_path.parent / rel).resolve()
        for sub in (lib_dir / "src", lib_dir):
            if sub.is_dir():
                add_sources(sub, lib_dir.name)
                break

    # 网页版工程是平铺的：#include <Wyvern.h> 这类指向已打包文件的尖括号写法改成引号。
    # Arduino 编译时不把草图目录加进 -I，尖括号只在库目录里找，平铺后就找不到了
    def quote_local(m: re.Match) -> str:
        return f'{m.group(1)}"{m.group(2)}"' if m.group(2) in files else m.group(0)

    for name, text in files.items():
        files[name] = LOCAL_INCLUDE_RE.sub(quote_local, text)

    inos = [name for name in files if name.endswith(".ino")]
    if len(inos) != 1:
        raise WyvernError(f"{src_dir} 里应当正好有一个 .ino，实际 {len(inos)} 个")
    if defines:
        header = f"// 由 tools/wyvern.py sim-pack 生成：platformio.ini [env:{env}] 的编译参数\n"
        header += "".join(f"#define {name} {value}\n" for name, value in defines)
        files[inos[0]] = header + "\n" + files[inos[0]]

    out = out or (sim / "build" / f"{project.name}-velxio.zip")
    out.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(out, "w", compression=zipfile.ZIP_DEFLATED) as z:
        z.writestr("diagram.json", diagram.read_text(encoding="utf-8"))
        for name in sorted(files):
            z.writestr(name, files[name])
        if libraries:
            z.writestr("libraries.txt", "# 由 tools/wyvern.py sim-pack 生成\n" + "\n".join(libraries) + "\n")
    return out


def cmd_sim_pack(args, root: Path = ROOT) -> int:
    project = resolve_project(args.project, root)
    out = Path(args.output).resolve() if args.output else None
    path = sim_pack(project, out)
    print(f"已生成 {path}")
    print("在 velxio.dev 点文件树上方的“打开”图标，选择这个 zip 即可导入电路和代码。")
    return 0


# ---------------------------------------------------------------------------
# sim：在本机跑仿真场景（Uno / Nano，免费）
# ---------------------------------------------------------------------------

DEFAULT_SIM_TIMEOUT_MS = 10000  # 与 .github/actions/firmware 的 sim-timeout-ms 默认值一致


def sim_timeout_ms(project: Path, root: Path) -> int:
    """项目工作流里的 sim-timeout-ms（CI 的本地仿真和 Velxio 共用这一个值）。"""
    wf = root / ".github" / "workflows" / f"{project.name}.yml"
    if wf.exists():
        m = re.search(r"^\s*sim-timeout-ms:\s*[\"']?(\d+)", wf.read_text(encoding="utf-8"), re.MULTILINE)
        if m:
            return int(m.group(1))
    return DEFAULT_SIM_TIMEOUT_MS


def sim_commands(project: Path, root: Path, build: bool, timeout_ms: int | None, echo: bool) -> list[list[str]]:
    """本地仿真要依次执行的命令：安装运行器依赖（缺时）→ 编译仿真固件 → 跑场景。"""
    toml_path = project / "sim" / "velxio.toml"
    if not toml_path.exists():
        raise WyvernError(f"{project.name} 没有仿真工程（sim/velxio.toml）")
    board = _read_toml(toml_path).get("velxio", {}).get("board", "")
    if board not in LOCAL_SIM_BOARDS:
        raise WyvernError(
            f"本地仿真只支持 {'、'.join(LOCAL_SIM_BOARDS)}，{project.name} 用的是 {board or '未知开发板'}；"
            "ESP32 等开发板用 velxio-cli run 或 velxio.dev 网页版（见 docs/velxio.md）"
        )
    runner = root / "tools" / "sim"
    cmds: list[list[str]] = []
    if not (runner / "node_modules" / "avr8js").is_dir():
        cmds.append(["npm", "ci", "--prefix", str(runner), "--ignore-scripts", "--no-audit", "--no-fund"])
    if build:
        cmds.append(["pio", "run", "-d", str(project / "firmware"), "-e", "sim"])
    run = ["node", str(runner / "avr-run.mjs"), str(project / "sim"), "--timeout",
           str(timeout_ms if timeout_ms is not None else sim_timeout_ms(project, root))]
    if echo:
        run.append("--echo")
    cmds.append(run)
    return cmds


def cmd_sim(args, root: Path = ROOT) -> int:
    project = resolve_project(args.project, root)
    cmds = sim_commands(project, root, not args.no_build, args.timeout, args.echo)
    for cmd in cmds:
        exe = shutil.which(cmd[0])
        if exe is None:
            hint = {"node": "装 Node.js 20 或更新", "npm": "装 Node.js 20 或更新",
                    "pio": "装 PlatformIO（pip install platformio），或加 --no-build 用已有固件"}[cmd[0]]
            raise WyvernError(f"找不到 {cmd[0]}：{hint}")
        print("$ " + " ".join(cmd), flush=True)
        code = subprocess.run([exe, *cmd[1:]], check=False).returncode  # noqa: S603 命令由本工具拼出
        if code != 0:
            return code
    return 0


# ---------------------------------------------------------------------------
# check：仓库结构、链接、密钥、仿真工程
# ---------------------------------------------------------------------------


@dataclass
class Report:
    errors: list[str] = field(default_factory=list)
    warnings: list[str] = field(default_factory=list)

    def error(self, where: str, msg: str) -> None:
        self.errors.append(f"{where}: {msg}")

    def warn(self, where: str, msg: str) -> None:
        self.warnings.append(f"{where}: {msg}")


def tracked_files(root: Path) -> list[Path]:
    """git 跟踪的文件 + 未被忽略的新文件；不是 git 仓库时退回遍历目录。"""
    git = shutil.which("git")
    if git and (root / ".git").exists():
        try:
            out = subprocess.run(  # noqa: S603 固定的 git 命令，参数里只有仓库路径
                [git, "-C", str(root), "ls-files", "-z", "--cached", "--others", "--exclude-standard"],
                check=True,
                capture_output=True,
            ).stdout
            files = {root / p for p in out.decode("utf-8").split("\0") if p}
            return sorted(p for p in files if p.exists())
        except (OSError, subprocess.CalledProcessError):
            pass
    result = []
    for dirpath, dirnames, filenames in os.walk(root):
        dirnames[:] = [d for d in dirnames if d not in SKIP_DIRS]
        result.extend(Path(dirpath) / f for f in filenames)
    return sorted(result)


_FENCE_RE = re.compile(r"^(```|~~~).*?^\1", re.DOTALL | re.MULTILINE)
_INLINE_CODE_RE = re.compile(r"`[^`\n]*`")
_LINK_RE = re.compile(r"!?\[[^\]\n]*\]\(([^)\s]+)(?:\s+\"[^\"]*\")?\)")
_HTML_LINK_RE = re.compile(r"""(?:href|src)=["']([^"']+)["']""")


def markdown_links(text: str) -> list[str]:
    text = _FENCE_RE.sub("", text)
    text = _INLINE_CODE_RE.sub("", text)
    return _LINK_RE.findall(text) + _HTML_LINK_RE.findall(text)


def check_links(root: Path, md_files: list[Path], report: Report) -> None:
    for md in md_files:
        rel = md.relative_to(root).as_posix()
        for target in markdown_links(md.read_text(encoding="utf-8")):
            if re.match(r"^[a-z][a-z0-9+.-]*:", target, re.IGNORECASE) or target.startswith("#"):
                continue  # 外链、mailto、页内锚点
            path = target.split("#", 1)[0].split("?", 1)[0]
            if not path:
                continue
            resolved = (root / path.lstrip("/")) if path.startswith("/") else (md.parent / path)
            if not resolved.exists():
                report.error(rel, f"链接指向不存在的路径 {target}")


def _read_toml(path: Path) -> dict:
    text = path.read_text(encoding="utf-8")
    if _toml is not None:
        return _toml.loads(text)
    # Python 3.10 没有 tomllib：只解析 velxio.toml 用到的 [section] 和 key = "value" / 数字
    data: dict = {}
    section = data
    for line in text.splitlines():
        line = line.split("#", 1)[0].strip()
        if not line:
            continue
        m = re.match(r"^\[([A-Za-z0-9_.-]+)\]$", line)
        if m:
            section = data.setdefault(m.group(1), {})
            continue
        m = re.match(r'^([A-Za-z0-9_-]+)\s*=\s*(?:"([^"]*)"|(\d+))$', line)
        if m:
            section[m.group(1)] = m.group(2) if m.group(2) is not None else int(m.group(3))
    return data


def check_sim(project: Path, root: Path, report: Report) -> None:
    sim = project / "sim"
    toml_path = sim / "velxio.toml"
    if not toml_path.exists():
        return
    rel = toml_path.relative_to(root).as_posix()
    try:
        conf = _read_toml(toml_path).get("velxio", {})
    except Exception as e:  # noqa: BLE001 - 任何解析错误都报给用户
        report.error(rel, f"无法解析：{e}")
        return
    if conf.get("version") != 1:
        report.error(rel, "[velxio] 里需要 version = 1")
    diagram_name = conf.get("diagram", "diagram.json")
    diagram = sim / diagram_name
    if not diagram.exists():
        report.error(rel, f"diagram 指向的 {diagram_name} 不存在")
    else:
        check_diagram(diagram, root, report)
    scenario = conf.get("scenario")
    if scenario and not (sim / scenario).exists():
        report.error(rel, f"scenario 指向的 {scenario} 不存在")
    if not conf.get("firmware") and not conf.get("elf"):
        report.error(rel, "需要 firmware（编译产物路径）")


def check_diagram(path: Path, root: Path, report: Report) -> None:
    rel = path.relative_to(root).as_posix()
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except json.JSONDecodeError as e:
        report.error(rel, f"不是合法 JSON：{e}")
        return
    parts = data.get("parts")
    if data.get("version") != 1 or not isinstance(parts, list) or not parts:
        report.error(rel, "需要 version: 1 和非空的 parts 列表")
        return
    ids = [p.get("id") for p in parts]
    if any(not isinstance(i, str) or not i for i in ids):
        report.error(rel, "每个 part 都要有字符串 id")
        return
    dup = sorted({i for i in ids if ids.count(i) > 1})
    if dup:
        report.error(rel, f"part id 重复：{dup}")
    known = set(ids)
    for conn in data.get("connections", []):
        if not isinstance(conn, list) or len(conn) < 2:
            report.error(rel, f"连线格式不对：{conn}")
            continue
        for end in conn[:2]:
            part_id = str(end).split(":", 1)[0]
            if part_id.startswith("$"):
                continue  # $serialMonitor 等编辑器内置的虚拟元件
            if part_id not in known:
                report.error(rel, f"连线 {end} 引用了不存在的元件 {part_id}")


def check_project(project: Path, root: Path, files: set[Path], report: Report, fix: bool) -> None:
    name = project.name
    rel = project.relative_to(root).as_posix()
    if not NAME_RE.match(name):
        report.error(rel, "目录名应为小写字母、数字和连字符，如 weather-node")
    for required in ("README.md", "ROADMAP.md"):
        if not (project / required).exists():
            report.error(rel, f"缺少 {required}")
    firmware = project / "firmware"
    if firmware.is_dir() and not (firmware / "platformio.ini").exists():
        report.error(rel, "firmware/ 下缺少 platformio.ini")
    workflow = root / ".github" / "workflows" / f"{name}.yml"
    if not workflow.exists():
        report.error(rel, f"缺少 CI 工作流 .github/workflows/{name}.yml")
    elif f"projects/{name}/" not in workflow.read_text(encoding="utf-8"):
        report.error(workflow.relative_to(root).as_posix(), f"paths 过滤里没有 projects/{name}/**")

    for cfg in project.rglob("config.h"):
        if any(part in SKIP_DIRS for part in cfg.parts):
            continue
        text = cfg.read_text(encoding="utf-8", errors="replace")
        if '"secrets.h"' in text and not (cfg.parent / "secrets.example.h").exists():
            report.error(cfg.relative_to(root).as_posix(), "引用了 secrets.h，但同目录没有 secrets.example.h")

    try:
        for problem in sync_bom(project, fix):
            report.error(rel, problem)
    except WyvernError as e:
        report.error(rel, str(e))

    check_sim(project, root, report)

    for f in files:
        if project in f.parents and f.suffix in {".md", ".h", ".ino", ".cpp", ".ini", ".csv", ".yml"}:
            try:
                if TEMPLATE_TODO in f.read_text(encoding="utf-8", errors="replace"):
                    report.warn(f.relative_to(root).as_posix(), f"还有模板占位 {TEMPLATE_TODO} 没填")
            except OSError:
                pass


def root_readmes(root: Path) -> list[Path]:
    """根目录下带项目表标记的 README（中文版必有，英文、意大利语版有标记时一并维护）。"""
    result = []
    for readme in sorted(root.glob("README*.md")):
        text = readme.read_text(encoding="utf-8")
        if PROJECTS_START in text and PROJECTS_END in text:
            result.append(readme)
    return result


def check_root_readme(root: Path, projects: list[Path], report: Report) -> None:
    main = root / "README.md"
    if not main.exists():
        report.error("README.md", "缺少根 README")
        return
    readmes = root_readmes(root)
    if main not in readmes:
        report.error("README.md", f"缺少项目表标记 {PROJECTS_START} / {PROJECTS_END}")
    actual = {p.name for p in projects}
    for readme in readmes:
        text = readme.read_text(encoding="utf-8")
        table = text.split(PROJECTS_START, 1)[1].split(PROJECTS_END, 1)[0]
        listed = set(re.findall(r"\(projects/([^/)]+)/?\)", table))
        for missing in sorted(actual - listed):
            report.error(readme.name, f"项目表里没有 projects/{missing}/")
        for extra in sorted(listed - actual):
            report.error(readme.name, f"项目表里的 projects/{extra}/ 不存在")
        if TEMPLATE_TODO in table:
            report.warn(readme.name, f"项目表里还有 {TEMPLATE_TODO} 占位，补上这个语言的说明")


def check_shared_libraries(root: Path, report: Report) -> None:
    """libraries/ 下的共享库交给 tools/check_libraries.py（存在时）检查元数据。"""
    libs_dir = root / "libraries"
    checker = root / "tools" / "check_libraries.py"
    if not libs_dir.is_dir() or not checker.exists():
        return
    import importlib.util

    spec = importlib.util.spec_from_file_location("wyvern_check_libraries", checker)
    if spec is None or spec.loader is None:
        return
    module = importlib.util.module_from_spec(spec)
    try:
        spec.loader.exec_module(module)
        check_library = module.check_library
    except Exception as e:  # noqa: BLE001 - 检查脚本本身出错也要报告
        report.error("tools/check_libraries.py", f"无法加载：{e}")
        return
    for lib in sorted(p for p in libs_dir.iterdir() if p.is_dir()):
        for problem in check_library(lib) or []:
            report.error(lib.relative_to(root).as_posix(), str(problem))


def run_check(root: Path = ROOT, fix: bool = False) -> Report:
    report = Report()
    try:
        load_boards(root)
    except WyvernError as e:
        report.error("templates/boards.json", str(e))

    files = tracked_files(root)
    file_set = set(files)
    for f in files:
        if f.name == "secrets.h":
            report.error(f.relative_to(root).as_posix(), "secrets.h 不能进仓库（应被 .gitignore 排除）")

    projects_dir = root / "projects"
    projects = sorted(p for p in projects_dir.iterdir() if p.is_dir()) if projects_dir.is_dir() else []
    for project in projects:
        check_project(project, root, file_set, report, fix)
    check_root_readme(root, projects, report)
    check_shared_libraries(root, report)

    md_files = [
        f for f in files if f.suffix.lower() == ".md" and "templates" not in f.relative_to(root).parts[:1]
    ]
    check_links(root, md_files, report)
    return report


def cmd_check(args, root: Path = ROOT) -> int:
    report = run_check(root, fix=args.fix)
    for w in report.warnings:
        print(f"提醒  {w}")
    for e in report.errors:
        print(f"错误  {e}")
    if report.errors:
        print(f"\n共 {len(report.errors)} 个错误，{len(report.warnings)} 个提醒。")
        return 1
    print(f"检查通过（{len(report.warnings)} 个提醒）。")
    return 0


def cmd_boards(args, root: Path = ROOT) -> int:
    boards = load_boards(root)
    width = max(len(k) for k in boards)
    for key, b in boards.items():
        extras = []
        if b["wifi"]:
            extras.append("WiFi")
        if b["velxio_kind"]:
            extras.append("Velxio 仿真")
        suffix = f"  [{', '.join(extras)}]" if extras else ""
        print(f"{key.ljust(width)}  {b['label']}（{b['mcu']}，{b['logic_voltage']}）{suffix}")
    return 0


# ---------------------------------------------------------------------------
# 入口
# ---------------------------------------------------------------------------


def build_parser() -> argparse.ArgumentParser:
    p = argparse.ArgumentParser(
        prog="wyvern",
        description="Wyvern 仓库工具：新建项目、检查仓库、渲染物料清单、打包和运行仿真。",
    )
    p.add_argument("--root", type=Path, default=ROOT, help=argparse.SUPPRESS)
    sub = p.add_subparsers(dest="command", required=True)

    sub.add_parser("boards", help="列出开发板预设").set_defaults(func=cmd_boards)

    new = sub.add_parser("new", help="从模板新建项目")
    new.add_argument("name", help="项目名，小写加连字符，如 weather-node")
    new.add_argument("--board", required=True, help="开发板预设，见 boards 子命令")
    new.add_argument("--title", help="一句话说明，写进 README 标题和根项目表")
    new.add_argument(
        "--lib",
        action="append",
        metavar="库名",
        help=f"另外引用 libraries/ 下的共享库，可重复（{DEFAULT_LIB} 总会引用）",
    )
    new.add_argument("--no-readme", action="store_true", help="不改根 README 的项目表")
    new.set_defaults(func=cmd_new)

    chk = sub.add_parser("check", help="检查仓库结构、链接、密钥文件、物料表和仿真工程")
    chk.add_argument("--fix", action="store_true", help="重新生成 README 里的物料表")
    chk.set_defaults(func=cmd_check)

    bom = sub.add_parser("bom", help="把 hardware/bom.csv 渲染成 Markdown 表")
    bom.add_argument("project", help="项目名或目录，如 env-node 或 projects/env-node")
    bom.set_defaults(func=cmd_bom)

    pack = sub.add_parser("sim-pack", help="把项目打包成 Velxio 网页版可导入的 zip")
    pack.add_argument("project", help="项目名或目录，如 env-node 或 projects/env-node")
    pack.add_argument("-o", "--output", help="输出路径，默认 sim/build/<项目名>-velxio.zip")
    pack.set_defaults(func=cmd_sim_pack)

    sim = sub.add_parser("sim", help="在本机跑 Uno / Nano 项目的仿真场景（免费，不需要 Velxio 账号）")
    sim.add_argument("project", help="项目名或目录，如 plant-waterer")
    sim.add_argument("--no-build", action="store_true", help="不重新编译，直接用已有的仿真固件")
    sim.add_argument("--timeout", type=int, metavar="毫秒", help="仿真时间预算，默认取项目工作流的 sim-timeout-ms")
    sim.add_argument("--echo", action="store_true", help="同时打印固件的串口输出")
    sim.set_defaults(func=cmd_sim)
    return p


def main(argv: list[str] | None = None) -> int:
    # Windows 控制台或重定向时避免因编码问题崩溃
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            try:
                stream.reconfigure(errors="replace")
            except (ValueError, OSError):
                pass
    args = build_parser().parse_args(argv)
    try:
        return args.func(args, root=args.root.resolve())
    except WyvernError as e:
        print(f"错误：{e}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
