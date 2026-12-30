"""tools/site/build_flasher.py 的单元测试：写哪些文件、写到哪里、页面里有什么。"""

from __future__ import annotations

import json
import re
import sys
from pathlib import Path

import pytest

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "site"))

import build_flasher  # noqa: E402


@pytest.fixture
def built(tmp_path):
    """编译结果的样子：PlatformIO 的 metadata 和它指向的文件。"""
    sizes = {"bootloader.bin": 100, "partitions.bin": 100, "boot_app0.bin": 100, "firmware.bin": 5000}
    for name, size in sizes.items():
        (tmp_path / name).write_bytes(b"x" * size)
    web = tmp_path / "esp-web-tools"
    (web / "dist" / "web").mkdir(parents=True)
    (web / "dist" / "web" / "install-button.js").write_text("//")
    (web / "LICENSE").write_text("Apache")
    metadata = {
        "esp32": {
            "prog_path": str(tmp_path / "firmware.elf"),
            "extra": {
                "application_offset": "0x10000",
                "flash_images": [
                    {"offset": "0x8000", "path": str(tmp_path / "partitions.bin")},
                    {"offset": "0x1000", "path": str(tmp_path / "bootloader.bin")},
                    {"offset": "0xe000", "path": str(tmp_path / "boot_app0.bin")},
                ],
            },
        }
    }
    return tmp_path, metadata, web


def test_manifest_lists_every_image_at_its_address(built):
    tmp, metadata, web = built
    build_flasher.build(metadata, tmp / "out", "1.2.3", web)
    manifest = json.loads((tmp / "out" / "manifest.json").read_text(encoding="utf-8"))
    assert manifest["version"] == "1.2.3"
    parts = manifest["builds"][0]["parts"]
    assert [p["offset"] for p in parts] == [0x1000, 0x8000, 0xE000, 0x10000]
    assert parts[-1]["path"] == "firmware/firmware.bin"
    for part in parts:
        assert (tmp / "out" / part["path"]).is_file()
    assert "1.2.3" in (tmp / "out" / "index.html").read_text(encoding="utf-8")
    assert (tmp / "out" / "esp-web-tools" / "install-button.js").is_file()


def test_refuses_what_would_not_boot(built):
    tmp, metadata, web = built
    images = metadata["esp32"]["extra"]["flash_images"]
    kept = list(images)
    images[:] = kept[:1]
    with pytest.raises(SystemExit, match="启动不了"):
        build_flasher.build(metadata, tmp / "out", "1", web)
    images[:] = kept
    (tmp / "partitions.bin").write_bytes(b"x" * 0x7000)  # 盖到 0xe000 的 boot_app0
    with pytest.raises(SystemExit, match="重叠"):
        build_flasher.build(metadata, tmp / "out", "1", web)
    (tmp / "partitions.bin").write_bytes(b"x" * 100)
    (tmp / "firmware.bin").unlink()
    with pytest.raises(SystemExit, match="先编译"):
        build_flasher.build(metadata, tmp / "out", "1", web)


def test_page_agrees_with_the_firmware():
    page = (HERE.parent / "site" / "flash.html").read_text(encoding="utf-8")
    config = build_flasher.CONFIG.read_text(encoding="utf-8")
    for name in ("AP_SSID", "AP_PASSWORD"):
        value = re.search(rf'^#define {name} "([^"]+)"', config, re.MULTILINE).group(1)
        assert page.count(f"<code>{value}</code>") == 3, name  # 三种语言各一处
    for name in ("PIN_I2C_SDA", "PIN_I2C_SCL"):
        pin = re.search(rf"^#define {name} (\d+)", config, re.MULTILINE).group(1)
        assert page.count(f"GPIO{pin}") == 3, name
    # 三种语言一段不少；不引用外部脚本
    assert len({page.count(f'data-l="{lang}"') for lang in ("zh", "en", "it")}) == 1
    assert not re.search(r'(?:src|import)\s*[=(]?\s*["\']https?:', page)
