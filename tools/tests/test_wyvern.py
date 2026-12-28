"""tools/wyvern.py 的测试：python -m pytest tools/tests"""

from __future__ import annotations

import io
import json
import shutil
import sys
import tempfile
import unittest
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))

import wyvern  # noqa: E402

REPO = HERE.parent.parent

MIN_README = f"""# 测试仓库

{wyvern.PROJECTS_START}
| 项目 | 平台 | 说明 |
| --- | --- | --- |
{wyvern.PROJECTS_END}
"""


def make_repo(tmp: Path) -> Path:
    """在临时目录里搭一个最小仓库：模板、工具、根 README。"""
    root = tmp / "repo"
    shutil.copytree(REPO / "templates", root / "templates")
    # 模板固件依赖共享库 Wyvern，新项目总会引用它
    shutil.copytree(REPO / "libraries" / "Wyvern", root / "libraries" / "Wyvern")
    (root / "projects").mkdir()
    (root / "README.md").write_text(MIN_README, encoding="utf-8")
    # 模板里链接到的仓库级文档，放空壳即可
    for doc in ("velxio.md", "wiring-and-bom.md", "boards.md", "firmware-guide.md"):
        (root / "docs").mkdir(exist_ok=True)
        (root / "docs" / doc).write_text("# stub\n", encoding="utf-8")
    (root / "tools").mkdir()
    return root


def run(root: Path, *argv: str) -> tuple[int, str]:
    buf = io.StringIO()
    with redirect_stdout(buf), redirect_stderr(buf):
        code = wyvern.main(["--root", str(root), *argv])
    return code, buf.getvalue()


class RenderTest(unittest.TestCase):
    def test_variables(self):
        self.assertEqual(wyvern.render("a {{x}} b", {"x": 1}), "a 1 b")
        self.assertEqual(wyvern.render("{{flag}}", {"flag": True}), "1")
        self.assertEqual(wyvern.render("{{flag}}", {"flag": False}), "0")

    def test_unknown_variable_is_an_error(self):
        with self.assertRaises(wyvern.WyvernError):
            wyvern.render("{{nope}}", {})

    def test_github_expressions_untouched(self):
        text = "group: ${{ github.workflow }}-${{ github.ref }}"
        self.assertEqual(wyvern.render(text, {}), text)

    def test_line_blocks_leave_no_blank_lines(self):
        tpl = "a\n{{#on}}\nyes\n{{/on}}\n{{^on}}\nno\n{{/on}}\nb\n"
        self.assertEqual(wyvern.render(tpl, {"on": True}), "a\nyes\nb\n")
        self.assertEqual(wyvern.render(tpl, {"on": False}), "a\nno\nb\n")

    def test_nested_line_blocks_leave_no_blank_lines(self):
        tpl = "a\n{{#x}}\nb =\n{{#y}}\n    y\n{{/y}}\n    z\n{{/x}}\nc\n"
        self.assertEqual(wyvern.render(tpl, {"x": True, "y": False}), "a\nb =\n    z\nc\n")
        self.assertEqual(wyvern.render(tpl, {"x": True, "y": True}), "a\nb =\n    y\n    z\nc\n")
        self.assertEqual(wyvern.render(tpl, {"x": False, "y": True}), "a\nc\n")

    def test_inline_and_nested_blocks(self):
        tpl = "x{{#a}}-A{{#b}}-B{{/b}}{{/a}}"
        self.assertEqual(wyvern.render(tpl, {"a": True, "b": True}), "x-A-B")
        self.assertEqual(wyvern.render(tpl, {"a": True, "b": False}), "x-A")
        self.assertEqual(wyvern.render(tpl, {"a": False, "b": True}), "x")

    def test_unbalanced_block_is_an_error(self):
        with self.assertRaises(wyvern.WyvernError):
            wyvern.render("{{#a}} no end", {"a": True})


class NamingTest(unittest.TestCase):
    def test_sketch_name(self):
        self.assertEqual(wyvern.sketch_name("env-node"), "EnvNode")
        self.assertEqual(wyvern.sketch_name("car"), "Car")
        self.assertEqual(wyvern.sketch_name("a-b2-c"), "AB2C")

    def test_validate_name(self):
        for ok in ("car", "env-node", "lora-gw2"):
            wyvern.validate_name(ok)
        for bad in ("Car", "2car", "env_node", "env--node", "-car", "car-", "x" * 41, ""):
            with self.assertRaises(wyvern.WyvernError, msg=bad):
                wyvern.validate_name(bad)


