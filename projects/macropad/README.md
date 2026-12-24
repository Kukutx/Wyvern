# macropad：USB 宏键盘

六个键的小键盘，插到电脑上就是一个普通的 USB 键盘，不用装驱动。每个键可以设成组合键（复制、粘贴、软件里的快捷键）、一段文字或媒体键（音量、播放），短按和长按各一个功能。按键表集中在一个文件里，改完重新上传即可。

| 项目 | 内容 |
| --- | --- |
| 开发板 | Raspberry Pi Pico（RP2040） |
| 逻辑电平 | 3.3V |
| 状态 | 开发中：单元测试和 CI 编译通过，还没有上真板 |

## 功能

- 组合键：修饰键（Ctrl、Shift、Alt、Win / Command）加一个键，比如 Ctrl+Shift+V、F13。
- 文字：一键输入常用的一段话、邮箱地址、代码片段（ASCII 字符）。
- 媒体键：音量加减、静音、播放 / 暂停、下一首，Windows、macOS、Linux 都认。
- 短按 / 长按：有长按功能的键，按住超过 0.5 秒执行长按功能，松开时不会再执行短按。没有长按功能的键一按下就生效。
- 消抖：按键接触不良或抖动不会重复触发。
- 测试模式：按键只在串口里打印要做什么，不发给电脑，适合改按键表后先试一遍。按键表有错误（引脚重复、动作为空）时自动进入测试模式，不会往电脑里乱输入。

默认按键表：

| 键 | 短按 | 长按 |
| --- | --- | --- |
| 1 | 复制 Ctrl+C | 剪切 Ctrl+X |
| 2 | 粘贴 Ctrl+V | 粘贴为纯文本 Ctrl+Shift+V |
| 3 | 撤销 Ctrl+Z | 重做 Ctrl+Shift+Z |
| 4 | 播放 / 暂停 | 下一首 |
| 5 | 音量 + | – |
| 6 | 音量 − | 静音 |

## 物料清单

<!-- bom:start -->
<!-- 本表由 hardware/bom.csv 生成，改表请改 CSV 后运行 python tools/wyvern.py check --fix -->

| 编号 | 物料 | 规格 | 数量 | 说明 |
| --- | --- | --- | --- | --- |
| U1 | Raspberry Pi Pico | RP2040，Micro-USB | 1 | 主控，同时就是 USB 键盘；Pico W 也能用 |
| SW1-SW6 | 机械键盘轴 | 三脚或五脚 MX 兼容轴（任意颜色） | 6 | 也可以用 12mm 轻触开关代替 |
|  | 键帽 | MX 十字轴 | 6 | 可以写上功能，或用透明键帽塞纸条 |
|  | 底板 | 3D 打印、亚克力或洞洞板 | 1 | 轴的开孔 14×14mm，间距 19.05mm |
|  | 杜邦线或导线 | 一端接轴、一端焊到 Pico | 1 | 每个键两根：信号和 GND |
|  | USB 数据线 | Micro-USB，能传数据的线 | 1 | 只能充电的线电脑识别不到键盘 |
<!-- bom:end -->

## 接线

每个键一端接 GPIO（GP2–GP7），另一端接 GND，不需要电阻。详见 [docs/wiring.md](docs/wiring.md)。

## 烧录

1. 用 VS Code（装好 PlatformIO 插件）打开 `projects/macropad/firmware` 文件夹。
2. 第一次上传：按住 Pico 上的 BOOTSEL 键再插 USB，电脑上会出现一个 U 盘，然后运行 `pio run -t upload`。之后插着线就能直接上传。
3. `pio device monitor` 打开串口，看到 `READY` 和按键表即启动成功。

也可以用 Arduino IDE：在开发板管理器里装 Earle Philhower 的 Raspberry Pi Pico/RP2040 核心，开发板选 Raspberry Pi Pico，USB Stack 保持默认的 Pico SDK，然后打开 `firmware/Macropad/Macropad.ino`。另外在仓库根目录运行一次 `python tools/link_arduino_libs.py`，把共享库 Wyvern 链接进 Arduino 的库目录。

## 改按键功能

按键表在 [`firmware/Macropad/keymap.h`](firmware/Macropad/keymap.h)，每个键一行：引脚、键帽上的字、短按、长按。

