# fan-controller：PWM 风扇温控

按温度自动调节 4 针 PC 风扇的转速：凉的时候安静，热的时候加速。适合机柜、功放、3D 打印机电源、自制散热器这类“有个东西会发热、要配一个风扇”的场合。转速和温度曲线在串口里调，存在开发板里，断电不丢。

| 项目 | 内容 |
| --- | --- |
| 开发板 | STM32F411CE Black Pill（STM32F411CEU6，Cortex-M4） |
| 逻辑电平 | 3.3V（除 PA0、PB5 外数字引脚耐 5V，模拟输入不耐） |
| 状态 | 开发中：单元测试、模糊测试和 CI 编译通过，还没有上真板 |

## 功能

- 25 kHz PWM 调速：按 Intel 4 针风扇规范，由硬件定时器产生，听不到 PWM 的啸叫，CPU 不参与。
- 温度曲线：2 到 6 个点（温度 → 占空比），点之间线性过渡；串口里改，`save` 后断电不丢。
- 升温立即加速，降温缓慢减速（默认每秒最多降 2%），温度小幅波动时转速不会忽高忽低。
- 最低占空比：自动模式下不低于风扇能稳定转动的值，避免风扇在低速区时转时停。
- 启动冲击：风扇从停转启动时先全速 1.5 秒，克服静摩擦。
- 测速：读风扇的测速线，换算成 RPM。
- 保护：
  - 温度读不到（NTC 开路、短路）时全速运行；
  - 风扇该转却不转（卡住、线断）持续 5 秒，全速运行并快闪 LED，串口打印提示；
  - 上电时先全速，读到温度后再按曲线调。
- 可选低温停转（需要风扇支持 0% 停转），停转和启动温度之间有迟滞，不会在临界温度来回启停。
- 串口命令行：看状态（一行 JSON）、改曲线、手动定速，方便调试和接电脑端脚本。

默认曲线：

| 温度 | 占空比 |
| --- | --- |
| 25 °C 及以下 | 20% |
| 35 °C | 40% |
| 45 °C | 70% |
| 55 °C 及以上 | 100% |

## 物料清单

<!-- bom:start -->
<!-- 本表由 hardware/bom.csv 生成，改表请改 CSV 后运行 python tools/wyvern.py check --fix -->

| 编号 | 物料 | 规格 | 数量 | 说明 |
| --- | --- | --- | --- | --- |
| U1 | STM32F411CE Black Pill | STM32F411CEU6（Cortex-M4），WeAct 版 | 1 | 主控。25 kHz PWM 由硬件定时器产生 |
| FAN1 | 4 针 PWM 风扇 | 12V，Intel 4 针规范（GND、12V、测速、PWM），80–140mm 机箱风扇都行 | 1 | 3 针风扇没有 PWM 线，调不了速 |
| PS1 | 12V 电源适配器 | 12V 1A 起，按风扇电流留余量 | 1 | 只给风扇供电 |
| J1 | DC 电源座（可选） | 5.5×2.1mm，配适配器 | 1 | 也可以直接剪线连接 |
| J2 | 4 针风扇插座（可选） | 2.54mm 间距 4 针风扇座（主板同款） | 1 | 不想剪风扇线时用 |
| RT1 | NTC 热敏电阻 | 10kΩ，B 值 3950，带引线或金属探头 | 1 | 贴在要测温的地方；B 值不同时改 config.h |
| R1 | 电阻 | 10kΩ 1% | 1 | NTC 分压（上），精度直接影响温度读数 |
| C1 | 电容 | 100nF 陶瓷 | 1 | 并在 NTC 分压点和 GND 之间，滤掉 PWM 带来的干扰 |
| R2 | 电阻 | 10kΩ | 1 | 测速线上拉到 3.3V |
| U2 | 降压模块（可选） | 12V 转 5V，MP1584 或 LM2596 模块 | 1 | 不接电脑独立运行时给开发板供电 |
| ST1 | ST-Link V2（可选） | SWD 下载器 | 1 | 没有时用 USB DFU 烧录，见 README |
|  | USB 数据线 | USB-C，能传数据的线 | 1 | 烧录、串口调试和供电 |
<!-- bom:end -->