class BoardsTest(unittest.TestCase):
    def test_repo_presets_are_valid(self):
        boards = wyvern.load_boards(REPO)
        self.assertIn("esp32", boards)
        self.assertIn("uno", boards)

    def test_missing_field_is_reported(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = make_repo(Path(tmp))
            path = root / "templates" / "boards.json"
            data = json.loads(path.read_text(encoding="utf-8"))
            del data["uno"]["board"]
            path.write_text(json.dumps(data), encoding="utf-8")
            with self.assertRaises(wyvern.WyvernError):
                wyvern.load_boards(root)


class NewProjectTest(unittest.TestCase):
    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.root = make_repo(Path(self._tmp.name))

    def tearDown(self):
        self._tmp.cleanup()

    def test_every_board_generates_a_clean_project(self):
        for board, preset in wyvern.load_boards(REPO).items():
            with self.subTest(board=board):
                name = f"demo-{board}"
                code, out = run(self.root, "new", name, "--board", board, "--title", "演示")
                self.assertEqual(code, 0, out)
                proj = self.root / "projects" / name
                sketch = wyvern.sketch_name(name)
                for rel in (
                    "README.md",
                    "ROADMAP.md",
                    "docs/wiring.md",
                    "hardware/bom.csv",
                    "firmware/platformio.ini",
                    f"firmware/{sketch}/{sketch}.ino",
                    f"firmware/{sketch}/config.h",
                    f"firmware/{sketch}/app.h",
                    "firmware/test/test_app/test_main.cpp",
                ):
                    self.assertTrue((proj / rel).is_file(), rel)
                wifi_files = ("secrets.example.h", "net.h")
                for f in wifi_files:
                    self.assertEqual((proj / "firmware" / sketch / f).exists(), preset["wifi"], f)
                self.assertEqual((proj / "sim" / "velxio.toml").exists(), bool(preset["velxio_kind"]))
                local_sim = preset["velxio_kind"] in wyvern.LOCAL_SIM_BOARDS
                proj_readme = (proj / "README.md").read_text(encoding="utf-8")
                self.assertEqual("python tools/wyvern.py sim " in proj_readme, local_sim)
                for f in proj.rglob("*"):
                    if f.is_file():
                        text = f.read_text(encoding="utf-8")
                        self.assertNotRegex(text, r"\{\{[#^/]?[a-z_]+\}\}", str(f))
                        self.assertNotIn("__sketch__", str(f))
                ini = (proj / "firmware" / "platformio.ini").read_text(encoding="utf-8")
                self.assertIn(f"board = {preset['board']}", ini)
                self.assertEqual(ini.count("Wyvern=symlink://../../../libraries/Wyvern"), 2)  # 真板和 native 环境
                self.assertIn(f"default_envs = {board}", ini)
                self.assertEqual("[env:sim]" in ini, bool(preset["velxio_kind"]))
                wf = (self.root / ".github" / "workflows" / f"{name}.yml").read_text(encoding="utf-8")
                self.assertIn(f'"projects/{name}/**"', wf)
                self.assertIn("${{ github.workflow }}", wf)
                readme = (self.root / "README.md").read_text(encoding="utf-8")
                self.assertIn(f"(projects/{name}/)", readme)

        report = wyvern.run_check(self.root)
        self.assertEqual(report.errors, [])
        self.assertTrue(any(wyvern.TEMPLATE_TODO in w for w in report.warnings))

    def test_generated_bom_table_matches_csv(self):
        run(self.root, "new", "blink", "--board", "uno")
        proj = self.root / "projects" / "blink"
        self.assertEqual(wyvern.sync_bom(proj, fix=False), [])
        readme = (proj / "README.md").read_text(encoding="utf-8")
        self.assertIn("| U1 | Arduino Uno R3 |", readme)

    def test_refuses_existing_project_and_bad_input(self):
        self.assertEqual(run(self.root, "new", "blink", "--board", "uno")[0], 0)
        self.assertEqual(run(self.root, "new", "blink", "--board", "uno")[0], 2)
        self.assertEqual(run(self.root, "new", "Bad_Name", "--board", "uno")[0], 2)
        self.assertEqual(run(self.root, "new", "other", "--board", "nope")[0], 2)
        self.assertEqual(run(self.root, "new", "other", "--board", "uno", "--lib", "Missing")[0], 2)

    def test_shared_library_reference(self):
        (self.root / "libraries" / "WyvernCore").mkdir(parents=True)
        code, out = run(self.root, "new", "with-lib", "--board", "esp32", "--lib", "WyvernCore")
        self.assertEqual(code, 0, out)
        ini = (self.root / "projects" / "with-lib" / "firmware" / "platformio.ini").read_text(encoding="utf-8")
        self.assertIn("WyvernCore=symlink://../../../libraries/WyvernCore", ini)
        self.assertIn("Wyvern=symlink://../../../libraries/Wyvern\n", ini)  # 默认的共享库还在
        wf = (self.root / ".github" / "workflows" / "with-lib.yml").read_text(encoding="utf-8")
        self.assertEqual(wf.count('      - "libraries/WyvernCore/**"\n'), 2)  # push 和 pull_request 都触发
        self.assertEqual(wf.count('      - "libraries/Wyvern/**"\n'), 2)

    def test_rows_added_to_every_translated_readme(self):
        (self.root / "README.en.md").write_text(MIN_README, encoding="utf-8")
        (self.root / "README.it.md").write_text("# senza tabella\n", encoding="utf-8")
        self.assertEqual(run(self.root, "new", "blink", "--board", "uno")[0], 0)
        self.assertIn("(projects/blink/)", (self.root / "README.en.md").read_text(encoding="utf-8"))
        self.assertNotIn("projects/", (self.root / "README.it.md").read_text(encoding="utf-8"))
        report = wyvern.run_check(self.root)
        self.assertEqual(report.errors, [])
        # 中文表直接用标题，其他语言先放占位并提醒补译文
        self.assertNotIn(wyvern.TEMPLATE_TODO, (self.root / "README.md").read_text(encoding="utf-8"))
        self.assertIn(f"{wyvern.TEMPLATE_TODO}: blink", (self.root / "README.en.md").read_text(encoding="utf-8"))
        self.assertTrue(any(w.startswith("README.en.md") for w in report.warnings))
        en = self.root / "README.en.md"
        en.write_text(MIN_README, encoding="utf-8")
        self.assertTrue(any(e.startswith("README.en.md") for e in wyvern.run_check(self.root).errors))

    def test_readme_row_not_duplicated(self):
        readme = self.root / "README.md"
        self.assertTrue(wyvern.add_project_row(readme, "x", "Uno", "演示"))
        self.assertFalse(wyvern.add_project_row(readme, "x", "Uno", "演示"))
        self.assertEqual(readme.read_text(encoding="utf-8").count("(projects/x/)"), 1)


BOM_HEADER = "ref,name,qty,spec,optional,note,link\n"


class BomTest(unittest.TestCase):
    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self._tmp.name)
        (self.dir / "hardware").mkdir()
        self.csv = self.dir / "hardware" / "bom.csv"

    def tearDown(self):
        self._tmp.cleanup()

    def write(self, body: str, bom: bool = False):
        data = (BOM_HEADER + body).encode("utf-8")
        self.csv.write_bytes((b"\xef\xbb\xbf" if bom else b"") + data)

    def test_render(self):
        self.write('U1,ESP32,1,"30 针, Type-C",no,主控,https://example.com/ds.pdf\n,电阻,2,1kΩ,yes,a|b,\n')
        table = wyvern.render_bom(wyvern.read_bom(self.csv))
        self.assertIn("| U1 | [ESP32](https://example.com/ds.pdf) | 30 针, Type-C | 1 | 主控 |", table)
        self.assertIn("|  | 电阻（可选） | 1kΩ | 2 | a\\|b |", table)

    def test_excel_utf8_bom_is_accepted(self):
        self.write("U1,ESP32,1,,,,\n", bom=True)
        self.assertEqual(wyvern.read_bom(self.csv)[0].ref, "U1")

    def test_no_ref_column_when_unused(self):
        self.write(",ESP32,1,,,,\n")
        self.assertTrue(wyvern.render_bom(wyvern.read_bom(self.csv)).startswith("| 物料 |"))

    def test_invalid_rows(self):
        for body in (
            "U1,ESP32,0,,,,\n",
            "U1,ESP32,two,,,,\n",
            "U1,,1,,,,\n",
            "U1,ESP32,1,,maybe,,\n",
            "U1,ESP32,1,,,,ftp://x\n",
            "U1,A,1,,,,\nU1,B,1,,,,\n",
        ):
            with self.subTest(body=body):
                self.write(body)
                with self.assertRaises(wyvern.WyvernError):
                    wyvern.read_bom(self.csv)

    def test_unknown_column(self):
        self.csv.write_text("name,qty,price\nESP32,1,5\n", encoding="utf-8")
        with self.assertRaises(wyvern.WyvernError):
            wyvern.read_bom(self.csv)

    def test_sync_and_fix(self):
        self.write("U1,ESP32,1,,,,\n")
        readme = self.dir / "README.md"
        readme.write_text(f"# x\n\n{wyvern.BOM_START}\n旧表\n{wyvern.BOM_END}\n\n尾巴\n", encoding="utf-8")
        self.assertEqual(len(wyvern.sync_bom(self.dir, fix=False)), 1)
        self.assertEqual(wyvern.sync_bom(self.dir, fix=True), [])
        self.assertEqual(wyvern.sync_bom(self.dir, fix=False), [])
        text = readme.read_text(encoding="utf-8")
        self.assertIn("| U1 | ESP32 |", text)
        self.assertTrue(text.endswith("尾巴\n"))