```cpp
{8, "邮箱", pad::text("name@example.com"), pad::none()},          // 输入一段文字
{9, "截图", pad::combo(pad::kGui | pad::kShift, 's'), pad::none()},  // Windows 的截图快捷键
{10, "F13", pad::key(KEY_F13), pad::none()},                        // 很少用到的功能键，适合在软件里绑定成快捷键
```

F13–F24 普通键盘上没有，不会和已有快捷键冲突，很适合在 OBS、Photoshop、IDE 里绑定成自定义功能。

macOS 用户把 `config.h` 里的 `PRIMARY_MOD` 改成 `pad::kGui`，复制粘贴就会发 Command 键。文字宏按 `KEYBOARD_LAYOUT` 换算成按键，电脑用意大利语键盘布局时改成 `KeyboardLayout_it_IT`，否则输出的符号会错位。

## 串口命令

串口和键盘共用一根 USB 线，波特率 115200。

| 命令 | 作用 |
| --- | --- |
| `help` | 显示帮助 |
| `status` | 打印状态，一行 JSON：哪些键按着、是否测试模式、一共发了多少次 |
| `keys` | 列出每个键的引脚、短按和长按功能 |
| `test on` / `test off` | 打开 / 关闭测试模式 |

## 调参

所有参数都在 [`firmware/Macropad/config.h`](firmware/Macropad/config.h)。

| 参数 | 默认 | 什么时候改 |
| --- | --- | --- |
| `HOLD_MS` | 500 | 长按的判定时间；觉得长按要等太久就调小 |
| `DEBOUNCE_MS` | 15 | 按一下触发两次时调大 |
| `PRIMARY_MOD` | `pad::kCtrl` | macOS 改成 `pad::kGui` |
| `KEYBOARD_LAYOUT` | `KeyboardLayout_en_US` | 电脑的键盘布局不是美式时改，影响文字宏 |

## 测试

```bash
cd firmware
pio test -e native     # 纯逻辑单元测试：消抖、短按 / 长按、动作描述、按键表检查
```

`firmware/fuzz/` 里是模糊测试：任意抖动和时间间隔下，每次按下最多执行一个动作，没有长按功能的键恰好执行一次短按。运行方法见 [固件约定](../../docs/firmware-guide.md#模糊测试)。

开 PR 或合并到 master 后，GitHub Actions 会自动跑单元测试、编译真板和仿真两种固件，配置在 [`.github/workflows/macropad.yml`](../../.github/workflows/macropad.yml)。

## 仿真

[`sim/`](sim/) 里是 Velxio 仿真工程，Pico 在浏览器里仿真，免费版就能用。电路里有“复制”和“播放”两个键；仿真里没有 USB 键盘，固件处于测试模式，按键动作打印到串口。`scenario.yaml` 检查短按、长按和媒体键。

```bash
python tools/wyvern.py sim-pack macropad   # 在仓库根目录运行，生成 zip，导入 velxio.dev
```

做法见 [docs/velxio.md](../../docs/velxio.md)。

## 常见问题

- **按键没反应**：串口输入 `status` 看 `test` 是不是 `true`（测试模式不发给电脑）；按住键再看 `down` 里对应的位是不是 1，不是的话检查接线。
- **一按触发两次**：按键抖动太大，调大 `DEBOUNCE_MS`。
- **文字宏输出的符号不对**：`KEYBOARD_LAYOUT` 和电脑的键盘布局不一致。
- **macOS 上复制粘贴没反应**：`PRIMARY_MOD` 改成 `pad::kGui`。
- **上传失败、找不到端口**：按住 BOOTSEL 再插 USB，以 U 盘模式上传一次。更多通用问题见 [故障排查](../../docs/troubleshooting.md)。

## 目录

```
macropad/
├── README.md
├── ROADMAP.md
├── docs/wiring.md             # 接线
├── hardware/bom.csv           # 物料清单（README 里的表由它生成）
├── sim/                       # Velxio 仿真工程
└── firmware/
    ├── platformio.ini
    ├── Macropad/              # 固件源码，也是 Arduino IDE 草图目录
    │   ├── Macropad.ino       # 主程序：读按键、发给电脑、串口命令
    │   ├── keymap.h           # 按键表：引脚、短按、长按
    │   ├── config.h           # 参数
    │   ├── keys.h             # 消抖、短按 / 长按、动作描述（纯逻辑）
    │   └── app.h              # 串口命令解析（纯逻辑）
    ├── fuzz/                  # 模糊测试和种子输入
    └── test/                  # pio test -e native
```
