# 上手指南

从零开始：装工具、接上开发板、编译上传第一个固件、看串口输出。以 Windows 为主，macOS 和 Linux 的差别单独注明。

## 1. 装工具

| 工具 | 用途 | 说明 |
| --- | --- | --- |
| [VS Code](https://code.visualstudio.com/) | 编辑器 | |
| PlatformIO IDE 插件 | 编译、上传、串口监视器、单元测试 | 在 VS Code 扩展里搜索 “PlatformIO IDE” 安装，第一次打开项目时会自动下载对应开发板的工具链，需要几分钟 |
| [Git](https://git-scm.com/) | 拉取和提交代码 | Windows 安装时选默认选项即可 |
| [Python](https://www.python.org/) 3.10 以上 | 运行 `tools/wyvern.py` | Windows 安装时勾选 “Add python.exe to PATH” |

装好后在终端确认：

```bash
git --version
python --version          # Windows 上找不到 python 时用 py --version
pio --version             # 在 VS Code 的 PlatformIO 终端里可用
```

> Windows 上 `pio` 命令默认只在 VS Code 的 PlatformIO 终端里可用（左侧 PlatformIO 图标 → Miscellaneous → New Terminal）。想在普通终端里用，把 `%USERPROFILE%\.platformio\penv\Scripts` 加进 PATH。

### 只用 Arduino IDE 也可以

每个项目的 `firmware/<草图名>/` 都是 Arduino IDE 能直接打开的草图文件夹。用 [Arduino IDE 2](https://www.arduino.cc/en/software) 时，在 “文件 → 首选项 → 其他开发板管理器地址” 里按需添加：

| 开发板 | 开发板管理器地址 | 之后在开发板管理器里安装 |
| --- | --- | --- |
| ESP32 系列 | `https://espressif.github.io/arduino-esp32/package_esp32_index.json` | esp32 by Espressif Systems |
| Raspberry Pi Pico | `https://github.com/earlephilhower/arduino-pico/releases/download/global/package_rp2040_index.json` | Raspberry Pi Pico/RP2040 by Earle F. Philhower |
| STM32 | `https://github.com/stm32duino/BoardManagerFiles/raw/main/package_stmicroelectronics_index.json` | STM32 MCU based boards |

Uno、Nano 不需要额外地址。项目依赖的第三方库写在 `platformio.ini` 的 `lib_deps` 里，Arduino IDE 用户要在库管理器里手动安装同名的库。

## 2. 接上开发板

用一根**能传数据**的 USB 线（很多赠送的线只能充电，插上后电脑没有任何反应）。插上后：

- **Windows**：设备管理器 → “端口 (COM 和 LPT)” 里应出现一个新的 COM 口。
- **macOS**：终端运行 `ls /dev/cu.*`，应出现 `cu.usbserial-*`、`cu.wchusbserial*` 或 `cu.usbmodem*`。
- **Linux**：`ls /dev/ttyUSB* /dev/ttyACM*`。第一次用需要安装 PlatformIO 的 udev 规则并把自己加入 `dialout` 组，见 [PlatformIO 文档](https://docs.platformio.org/en/latest/core/installation/udev-rules.html)。

没有出现新端口时，看板子上的 USB 转串口芯片型号装驱动：

| 芯片 | 常见于 | 驱动 |
| --- | --- | --- |
| CP2102 / CP2104 | 多数 ESP32 DevKit | [Silicon Labs CP210x](https://www.silabs.com/developer-tools/usb-to-uart-bridge-vcp-drivers) |
| CH340 / CH341 / CH9102 | 便宜的 ESP32、Uno、Nano 兼容板 | [WCH CH341SER](https://www.wch-ic.com/downloads/CH341SER_EXE.html)（CH9102 用 CH343SER） |
| ATmega16U2 | 官方 Uno | Windows 10/11 自带 |
| 原生 USB | Pico、Black Pill、ESP32-S3 的 USB 口 | 一般不需要驱动，烧录模式见下文 |

## 3. 第一个固件

```bash
git clone https://github.com/Kukutx/Wyvern.git
cd Wyvern
python tools/wyvern.py boards                                  # 看有哪些开发板预设
python tools/wyvern.py new hello --board esp32 --title "第一个项目"
```

在 VS Code 里 “文件 → 打开文件夹”，选 `projects/hello/firmware`。等 PlatformIO 初始化完成（状态栏出现 ✓ 和 → 图标），然后：

1. 点状态栏的 ✓ 编译，或终端运行 `pio run`。
2. 点 → 上传，或 `pio run -t upload`。
3. 点插头图标打开串口监视器，或 `pio device monitor`。

串口里看到：

```
hello v0.1.0
[wifi] 没有 secrets.h，跳过联网
READY
```

输入 `help` 回车，会列出可用命令；输入 `led on`，板载 LED 常亮。这说明工具链、驱动、上传、串口都正常。

## 4. 各开发板的上传方式

| 开发板 | 上传 | 卡住时 |
| --- | --- | --- |
| ESP32 / ESP32-C3 | USB 直接上传 | 一直显示 `Connecting...`：按住 BOOT 键，开始写入后松开 |
| ESP32-S3-DevKitC-1 | 接标有 UART（或 COM）的口 | 同上 |
| Uno / Nano | USB 直接上传 | Nano 报 `not in sync`：兼容板多为旧引导程序，把 `platformio.ini` 里的 `board` 改成 `nanoatmega328` |
| Raspberry Pi Pico | 第一次按住 BOOTSEL 再插 USB，电脑上出现 `RPI-RP2` 盘 | Windows 上传失败时，可以直接把 `.pio/build/pico/firmware.uf2` 拖进 `RPI-RP2` 盘 |
| STM32 Black Pill | 默认用 ST-Link（SWDIO、SWCLK、GND、3.3V 四根线） | 没有 ST-Link：`upload_protocol` 改成 `dfu`，按住 BOOT0 再按一下 NRST 进入 DFU；Windows 需要先用 [Zadig](https://zadig.akeo.ie/) 给 “STM32 BOOTLOADER” 装 WinUSB 驱动 |

## 5. 单元测试

每个项目的纯逻辑代码（解析、计算、状态机）都有单元测试，在电脑上运行，不需要开发板：

```bash
cd projects/hello/firmware
pio test -e native
```

`native` 环境需要电脑上有 C++ 编译器：macOS 装 Xcode 命令行工具（`xcode-select --install`），Linux 装 `g++`，Windows 装 [MSYS2](https://www.msys2.org/) 后在其中运行 `pacman -S mingw-w64-ucrt-x86_64-gcc` 并把 `C:\msys64\ucrt64\bin` 加进 PATH。嫌麻烦可以只在 CI 里跑：开 PR 后 GitHub Actions 会自动执行。

## 6. 提交前

```bash
python tools/wyvern.py check
```

它会检查项目结构、文档里的相对链接、物料表是否与 `bom.csv` 一致、有没有误提交 `secrets.h`、仿真工程是否完整。提交流程和 PR 检查清单见 [CONTRIBUTING.md](../CONTRIBUTING.md)。

接下来可以跟着 [新手教程](tutorial.md) 从零做一个感应夜灯，把需求、选料、写代码和测试、仿真、提交完整走一遍。

## 常见问题

这里只列装工具和第一次烧录时的问题，其余按现象查 [故障排查](troubleshooting.md)。

- **`pio` 不是内部或外部命令**：在 VS Code 的 PlatformIO 终端里运行，或按上文把 PlatformIO 加进 PATH。
- **上传时报端口被占用**：关掉其他串口监视器（Arduino IDE、另一个终端里的 `pio device monitor`）。
- **串口全是乱码**：波特率不对，项目统一用 115200。ESP32 开机时会以 74880 打印一段 ROM 信息，这一段乱码是正常的。
- **第一次编译特别慢**：PlatformIO 在下载工具链和框架，之后会快很多。
- **公司网络下 PlatformIO 下载失败**：PlatformIO 需要访问 `registry.platformio.org` 和 `dl.registry.platformio.org`，请确认网络没有拦截这两个域名。