class CheckTest(unittest.TestCase):
    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.root = make_repo(Path(self._tmp.name))
        run(self.root, "new", "blink", "--board", "uno")
        self.proj = self.root / "projects" / "blink"

    def tearDown(self):
        self._tmp.cleanup()

    def errors(self):
        return wyvern.run_check(self.root).errors

    def test_clean_repo_passes(self):
        self.assertEqual(self.errors(), [])
        code, out = run(self.root, "check")
        self.assertEqual(code, 0, out)

    def test_missing_files(self):
        (self.proj / "ROADMAP.md").unlink()
        (self.root / ".github" / "workflows" / "blink.yml").unlink()
        errs = "\n".join(self.errors())
        self.assertIn("ROADMAP.md", errs)
        self.assertIn("blink.yml", errs)

    def test_project_missing_from_root_readme(self):
        (self.root / "projects" / "orphan").mkdir()
        self.assertTrue(any("projects/orphan/" in e for e in self.errors()))

    def test_secrets_file_is_rejected(self):
        (self.proj / "firmware" / "Blink" / "secrets.h").write_text("#define X 1\n", encoding="utf-8")
        self.assertTrue(any("secrets.h" in e for e in self.errors()))

    def test_secrets_example_required(self):
        cfg = self.proj / "firmware" / "Blink" / "config.h"
        cfg.write_text(cfg.read_text(encoding="utf-8") + '\n#include "secrets.h"\n', encoding="utf-8")
        self.assertTrue(any("secrets.example.h" in e for e in self.errors()))

    def test_broken_link(self):
        readme = self.proj / "README.md"
        readme.write_text(
            readme.read_text(encoding="utf-8") + "\n[坏链接](docs/nope.md)\n`[代码里的](不算.md)`\n",
            encoding="utf-8",
        )
        errs = self.errors()
        self.assertTrue(any("docs/nope.md" in e for e in errs))
        self.assertFalse(any("不算.md" in e for e in errs))

    def test_bom_out_of_sync(self):
        csv_path = self.proj / "hardware" / "bom.csv"
        csv_path.write_text(csv_path.read_text(encoding="utf-8") + "R1,电阻,1,220Ω,no,,\n", encoding="utf-8")
        self.assertTrue(any("bom.csv" in e for e in self.errors()))
        self.assertEqual(run(self.root, "check", "--fix")[0], 0)
        self.assertEqual(self.errors(), [])

    def test_diagram_problems(self):
        diagram = self.proj / "sim" / "diagram.json"
        data = json.loads(diagram.read_text(encoding="utf-8"))
        data["parts"].append({"type": "wokwi-led", "id": "uno"})
        data["connections"] = [["uno:13", "led9:A", "green", []], ["uno:TX", "$serialMonitor:RX", "", []]]
        diagram.write_text(json.dumps(data), encoding="utf-8")
        errs = "\n".join(self.errors())
        self.assertIn("重复", errs)
        self.assertIn("led9", errs)
        self.assertNotIn("serialMonitor", errs)

    def test_shared_library_checker_is_used_when_present(self):
        (self.root / "libraries" / "Good").mkdir(parents=True)
        (self.root / "libraries" / "Bad").mkdir(parents=True)
        self.assertEqual(self.errors(), [])  # 没有检查脚本时跳过
        (self.root / "tools" / "check_libraries.py").write_text(
            "def check_library(lib):\n    return ['版本号不一致'] if lib.name == 'Bad' else []\n",
            encoding="utf-8",
        )
        self.assertEqual(self.errors(), ["libraries/Bad: 版本号不一致"])

    def test_velxio_toml_points_to_missing_scenario(self):
        (self.proj / "sim" / "scenario.yaml").unlink()
        self.assertTrue(any("scenario" in e for e in self.errors()))


