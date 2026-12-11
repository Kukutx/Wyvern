# ble-beacon：电池供电的温湿度信标

放在房间、冰箱、阳台上的小设备，用锂电池供电。每分钟醒来测一次温湿度，变化够大才用蓝牙广播出去，其余时间深度睡眠。广播用 [BTHome](https://bthome.io/) 格式，Home Assistant 会自动发现，不需要 Wi-Fi、网关或配对。

| 项目 | 内容 |
| --- | --- |
| 开发板 | ESP32-C3-DevKitM-1（ESP32-C3，带 BLE 5） |
| 逻辑电平 | 3.3V |
| 状态 | 开发中：单元测试和 CI 编译通过，还没有上真板 |

## 功能

- 温度、湿度（BME280，也可换 DHT22）、电池电量和电压，按 BTHome v2 广播，Home Assistant 自动建出 4 个传感器。
- 变化才发：温度变 0.2 °C、湿度变 2%、电量变 3 个百分点才广播；读数不变时每 10 分钟也发一次，接收端知道设备还在。
- 深度睡眠：定时醒来时不开串口、不连 Wi-Fi，测完发完马上睡。包编号保存在睡眠时不断电的 RTC 内存里，接收端靠它去掉重复的包。
- 传感器坏了照样广播电量，Home Assistant 里温湿度显示为不可用，而不是一个错误的数。
- 上电调试窗口：断电重新上电或按复位键后，先清醒 30 秒，串口能输入命令，每 5 秒发一次，方便在 Home Assistant 里添加设备。

## 物料清单

<!-- bom:start -->
<!-- 本表由 hardware/bom.csv 生成，改表请改 CSV 后运行 python tools/wyvern.py check --fix -->

| 编号 | 物料 | 规格 | 数量 | 说明 |
| --- | --- | --- | --- | --- |
| U1 | ESP32-C3-DevKitM-1 | ESP32-C3（RISC-V），带 BLE 5 | 1 | 主控。长期用电池时换省电的小板，见 README“省电” |
| U2 | BME280 模块 | I2C，3.3V，地址 0x76 | 1 | 温湿度传感器。认准 BME280，外观相同的 BMP280 没有湿度 |
| BT1 | 锂电池 | 单节 3.7V（18650 或软包），带保护板 | 1 | 接开发板 5V 引脚，经板载稳压到 3.3V |
|  | 充电模块（可选） | TP4056 带保护（Type-C 口） | 1 | 不想拆电池充电时用 |
| R1 | 电阻 | 220kΩ | 1 | 电池电压分压（上） |
| R2 | 电阻 | 220kΩ | 1 | 电池电压分压（下） |
| C1 | 电容 | 100nF 陶瓷 | 1 | 并在 ADC 引脚和 GND 之间，稳定分压读数 |
| D1 | LED（可选） | 3mm 或 5mm | 1 | 调试窗口里发送时闪一下 |
| R3 | 电阻（可选） | 220Ω | 1 | LED 限流 |
|  | USB 数据线 | 能传数据的线（只能充电的线识别不到板子） | 1 | 烧录和串口调试 |
<!-- bom:end -->

## 接线

见 [docs/wiring.md](docs/wiring.md)。要点：BME280 接 GPIO6（SDA）、GPIO7（SCL）；电池正极接 5V 引脚，同时经两个 220kΩ 分压接 GPIO3 测电压。

## 烧录

1. 用 VS Code（装好 PlatformIO 插件）打开 `projects/ble-beacon/firmware` 文件夹。
2. 拔掉电池，用 USB 线连接开发板。点状态栏的 → 上传，或在终端运行 `pio run -t upload`。
3. `pio device monitor` 打开串口，看到 `READY` 即启动成功。30 秒调试窗口内输入 `help` 查看命令。

也可以用 Arduino IDE 打开 `firmware/BleBeacon/BleBeacon.ino`：开发板选 ESP32C3 Dev Module，在库管理器里装 Adafruit BME280 Library 和 DHT sensor library（会提示一并安装 Adafruit Unified Sensor 和 Adafruit BusIO，都装上）。需要 ESP32 Arduino 核心 4.0 或更新，旧版本的蓝牙库接口不同。另外在仓库根目录运行一次 `python tools/link_arduino_libs.py`，把共享库 Wyvern 链接进 Arduino 的库目录。

## 接入 Home Assistant

1. Home Assistant 所在的电脑要有蓝牙（树莓派自带的就行），或者局域网里有一个 [ESPHome 蓝牙代理](https://esphome.io/components/bluetooth_proxy/)。
2. 给信标上电（或按复位键），30 秒内 Home Assistant 会提示发现了新设备 **BTHome**，名字以 `Wyvern` 开头。点“配置”添加即可。
3. 之后信标每分钟醒一次；读数变化不大时，Home Assistant 里最多 10 分钟更新一次，这是正常的。

没有 Home Assistant 时，手机上装 nRF Connect，扫描时能看到名字是 `Wyvern` 的设备，Service Data 里 UUID 为 `0xFCD2` 的那段就是读数。

## 串口命令

只在上电后的调试窗口里可用（仿真里一直可用）。

| 命令 | 作用 |
| --- | --- |
| `help` | 显示帮助 |
| `status` | 打印状态，一行 JSON：读数、包编号、测量次数、发送次数、传感器失败次数 |
| `send` | 立即测量并广播一次 |
| `sleep` | 结束调试窗口，马上进入深度睡眠 |

每次发送串口会打印一行 `[adv] #编号 十六进制内容`，可以对照 [BTHome 格式说明](https://bthome.io/format/) 逐字节检查。

## 调参

所有参数都在 [`firmware/BleBeacon/config.h`](firmware/BleBeacon/config.h)。

| 参数 | 默认 | 什么时候改 |
| --- | --- | --- |
| `WAKE_PERIOD_S` | 60 | 测量间隔；越长越省电 |
| `HEARTBEAT_WAKES` | 10 | 读数不变时最多隔几次唤醒发一次 |
| `MIN_DELTA_C` / `MIN_DELTA_PCT` / `MIN_DELTA_BATTERY` | 0.2 / 2 / 3 | 变化多少才发；越小越灵敏，也越费电 |
| `ADV_DURATION_MS` | 1000 | 每次广播持续多久。接收端经常漏包时调大 |
| `SENSOR_KIND` | BME280 | 换成 DHT22 |
| `BME280_ADDR` | 0x76 | 模块的 SDO 接了 VCC 时改成 0x77 |
| `BATTERY_ENABLED` | 1 | 不接电池、只用 USB 供电时设为 0 |
| `BATTERY_R1` / `BATTERY_R2` | 220k / 220k | 分压电阻换了阻值时同步改 |
| `BLE_NAME` | Wyvern | 广播里的名字，有多个信标时可以区分（Home Assistant 用 MAC 地址区分设备，名字可以相同） |

## 省电

平均电流 =（醒着时的电流 × 醒着的时间 + 睡眠电流 × 睡眠时间）÷ 周期。这个项目每次醒来约 1–1.5 秒（读传感器、广播 1 秒），大部分时间在睡眠，所以**睡眠电流决定续航**：

- ESP32-C3 芯片深度睡眠约 5µA（数据手册值），BME280 睡眠约 0.1µA，分压电阻约 8µA。
- 但开发板上的 USB 转串口芯片、电源指示灯、稳压芯片自身就要几百微安到几毫安，DevKitM-1 这类开发板适合调试，不适合长期用电池。
- 长期用电池时，选静态电流小的稳压芯片的小板（如 ESP32-C3 SuperMini），并把电源指示灯拆掉；有条件的用万用表的 µA 档实测睡眠电流。

续航还没有实测，实测后会写在这里。

## 测试

```bash
cd firmware
pio test -e native     # 纯逻辑单元测试：BTHome 编码、电量估算、发送策略、睡眠间状态
```

`firmware/fuzz/` 里是模糊测试：任意读数（包括 NAN、无穷大、超范围）都要编码成合法的 BTHome 包、解码后和输入一致，发送策略的计数不出错。运行方法见 [固件约定](../../docs/firmware-guide.md#模糊测试)。

开 PR 或合并到 master 后，GitHub Actions 会自动跑单元测试、编译真板和仿真两种固件，配置在 [`.github/workflows/ble-beacon.yml`](../../.github/workflows/ble-beacon.yml)。

## 仿真

[`sim/`](sim/) 里是 Velxio 仿真工程。Velxio 没有 BME280，也不能扫描蓝牙，仿真版用 DHT22，不睡眠，每 5 秒把广播包打印到串口；`scenario.yaml` 检查启动、发送和 `status`、`send` 命令。

```bash
cd firmware && pio run -e sim    # 编译仿真固件
cd ../sim && velxio-cli lint .   # 检查工程，免费
```

做法见 [docs/velxio.md](../../docs/velxio.md)。

## 常见问题

- **Home Assistant 没有发现设备**：确认 Home Assistant 的蓝牙能用（设置 → 设备与服务 → 蓝牙）；按一下信标的复位键，在 30 秒调试窗口里它每 5 秒发一次，更容易被发现。用手机 nRF Connect 先确认信标确实在广播。
- **湿度一直不显示**：模块可能是 BMP280（没有湿度），串口 `status` 里 `humidity_pct` 是 `null`。BMP280 的芯片 ID 和 BME280 不同，模块上的字样常常写错。
- **找不到 BME280**：地址不对（0x76 / 0x77）或 SDA、SCL 接反。
- **电量一直是 0% 或 100%**：分压电阻没接好，或者 `BATTERY_R1`、`BATTERY_R2` 和实际阻值不符。USB 供电时读数没有意义。
- **定时唤醒后串口没有输出**：这是正常的，定时唤醒时为了省电不开串口日志。要调试就按复位键进入调试窗口。
- 更多通用问题见 [故障排查](../../docs/troubleshooting.md)。

## 目录

```
ble-beacon/
├── README.md
├── ROADMAP.md
├── docs/wiring.md             # 接线
├── hardware/bom.csv           # 物料清单（README 里的表由它生成）
├── sim/                       # Velxio 仿真工程（DHT22）
└── firmware/
    ├── platformio.ini
    ├── BleBeacon/             # 固件源码，也是 Arduino IDE 草图目录
    │   ├── BleBeacon.ino      # 主程序：唤醒、测量、广播、睡眠
    │   ├── config.h           # 所有可调参数
    │   ├── bthome.h           # BTHome 广播包编码和解码（纯逻辑）
    │   ├── beacon.h           # 电量估算、发送策略、睡眠间保留的状态（纯逻辑）
    │   ├── sensors.h          # BME280 / DHT22
    │   └── app.h              # 串口命令解析（纯逻辑）
    ├── fuzz/                  # 模糊测试和种子输入
    └── test/                  # pio test -e native
```
