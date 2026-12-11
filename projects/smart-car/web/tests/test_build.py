"""构建脚本：产物与源码一致、文案齐全、体积预算、压缩不破坏代码。"""

from __future__ import annotations

import gzip
import json
import re

import build
import pytest


def test_artifacts_are_up_to_date():
    """改了 web/src 却没重新生成产物时失败：运行 python projects/smart-car/web/build.py 后提交。"""
    assert build.main(["--check"]) == 0


@pytest.mark.parametrize("name", list(build.PAGES))
def test_render_is_single_file_and_within_budget(name):
    html = build.render(name)
    assert html.startswith("<!DOCTYPE html>")
    assert "<!--@" not in html, "占位符没有被替换"
    assert not re.search(r'<(script|link)[^>]+(src|href)="https?:', html), "页面不能引用外部资源"
    assert len(gzip.compress(html.encode(), 9)) <= build.PAGES[name].budget_gz


def test_firmware_header_decompresses_to_page():
    text = build.PAGES["car"].out.read_text(encoding="utf-8")
    body = text[text.index("INDEX_HTML_GZ[] PROGMEM = {") :]
    data = bytes(int(h, 16) for h in re.findall(r"0x([0-9a-f]{2})", body))
    declared = int(re.search(r"INDEX_HTML_GZ_LEN = (\d+);", text).group(1))
    assert len(data) == declared
    assert gzip.decompress(data).decode("utf-8") == build.render("car")


@pytest.mark.parametrize("name", list(build.PAGES))
def test_strings_have_three_languages(name):
    strings = build.load_strings(build.PAGES[name])
    for key, values in strings.items():
        assert len(values) == 3 and all(v.strip() for v in values), key
    # 占位符在三种语言里必须一致，否则某种语言会显示出 {x}
    for key, values in strings.items():
        names = [sorted(re.findall(r"\{(\w+)\}", v)) for v in values]
        assert names[0] == names[1] == names[2], key


def test_minify_js_keeps_strings_and_regex():
    src = "const a = 'ws://host'; // 注释\nconst b = \"//x\";\n/* 块注释 */ const c = /\\/?$/;\nreturn\nx;\n"
    out = build.minify_js(src)
    assert "'ws://host'" in out and '"//x"' in out and "/\\/?$/" in out
    assert "注释" not in out
    assert "return\nx" in out, "return 后的换行不能合并（自动分号插入）"


def test_minify_css():
    out = build.minify_css("a > b ,  c:hover { color: red ; }\n/* x */ @media (min-width: 640px) { d { e: f } }")
    assert out == "a>b,c:hover{color:red}@media (min-width:640px){d{e:f}}"


def test_missing_translation_fails(tmp_path, monkeypatch):
    shared = tmp_path / "shared"
    page = tmp_path / "car"
    shared.mkdir()
    page.mkdir()
    (shared / "strings.json").write_text(json.dumps({"a": {"zh": "甲", "en": "A", "it": ""}}), encoding="utf-8")
    (page / "strings.json").write_text("{}", encoding="utf-8")
    monkeypatch.setattr(build, "SRC", tmp_path)
    monkeypatch.setattr(build, "WEB", tmp_path)
    with pytest.raises(build.BuildError, match="缺少 it"):
        build.load_strings(build.PAGES["car"])


def test_builtin_scene_objects_are_translated():
    """模拟器内置场景的物体名会画在网关地图上，非中文界面要能显示对应译名。"""
    world = pytest.importorskip("wyvern_ai.world")
    strings = build.load_strings(build.PAGES["gateway"])
    names = {o["name"] for make in world.BUILTIN.values() for o in make().objects()}
    missing = sorted(n for n in names if "obj_" + n not in strings)
    assert not missing, f"gateway strings.json 缺少这些物体的译名：{missing}"