class SimPackTest(unittest.TestCase):
    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.root = make_repo(Path(self._tmp.name))

    def tearDown(self):
        self._tmp.cleanup()

    def pack(self, name: str) -> dict:
        import zipfile

        path = wyvern.sim_pack(self.root / "projects" / name)
        with zipfile.ZipFile(path) as z:
            return {n: z.read(n).decode("utf-8") for n in z.namelist()}

    def test_esp32_project(self):
        run(self.root, "new", "node", "--board", "esp32")
        sketch = self.root / "projects" / "node" / "firmware" / "Node"
        (sketch / "secrets.h").write_text('#define WIFI_PASS "x"\n', encoding="utf-8")
        files = self.pack("node")
        self.assertIn("diagram.json", files)
        self.assertTrue(files["Node.ino"].startswith("// 由 tools/wyvern.py sim-pack"))
        self.assertIn("#define WYVERN_SIM 1\n", files["Node.ino"])
        for name in ("app.h", "config.h", "net.h"):
            self.assertIn(name, files)
        self.assertNotIn("secrets.h", files)
        self.assertNotIn("secrets.example.h", files)
        self.assertNotIn("libraries.txt", files)

    def test_libraries_and_shared_sources(self):
        run(self.root, "new", "lcd", "--board", "uno")
        lib = self.root / "libraries" / "WyvernCore" / "src"
        lib.mkdir(parents=True)
        (lib / "WyvernCore.h").write_text("#pragma once\n", encoding="utf-8")
        ini = self.root / "projects" / "lcd" / "firmware" / "platformio.ini"
        default_lib = "lib_deps =\n    Wyvern=symlink://../../../libraries/Wyvern\n"
        text = ini.read_text(encoding="utf-8")
        self.assertIn(default_lib, text)
        text = text.replace(
            default_lib,
            default_lib + "    marcoschwartz/LiquidCrystal_I2C@^1.1.4\n"
            "    adafruit/DHT sensor library @ ^1.4.6\n"
            "    WyvernCore=symlink://../../../libraries/WyvernCore\n",
            1,
        )
        ini.write_text(text, encoding="utf-8")
        files = self.pack("lcd")
        self.assertIn("LiquidCrystal_I2C\nDHT sensor library\n", files["libraries.txt"])
        self.assertIn("WyvernCore.h", files)
        self.assertIn("wyvern_text.h", files)  # 默认的共享库也平铺进去
        # 平铺后指向打包文件的尖括号 include 改成引号，其余（核心、外部库）不动
        self.assertIn('#include "Wyvern.h"', files["Lcd.ino"])
        self.assertIn("#include <Arduino.h>", files["Lcd.ino"])
        self.assertIn('#include "wyvern_text.h"', files["app.h"])
        self.assertIn('#include "wyvern_timing.h"', files["Wyvern.h"])
        (self.root / "projects" / "lcd" / "sim" / "libraries.txt").write_text(
            "# 网页版里的库名\nLiquidCrystal I2C\n", encoding="utf-8"
        )
        self.assertIn("LiquidCrystal I2C\n", self.pack("lcd")["libraries.txt"])

    def test_cli_accepts_project_name_or_path(self):
        run(self.root, "new", "node", "--board", "esp32")
        out = Path(self._tmp.name) / "node.zip"
        code, text = run(self.root, "sim-pack", "node", "-o", str(out))
        self.assertEqual(code, 0, text)
        self.assertTrue(out.exists())
        code, text = run(self.root, "bom", str(self.root / "projects" / "node"))
        self.assertEqual(code, 0, text)
        self.assertIn("USB", text)
        code, text = run(self.root, "bom", "no-such-project")
        self.assertNotEqual(code, 0)

    def test_defines_parsing(self):
        flags = ["-D A=1 -DB", "-D C=\"x y\"", "-Wall", "-I foo"]
        self.assertEqual(wyvern.parse_defines(flags), [("A", "1"), ("B", "1"), ("C", "x y")])

    def test_project_without_sim(self):
        run(self.root, "new", "pill", "--board", "blackpill")
        with self.assertRaises(wyvern.WyvernError):
            wyvern.sim_pack(self.root / "projects" / "pill")


