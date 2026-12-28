# motion-light：感应夜灯

一块 Arduino Nano、一个 HC-SR501 人体红外传感器、一个光敏电阻和一段 12V LED 灯带：天黑以后有人经过，灯慢慢亮起；人走一分钟后慢慢熄灭。适合走廊、楼梯、床底和衣柜。

这个项目刻意做得小，是[新手教程](../../docs/tutorial.md)的配套项目：教程从“想做个夜灯”开始，一步步讲到生成项目、写纯逻辑和单元测试、接硬件、仿真和提交，最后得到的就是这里的代码。

| 项目 | 内容 |
| --- | --- |
| 开发板 | Arduino Nano（ATmega328P） |
| 逻辑电平 | 5V |
| 状态 | 固件完成，单元测试、CI 编译和仿真通过，待真板验证 |

## 功能

- **天黑才亮**：光敏电阻读数低于阈值算天黑，高于另一个阈值算天亮，中间留回差，傍晚不会在阈值附近来回切换。读数越过阈值要持续 5 秒才改判断，路过的车灯、影子不会让它误判。
- **有人就亮，人走延时灭**：检测到有人立即亮灯，最后一次有人之后再亮 60 秒；期间有人经过就重新计时。
- **不被自己的灯骗**：灯亮着、以及灯灭后 3 秒内不判断明暗，否则灯光照到光敏电阻会被当成天亮，灯一灭又“天黑”，来回闪。
- **渐亮渐灭**：0.8 秒从灭到全亮，最高亮度可调。
- **手动模式**：串口 `mode on` 常亮、`mode off` 常灭、`mode auto` 回到自动。
- **好标定**：串口 `watch on` 每秒打印一行状态，傍晚看光线读数，直接定阈值。
- **传感器预热**：HC-SR501 上电后约 1 分钟输出不稳定，这段时间不认，不会一通电就乱亮。
- 可以在 Velxio 里免费仿真：电位器当光敏电阻，按键当人体传感器，LED 当灯；CI 每次都会把自动测试场景完整跑一遍。

## 物料清单

<!-- bom:start -->
<!-- 本表由 hardware/bom.csv 生成，改表请改 CSV 后运行 python tools/wyvern.py check --fix -->

| 编号 | 物料 | 规格 | 数量 | 说明 |
| --- | --- | --- | --- | --- |
| U1 | Arduino Nano | ATmega328P，5V | 1 | 主控。新旧引导程序都可以，旧引导程序的上传设置见 README |
| PIR1 | HC-SR501 人体红外传感器模块 | 5–20V 供电，有人时输出 3.3V 高电平 | 1 | 延时电位器拧到最短、跳线放 H（可重复触发），延时由固件控制 |
| R1 | 光敏电阻 | GL5528（5mm） | 1 | 和 R2 组成分压接 A0；不同批次阻值差别大，装好后用 watch on 标定 |
| R2 | 电阻 | 10kΩ | 1 | 光敏电阻分压（下） |
| Q1 | N 沟道 MOSFET | 逻辑电平型：IRLZ44N（TO-220）或 AO3400 小模块 | 1 | 开关灯带。不要用 IRF520 模块：5V 栅压下导通不充分，会发热 |
| R3 | 电阻 | 220Ω | 1 | MOSFET 栅极串联电阻 |
| R4 | 电阻 | 100kΩ | 1 | 栅极下拉：开发板复位、引脚还没设成输出时让灯保持灭 |
| LED1 | 12V LED 灯带 | 12V 单色；常见 60 灯/米的 5050 灯带约 14W/m | 1 | 也可以换成 12V 的 LED 灯泡或灯板 |
| PS1 | 12V 电源适配器 | 12V，额定电流比灯带电流大 20% 以上 | 1 | 同时经 VIN 给 Nano 供电 |
| J1 | DC 电源座（可选） | 5.5×2.1mm，配适配器 | 1 | 也可以直接剪线连接 |
|  | USB 数据线 | Mini-USB，能传数据的线（只能充电的线识别不到板子） | 1 | 烧录和串口调试 |
<!-- bom:end -->

