"""tools/site/build_site.py 的单元测试：链接改写和站点结构。"""

from __future__ import annotations

import sys
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "site"))

import build_site  # noqa: E402

REPO = HERE.parent.parent
GH = f"https://github.com/{build_site.REPO}"


def make_repo(tmp: Path) -> Path:
    root = tmp / "repo"
    files = {
        "README.md": "# root\n",
        "README.zh-CN.md": "# 根\n",
        "docs/boards.md": "# 开发板速查\n",
        "docs/images/a.png": "",
        "projects/demo/README.md": "# demo\n",
        "projects/demo/ROADMAP.md": "# 路线图\n",
        "projects/demo/docs/wiring.md": "# 接线\n",
        "projects/demo/firmware/Demo/config.h": "",
        "projects/demo/firmware/test/notes.md": "# 测试目录里的文档不进站点\n",
    }
    for rel, text in files.items():
        p = root / rel
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text(text, encoding="utf-8")
    return root


class RewriteTest(unittest.TestCase):
    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.root = make_repo(Path(self._tmp.name))
        self.site = build_site.collect(self.root)

    def tearDown(self):
        self._tmp.cleanup()

    def fix(self, text: str, src: str) -> str:
        return build_site.rewrite_markdown(text, src, self.site, self.root)

    def test_pages_and_assets(self):
        self.assertEqual(self.site.pages["README.zh-CN.md"], "index.md")
        self.assertEqual(self.site.pages["README.md"], "en.md")
        self.assertEqual(self.site.pages["docs/boards.md"], "guide/boards.md")
        self.assertEqual(self.site.pages["projects/demo/README.md"], "projects/demo/index.md")
        self.assertEqual(self.site.assets["docs/images/a.png"], "guide/images/a.png")
        self.assertNotIn("projects/demo/firmware/test/notes.md", self.site.pages)

    def test_links_between_pages_keep_anchors(self):
        self.assertEqual(self.fix("[x](docs/boards.md#esp32)", "README.md"), "[x](guide/boards.md#esp32)")
        self.assertEqual(self.fix("[x](../../docs/boards.md)", "projects/demo/README.md"), "[x](../../guide/boards.md)")
        self.assertEqual(self.fix("[x](docs/wiring.md)", "projects/demo/README.md"), "[x](docs/wiring.md)")
        self.assertEqual(self.fix("[x](projects/demo/)", "README.md"), "[x](projects/demo/index.md)")
        self.assertEqual(self.fix("![a](images/a.png)", "docs/boards.md"), "![a](images/a.png)")

    def test_files_outside_the_site_go_to_github(self):
        self.assertEqual(self.fix("[c](firmware/Demo/config.h)", "projects/demo/README.md"),
                         f"[c]({GH}/blob/master/projects/demo/firmware/Demo/config.h)")
        self.assertEqual(self.fix("[d](firmware/)", "projects/demo/README.md"),
                         f"[d]({GH}/tree/master/projects/demo/firmware)")
        self.assertEqual(self.fix('[![b](https://x/y.svg)](LICENSE)', "README.md"),
                         f"[![b](https://x/y.svg)]({GH}/blob/master/LICENSE)")

    def test_code_and_external_links_untouched(self):
        text = "外链 [a](https://a.b/c)，锚点 [b](#x)，`[c](docs/boards.md)`\n\n```md\n[d](docs/boards.md)\n```\n"
        self.assertEqual(self.fix(text, "README.md"), text)

    def test_build_writes_config_and_nav(self):
        out = Path(self._tmp.name) / "out"
        build_site.build(self.root, out, Path(self._tmp.name) / "site")
        config = (out / "mkdocs.yml").read_text(encoding="utf-8")
        self.assertIn("strict: true", config)
        self.assertIn(f"site_url: {build_site.SITE_URL}", config)
        self.assertTrue(build_site.SITE_URL.startswith("https://") and build_site.SITE_URL.endswith("/"))
        self.assertIn('- "开发板速查": guide/boards.md', config)
        self.assertIn('- "概览": projects/demo/index.md', config)
        self.assertIn('- "路线图": projects/demo/ROADMAP.md', config)
        self.assertTrue((out / "docs" / "guide" / "images" / "a.png").exists())


class RepoSiteTest(unittest.TestCase):
    def test_every_guide_is_in_the_nav_order(self):
        """docs/ 里新加的文档要排进 GUIDE_ORDER，导航顺序才和 README 的文档表一致。"""
        guides = {p.stem for p in (REPO / "docs").glob("*.md")}
        self.assertEqual(guides - set(build_site.GUIDE_ORDER), set())


if __name__ == "__main__":
    unittest.main()