class LocalSimTest(unittest.TestCase):
    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.root = make_repo(Path(self._tmp.name))

    def tearDown(self):
        self._tmp.cleanup()

    def test_commands_and_timeout(self):
        run(self.root, "new", "lcd", "--board", "uno")
        project = self.root / "projects" / "lcd"
        cmds = wyvern.sim_commands(project, self.root, True, None, False)
        self.assertEqual(cmds[0][:2], ["npm", "ci"])  # 运行器依赖还没装
        self.assertEqual(cmds[1], ["pio", "run", "-d", str(project / "firmware"), "-e", "sim"])
        self.assertEqual(cmds[-1][-2:], ["--timeout", str(wyvern.DEFAULT_SIM_TIMEOUT_MS)])

        (self.root / "tools" / "sim" / "node_modules" / "avr8js").mkdir(parents=True)
        wf = self.root / ".github" / "workflows" / "lcd.yml"
        old = "          project: projects/lcd\n"
        new = old + '          sim-timeout-ms: "25000"\n'
        wf.write_text(wf.read_text(encoding="utf-8").replace(old, new, 1), encoding="utf-8")
        cmds = wyvern.sim_commands(project, self.root, False, None, True)
        self.assertEqual(len(cmds), 1)  # 依赖已装、不编译：只剩跑场景
        self.assertEqual(cmds[0][-3:], ["--timeout", "25000", "--echo"])
        self.assertEqual(wyvern.sim_commands(project, self.root, False, 5000, False)[0][-1], "5000")

    def test_unsupported_board_and_missing_sim(self):
        run(self.root, "new", "node", "--board", "esp32")
        with self.assertRaisesRegex(wyvern.WyvernError, "velxio-cli"):
            wyvern.sim_commands(self.root / "projects" / "node", self.root, True, None, False)
        run(self.root, "new", "pill", "--board", "blackpill")
        code, text = run(self.root, "sim", "pill")
        self.assertNotEqual(code, 0)
        self.assertIn("sim/velxio.toml", text)

    def test_repo_projects_have_matching_timeouts(self):
        """仓库里的 Uno / Nano 项目：sim 命令取到的就是 CI 用的预算。"""
        for toml in sorted((REPO / "projects").glob("*/sim/velxio.toml")):
            project = toml.parent.parent
            board = wyvern._read_toml(toml).get("velxio", {}).get("board", "")
            if board not in wyvern.LOCAL_SIM_BOARDS:
                continue
            with self.subTest(project.name):
                cmd = wyvern.sim_commands(project, REPO, False, None, False)[-1]
                self.assertEqual(int(cmd[cmd.index("--timeout") + 1]), wyvern.sim_timeout_ms(project, REPO))
                self.assertGreater(wyvern.sim_timeout_ms(project, REPO), wyvern.DEFAULT_SIM_TIMEOUT_MS - 1)