## 接线

风扇 12V 由适配器单独供电，PWM 线接 PA8，测速线接 PB0（10k 上拉到 3.3V），NTC 和 10k 电阻分压接 PA1。详见 [docs/wiring.md](docs/wiring.md)，第一次接测速线前先按里面的方法量一下电压。

## 烧录

1. 用 VS Code（装好 PlatformIO 插件）打开 `projects/fan-controller/firmware` 文件夹。
2. 用 ST-Link 烧录：ST-Link 的 SWDIO、SWCLK、GND、3.3V 接到板子一端的 4 针排针，运行 `pio run -t upload`。
3. 没有 ST-Link 时用 USB DFU：`platformio.ini` 里把 `upload_protocol` 改成 `dfu`；按住 BOOT0，按一下 NRST，再松开 BOOT0，板子进入 DFU 模式后运行 `pio run -t upload`（需要 dfu-util，Windows 上要先用 Zadig 装 WinUSB 驱动）。
4. `pio device monitor` 打开串口（板上的 USB-C），看到 `READY` 即启动成功。

也可以用 Arduino IDE：在开发板管理器里装 STM32 MCU based boards（STMicroelectronics），开发板选 Generic STM32F4 series，Board part number 选 BlackPill F411CE，USB support 选 CDC (generic 'Serial' supersede U(S)ART)，然后打开 `firmware/FanController/FanController.ino`。另外在仓库根目录运行一次 `python tools/link_arduino_libs.py`，把共享库 Wyvern 链接进 Arduino 的库目录。

## 使用

1. **先只插 USB**，不接风扇，输入 `status`，看 `temp_c` 是不是室温。读数是 `null` 说明 NTC 没接好。
2. **接上风扇和 12V**，重新上电。风扇先全速转 1.5 秒，然后按曲线降下来。
3. **找最低占空比**：输入 `watch on` 每秒打印状态，再依次输入 `fan 10`、`fan 15`、`fan 20`……看 `rpm`。取风扇能稳定转动的最小值再加 5，比如 `minduty 25`。然后 `fan auto` 回到自动，`watch off`。
4. **按需要改曲线**，比如想更安静：`curve 30:20 45:50 55:80 65:100`。
5. 输入 `save` 保存。下次上电自动用保存的设置；`defaults` 恢复出厂曲线。

LED 每秒闪一下表示正常，快闪表示有故障（温度读不到或风扇不转），这时用 `status` 看是哪一项。

## 串口命令

波特率 115200，走板上的 USB-C。

| 命令 | 作用 |
| --- | --- |
| `help` | 显示帮助 |
| `status` | 打印状态，一行 JSON：温度、转速、占空比、模式、故障 |
| `watch on` / `watch off` | 每秒自动打印状态 / 停止 |
| `curve` | 显示当前曲线和最低占空比 |
| `curve 25:20 35:40 45:70 55:100` | 设置曲线：`温度:占空比`，2 到 6 个点，温度递增、占空比不减 |
| `minduty 25` | 设置最低占空比（0–60） |
| `fan 50` / `fan auto` | 固定占空比（调试用）/ 回到按温度自动调速 |
| `save` | 保存曲线和最低占空比（写闪存时停顿一两秒） |
| `defaults` | 恢复出厂曲线（`save` 后才写入） |

`status` 输出示例：

```json
{"fw":"0.1.0","uptime_s":3605,"temp_c":38.4,"rpm":1120,"duty":49,"mode":"auto","state":"running","sensor_ok":true,"stall":false,"min_duty":20}
```

`state` 是 `stopped`（停转）、`kick`（启动冲击）或 `running`。手动模式下温度和堵转只报告，不改占空比。

## 调参

出厂值都在 [`firmware/FanController/config.h`](firmware/FanController/config.h)。