## 接线

| Nano | 接到 |
| --- | --- |
| D2 | HC-SR501 OUT（VCC 接 5V） |
| A0 | 光敏电阻和 10kΩ 的连接点（光敏电阻另一端接 5V，10kΩ 另一端接 GND） |
| D9 | 220Ω 电阻 → MOSFET 栅极（栅极再接 100kΩ 到 GND） |
| VIN | 12V 适配器 + |

灯带、MOSFET 和电源怎么接，传感器怎么装，见 [docs/wiring.md](docs/wiring.md)。

## 烧录

1. 用 VS Code（装好 PlatformIO 插件）打开 `projects/motion-light/firmware` 文件夹。
2. 按需修改 `MotionLight/config.h` 里的引脚和参数。
3. 点状态栏的 → 上传，或在终端运行 `pio run -t upload`。
4. `pio device monitor` 打开串口，看到 `READY` 即启动成功，输入 `help` 查看命令。

上传报 `not in sync` 多半是旧引导程序（不少兼容板）：把 `platformio.ini` 里的 `board` 改成 `nanoatmega328`。用 Arduino IDE 时打开 `firmware/MotionLight/MotionLight.ino`，开发板选 Arduino Nano，处理器选 ATmega328P，旧引导程序选 ATmega328P (Old Bootloader)。另外在仓库根目录运行一次 `python tools/link_arduino_libs.py`，把共享库 Wyvern 链接进 Arduino 的库目录。

## 使用

1. 接好线、上电。串口会打印开机时的明暗判断，以及 HC-SR501 预热 60 秒的提示。
2. **标定光线阈值**：傍晚到了你希望开灯的亮度时，串口输入 `watch on`，看 `light` 的读数。把 `LIGHT_DARK_BELOW` 设成比它略高，`LIGHT_BRIGHT_ABOVE` 再高 100 到 200，重新上传。`watch off` 停止打印。
3. 天黑后走过传感器，灯应该渐亮；离开后约 60 秒渐灭。延时、渐变时间都在 `config.h` 里改。

状态示例（`status` 或 `watch on`）：

```json
{"fw":"0.1.0","uptime_s":312,"mode":"auto","light":182,"dark":true,"motion":false,"pir_ready":true,"lamp":255,"hold_s":41,"led":"auto"}
```

| 字段 | 含义 |
| --- | --- |
| `light` | 光线读数 0–1023，越大越亮 |
| `dark` | 当前判断：是否天黑 |
| `motion` | 人体传感器此刻是否检测到人 |
| `pir_ready` | 传感器是否已预热完 |
| `lamp` | 灯的亮度 0–255（渐变中会是中间值） |
| `hold_s` | 人走后还要亮多少秒 |

## 串口命令

| 命令 | 作用 |
| --- | --- |
| `help` | 显示帮助 |
| `status` | 打印状态，一行 JSON |
| `mode auto` / `mode on` / `mode off` | 自动 / 常亮 / 常灭，重启后回到自动 |
| `watch on` / `watch off` | 每秒打印状态 / 停止 |
| `led on` / `led off` / `led auto` | 板载 LED 常亮 / 常灭 / 心跳闪烁 |

## 调参

所有参数都在 [`firmware/MotionLight/config.h`](firmware/MotionLight/config.h)。