class MarkdownLinksTest(unittest.TestCase):
    def test_extracts_links_outside_code(self):
        text = "[a](x.md) ![img](i.png)\n```\n[b](y.md)\n```\n`[c](z.md)` <a href=\"h.md\">h</a>"
        self.assertEqual(sorted(wyvern.markdown_links(text)), ["h.md", "i.png", "x.md"])


class RepoTest(unittest.TestCase):
    """仓库本身必须通过检查（模板占位提醒除外）。"""

    def test_repository_is_clean(self):
        report = wyvern.run_check(REPO)
        self.assertEqual(report.errors, [])

    def test_local_sim_boards_agree(self):
        """wyvern.py、tools/sim/avr-run.mjs 和 CI 复合动作对“哪些板能本地仿真”的判断一致。"""
        import re

        expected = set(wyvern.LOCAL_SIM_BOARDS)
        runner = (REPO / "tools" / "sim" / "avr-run.mjs").read_text(encoding="utf-8")
        m = re.search(r"const BOARDS = \{([^}]*)\}", runner)
        self.assertIsNotNone(m)
        self.assertEqual(set(re.findall(r"'([a-z0-9-]+)':", m.group(1))), expected)
        action = (REPO / ".github" / "actions" / "firmware" / "action.yml").read_text(encoding="utf-8")
        m = re.search(r"^\s*([a-z0-9|-]+)\) ;;$", action, re.M)
        self.assertIsNotNone(m)
        self.assertEqual(set(m.group(1).split("|")), expected)
        kinds = {p["velxio_kind"] for p in wyvern.load_boards(REPO).values()}
        self.assertLessEqual(expected, kinds)


if __name__ == "__main__":
    unittest.main()