| 参数 | 默认 | 什么时候改 |
| --- | --- | --- |
| `FAN_CURVE_DEFAULT` | 25:20 35:40 45:70 55:100 | 出厂曲线；串口 `curve` 保存的值优先 |
| `FAN_MIN_DUTY` | 20 | 出厂最低占空比；串口 `minduty` 保存的值优先 |
| `FAN_FALL_STEP_MS` | 500 | 降速快慢：每隔这么多毫秒最多降 1%；0 = 不限 |
| `FAN_ALLOW_STOP` | 0 | 风扇支持 0% 停转、希望低温时完全停下时改成 1 |
| `FAN_STOP_BELOW_C` / `FAN_START_ABOVE_C` | 25 / 28 | 允许停转时的停转和启动温度 |
| `FAN_KICK_MS` | 1500 | 启动冲击时长，大风扇启动慢时加长 |
| `STALL_RPM` | 200 | 低于它算没转；**没接测速线时改成 0**，否则会一直报堵转 |
| `STALL_MS` | 5000 | 转速过低持续多久判为堵转 |
| `TACH_PULSES_PER_REV` | 2 | 转速读数是实际的两倍或一半时改 |
| `NTC_BETA` / `NTC_R25_OHM` | 3950 / 10000 | 按 NTC 规格书填 |
| `PIN_FAN_PWM` | PA8 | 换引脚时要选带定时器通道的引脚 |

## 测试

```bash
cd firmware
pio test -e native     # 纯逻辑单元测试，在电脑上运行，不需要开发板
```

单元测试覆盖温度换算（含开路、短路）、曲线插值、启动冲击、降速限速、停转迟滞、传感器故障、堵转检测和恢复、手动模式、`millis()` 回绕、设置存储的 CRC 校验。`firmware/fuzz/` 里是模糊测试，用随机的温度、转速、时间和命令检查“读不到温度一定全速”“堵转一定全速”“转着时不低于最低占空比”这些不变量，运行方法见 [固件约定](../../docs/firmware-guide.md#模糊测试)。

开 PR 或合并到 master 后，GitHub Actions 会自动跑单元测试并编译固件，配置在 [`.github/workflows/fan-controller.yml`](../../.github/workflows/fan-controller.yml)。这块板子目前没有仿真工程：Velxio 的 STM32 仿真只有网页版付费计划支持。

## 常见问题

- **风扇一直全速**：`status` 里 `sensor_ok` 是 `false` 就是温度读不到，检查 NTC 和 R1；`stall` 是 `true` 就是测速读不到，检查测速线和 R2，没接测速线时把 `STALL_RPM` 设为 0。
- **0% 时风扇还在转**：正常。多数 4 针风扇在 0% 时仍以最低速转。要完全停下，需要支持 0 RPM 的风扇，并把 `FAN_ALLOW_STOP` 设为 1。
- **转速读数是实际的两倍或一半**：改 `TACH_PULSES_PER_REV`。
- **温度和温度计差几度**：R1 用 1% 精度的电阻；`NTC_BETA` 按 NTC 规格书填（常见 3950 和 3435）。
- **低速时转速读数跳动很大**：每秒更新一次，每转 2 个脉冲，读数的分辨率是 30 RPM，低速时跳动 30–60 RPM 属正常。
- **`save` 时风扇和串口卡了一下**：写闪存要先擦除一整个扇区，这期间 CPU 停住，PWM 由硬件定时器保持，风扇转速不受影响。
- **串口没有输出**：确认波特率是 115200；换一根能传数据的 USB 线。开机信息错过了就按一下 NRST。

## 目录

```
fan-controller/
├── README.md
├── ROADMAP.md
├── docs/wiring.md                 # 接线
├── hardware/bom.csv               # 物料清单（README 里的表由它生成）
└── firmware/
    ├── platformio.ini
    ├── FanController/             # 固件源码，也是 Arduino IDE 草图目录
    │   ├── FanController.ino      # 主程序：PWM、测速、ADC、串口
    │   ├── config.h               # 引脚和出厂参数
    │   ├── fan.h                  # 温度换算、曲线、控制器、测速（纯逻辑）
    │   ├── settings.h             # 设置的存储格式（版本号 + CRC）
    │   └── app.h                  # 串口命令解析、状态灯
    ├── test/                      # pio test -e native
    └── fuzz/                      # 模糊测试
```