| 参数 | 默认 | 什么时候改 |
| --- | --- | --- |
| `LIGHT_DARK_BELOW` | 300 | 天还很亮灯就开始工作（调低），或天黑了还不工作（调高） |
| `LIGHT_BRIGHT_ABOVE` | 450 | 要比上一项大；傍晚灯偶尔“犹豫”时把两者拉开 |
| `LIGHT_CONFIRM_MS` | 5000 | 车灯扫过时误判（调长） |
| `LIGHT_SETTLE_MS` | 3000 | 灯灭后又马上亮、又灭（灯光照到光敏电阻，调长，或者把光敏电阻挪开） |
| `LAMP_HOLD_MS` | 60000 | 人走后亮多久 |
| `LAMP_FADE_MS` | 800 | 渐变快慢，0 = 直接开关 |
| `LAMP_MAX_DUTY` | 255 | 灯太亮时调低（1–255） |
| `PIR_WARMUP_MS` | 60000 | 换了别的人体传感器，不需要预热时改成 0 |
| `PIN_PIR`、`PIN_LDR`、`PIN_LAMP` | 2、A0、9 | 换引脚；`PIN_LAMP` 必须是 PWM 引脚 |

## 测试

```bash
cd firmware
pio test -e native     # 纯逻辑单元测试，在电脑上运行，不需要开发板
```

`test/test_light` 覆盖明暗回差、确认时间、延时与重新计时、灯光不误判天亮、渐变、手动模式、`millis()` 回绕和几个月没人；`test/test_app` 覆盖串口命令。`firmware/fuzz/` 里是模糊测试，运行方法见 [固件约定](../../docs/firmware-guide.md#模糊测试)。

开 PR 或合并到 master 后，GitHub Actions 会自动跑单元测试、编译固件并跑仿真场景，配置在 [`.github/workflows/motion-light.yml`](../../.github/workflows/motion-light.yml)。

## 仿真

[`sim/`](sim/) 里是 Velxio 仿真工程：电位器 `ldr` 代替光敏电阻，按键 `pir` 代替人体传感器（按住 = 有人），黄色 LED `lamp` 代替灯。仿真版把确认时间、延时缩短到几秒，关掉渐变和预热，见 `config.h` 里的 `WYVERN_SIM` 分支。

自动测试场景 [`scenario.yaml`](sim/scenario.yaml) 依次检查：白天有人不亮、天黑没人不亮、天黑有人亮、人走后延时内还亮、延时到了熄灭、`mode on` 白天也亮、`mode auto` 恢复。CI 每次都会用免费的本地仿真跑一遍，不需要 Velxio 账号。本机运行（在仓库根目录）：

```bash
python tools/wyvern.py sim motion-light   # 编译仿真固件，再跑场景；需要 Node.js 20 或更新
```

在网页上手动仿真的做法见 [docs/velxio.md](../../docs/velxio.md)。

## 常见问题

- **串口没有输出**：确认波特率是 115200；换一根能传数据的 USB 线。
- **一上电灯就亮一下**：栅极没接 100kΩ 下拉电阻，复位期间引脚悬空。
- **白天有人也亮**：光敏电阻被遮住或背光，`watch on` 看读数，调低 `LIGHT_DARK_BELOW` 或挪位置。
- **没人也会亮**：HC-SR501 对着暖气、空调出风口或窗外，或灵敏度太高；也可能是刚上电还没预热完（串口有提示）。
- **灯亮度不够、MOSFET 发烫**：MOSFET 不是逻辑电平型（比如 IRF520 模块），换 IRLZ44N 或 AO3400。

## 目录

```
motion-light/
├── README.md
├── ROADMAP.md
├── docs/wiring.md             # 接线
├── hardware/bom.csv           # 物料清单（README 里的表由它生成）
├── sim/                       # Velxio 仿真工程
└── firmware/
    ├── platformio.ini
    ├── MotionLight/           # 固件源码，也是 Arduino IDE 草图目录
    │   ├── MotionLight.ino    # 主程序：读传感器、开关灯、串口
    │   ├── config.h           # 所有可调参数
    │   ├── light.h            # 明暗判断、延时、渐变（纯逻辑）
    │   └── app.h              # 串口命令解析、心跳灯（纯逻辑）
    ├── test/                  # pio test -e native
    └── fuzz/                  # 模糊测试
```
