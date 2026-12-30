#!/usr/bin/env python3
"""生成网页烧录页：用 Chrome 或 Edge 打开，插上开发板，点一下就把固件写进去，不用装 PlatformIO。

docs 工作流在建好文档站后调用；页面在 https://kukutx.github.io/Wyvern/flash/。本地试：

    cd projects/env-node/firmware && pio run -e esp32
    pio project metadata -e esp32 --json-output > /tmp/env-node.json && cd -
    npm ci --prefix tools/site --ignore-scripts
    python tools/site/build_flasher.py --metadata /tmp/env-node.json --out build/site/flash
    python -m http.server -d build/site     # http://127.0.0.1:8000/flash/

写哪些文件、写到哪个地址取自 PlatformIO 的 metadata，和 `pio run -t upload` 一致，不在这里另记一份。
烧录用 ESP Web Tools（esphome/esp-web-tools，Apache-2.0），版本固定在 package-lock.json，
随页面一起发布，不引用外部脚本。
只用 Python 标准库。
"""

from __future__ import annotations

import argparse
import json
import re
import shutil
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent
CONFIG = ROOT / "projects" / "env-node" / "firmware" / "EnvNode" / "config.h"
WEB_TOOLS = HERE / "node_modules" / "esp-web-tools"


def firmware_version(config: Path) -> str:
    m = re.search(r'^#define FW_VERSION "([^"]+)"', config.read_text(encoding="utf-8"), re.MULTILINE)
    if not m:
        raise SystemExit(f"{config} 里没有 FW_VERSION")
    return m.group(1)


def flash_images(metadata: dict) -> list[tuple[int, Path]]:
    """[(地址, 文件)]：引导程序、分区表、boot_app0 和应用，按地址排序。"""
    if len(metadata) != 1:
        raise SystemExit(f"metadata 里应该只有一个环境，实际是 {sorted(metadata)}")
    env = next(iter(metadata.values()))
    images = [(int(i["offset"], 16), Path(i["path"])) for i in env["extra"]["flash_images"]]
    images.append((int(env["extra"]["application_offset"], 16), Path(env["prog_path"]).with_suffix(".bin")))
    images.sort()
    end = 0
    for offset, path in images:
        if not path.is_file():
            raise SystemExit(f"没有 {path}，先编译固件")
        if offset < end:
            raise SystemExit(f"{path} 的地址 {offset:#x} 和前一个文件重叠")
        end = offset + path.stat().st_size
    if len(images) < 3:
        raise SystemExit("缺少引导程序或分区表，写进空白的芯片启动不了")
    return images


def build(metadata: dict, out: Path, version: str, web_tools: Path = WEB_TOOLS) -> dict:
    images = flash_images(metadata)
    if out.exists():
        shutil.rmtree(out)
    (out / "firmware").mkdir(parents=True)
    parts = []
    for offset, path in images:
        shutil.copyfile(path, out / "firmware" / path.name)
        parts.append({"path": f"firmware/{path.name}", "offset": offset})
    manifest = {
        "name": "Wyvern env-node",
        "version": version,
        # 烧过的板子升级时先问要不要清空：不清空就保留网页里存的 Wi-Fi 和 MQTT 设置
        "new_install_prompt_erase": True,
        # 固件不支持 Improv，烧完不用等它应答；Wi-Fi 在手机上设
        "new_install_improv_wait_time": 0,
        "builds": [{"chipFamily": "ESP32", "parts": parts}],
    }
    (out / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    shutil.copytree(web_tools / "dist" / "web", out / "esp-web-tools")
    shutil.copyfile(web_tools / "LICENSE", out / "esp-web-tools" / "LICENSE")
    page = (HERE / "flash.html").read_text(encoding="utf-8")
    (out / "index.html").write_text(page.replace("{{version}}", version), encoding="utf-8")
    return manifest


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description="生成网页烧录页")
    ap.add_argument("--metadata", type=Path, required=True, help="pio project metadata --json-output 的输出")
    ap.add_argument("--out", type=Path, default=ROOT / "build" / "site" / "flash")
    a = ap.parse_args(argv)
    manifest = build(json.loads(a.metadata.read_text(encoding="utf-8")), a.out, firmware_version(CONFIG))
    print(f"已生成 {a.out}：env-node {manifest['version']}，{len(manifest['builds'][0]['parts'])} 个文件")
    return 0


if __name__ == "__main__":
    sys.exit(main())
