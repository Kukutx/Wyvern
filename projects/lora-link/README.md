# lora-link：LoRa 点对点传感器链路

两块 ESP32 加 LoRa 模块，不用 Wi-Fi、不用网关服务器，就能把几百米到几公里外的温湿度传回来：一块当节点定时发数据，一块当网关接收，接电脑串口就能看到每一包的 JSON。适合花园、车库、地下室、山间小屋这类 Wi-Fi 覆盖不到的地方。

| 项目 | 内容 |
| --- | --- |
| 开发板 | ESP32 DevKit V1 × 2 + SX1276（RFM95W）或 SX1262 模块 |
| 频段 | 默认欧盟 868 MHz（868.1 MHz，14 dBm，1% 占空比） |
| 逻辑电平 | 3.3V |
| 状态 | 开发中：单元测试、模糊测试、CI 编译和仿真检查通过，还没有上真板 |

## 功能

- 同一份固件，串口 `role node` / `role gateway` 切换角色，设置存在闪存里。
- 节点：每分钟测一次温度、湿度、气压（BME280，可选），连同运行时间发出去。
- 网关：每收到一包打印一行 JSON，带 RSSI 和 SNR，电脑端脚本直接读串口；`nodes` 列出每个节点的收包数、丢包数和信号。
- 报文签名：每包带 HMAC-SHA256 签名，密钥只在你的设备里。别人能收到你的读数，但改不了，也冒充不了你的节点。
- 防重放：每包有递增序号，网关拒收重复和旧的包；节点重启后序号不回退（预留一段存在闪存里，不用每包都写）。
- 丢包统计：序号跳过多少就是丢了多少。
- 占空比限制：欧盟 868 MHz 规定发射时间不超过 1%，固件按每包的实际空中时间自动控制间隔，`send` 发得太勤也会被拦住。
- 字段可扩展：报文字段带长度，以后加新字段，旧网关跳过不认识的字段照常工作。
- 仿真：Velxio 里没有 LoRa 模块，仿真版把发出的包回送给本机的网关逻辑，签名、防重放、占空比都能在仿真里看到。

网关输出示例：

```json
{"node":1,"seq":42,"rssi":-97.5,"snr":7.3,"lost":0,"temp_c":21.43,"hum_pct":48.21,"pressure_hpa":1013.2,"uptime_s":2520}
```

## 物料清单

<!-- bom:start -->
<!-- 本表由 hardware/bom.csv 生成，改表请改 CSV 后运行 python tools/wyvern.py check --fix -->

| 编号 | 物料 | 规格 | 数量 | 说明 |
| --- | --- | --- | --- | --- |
| U1 | ESP32 DevKit V1 | ESP32-WROOM-32 | 2 | 一块当节点，一块当网关 |
| U2 | LoRa 模块 | SX1276 的 RFM95W（868 MHz 版），或 SX1262 模块 | 2 | 买对频段：欧洲 868 MHz，美国 915 MHz；换 SX1262 时用 esp32-sx1262 环境 |
| ANT1 | 天线 | 868 MHz，带 SMA 或 IPEX 接口，或 8.2 cm 单芯导线 | 2 | 模块不接天线时不要发射，容易损坏功放 |
| U3 | BME280 模块（可选） | I2C，3.3V | 1 | 节点测温湿度和气压；不接也能跑，只发运行时间 |
|  | 杜邦线或洞洞板 |  | 1 | 模块和开发板之间 SPI 接线要短 |
|  | USB 数据线 | 能传数据的线 | 2 | 烧录、串口和供电 |
<!-- bom:end -->

## 接线

模块走 SPI（GPIO18、19、23，片选 GPIO5，复位 GPIO14，中断 GPIO26），BME280 走 I2C（GPIO21、22）。只能接 3.3V，**先接天线再上电**。SX1262 模块多接一根 BUSY（GPIO27）。详见 [docs/wiring.md](docs/wiring.md)。

## 烧录

1. 生成自己的密钥：复制 `firmware/LoraLink/secrets.example.h` 为 `secrets.h`，把 `LORA_KEY` 换成随机的 32 个十六进制字符（`python -c "import secrets; print(secrets.token_hex(16))"`）。**节点和网关要用同一个密钥**。不建 `secrets.h` 也能用，但默认密钥是公开的，开机会提醒。
2. 用 VS Code（装好 PlatformIO 插件）打开 `projects/lora-link/firmware` 文件夹，两块板子都运行 `pio run -t upload`。SX1262 模块用 `pio run -e esp32-sx1262 -t upload`。
3. 打开串口（115200），看到 `READY`。默认是节点，节点号 1。
4. 在要当网关的那块上输入 `role gateway`，它会重启成网关。有多个节点时，给每个节点设不同的号：`id 2`、`id 3`……

也可以用 Arduino IDE：库管理器里装 RadioLib（8.x）和 Adafruit BME280，开发板选 ESP32 Dev Module，然后打开 `firmware/LoraLink/LoraLink.ino`。另外在仓库根目录运行一次 `python tools/link_arduino_libs.py`，把共享库 Wyvern 链接进 Arduino 的库目录。

## 使用

- 节点开机马上发一包，之后每 60 秒一包。网关串口里每包一行 JSON。
- 想测距离：带着节点走远，在网关上看 RSSI 和 SNR。SF9 能解调到 SNR 约 −12.5 dB（SX1276 数据手册），接近这个值就快收不到了；收不到时把两端的 `LORA_SF` 一起调大，每加 1 大约多出 2.5 dB 余量。
- 测防重放：在节点上输入 `replay`，把上一包原样再发一次，网关会提示“是重复的包”。
- 节点的闪存被清过（重新烧录时选了擦除）后，序号从头开始，网关会把它的包当成旧包拒收。在网关上输入 `forget 节点号` 即可。

## 串口命令

| 命令 | 作用 |
| --- | --- |
| `help` | 显示帮助 |
| `status` | 打印状态，一行 JSON：角色、节点号、模块是否正常、收发计数、还要等多久才能发 |
| `role node` / `role gateway` | 切换角色，保存后重启 |
| `id 2` | 设置节点号（1–65534），保存 |
| `send` | 节点：马上发一包（仍受占空比限制） |
| `replay` | 节点：把上一包原样再发一次，用来检查网关的防重放 |
| `nodes` | 网关：列出收到过的节点：收包数、丢包数、拒收数、最后的信号 |
| `forget 2` | 网关：忘掉某个节点的序号，下一包按新节点接受 |

## 无线参数和占空比

两端必须一致的参数在 [`firmware/LoraLink/config.h`](firmware/LoraLink/config.h)：频率、带宽、扩频因子（SF）、编码率、同步字。默认 868.1 MHz、125 kHz、SF9、4/7、14 dBm。

扩频因子越大传得越远，但每包在空中的时间越长，1% 占空比下能发的包就越少。下表是 30 字节报文（BME280 三个读数 + 运行时间 + 签名）在 125 kHz、4/7 下的空中时间，按 Semtech 的公式算：

| SF | 空中时间 | 1% 占空比下两包最短间隔 | 每小时最多 |
| --- | --- | --- | --- |
| 7 | 92 ms | 9.2 s | 389 包 |
| 8 | 156 ms | 15.6 s | 230 包 |
| 9 | 284 ms | 28.4 s | 126 包 |
| 10 | 567 ms | 56.7 s | 63 包 |
| 11 | 1.13 s | 113 s | 31 包 |
| 12 | 2.04 s | 204 s | 17 包 |

默认 SF9、每 60 秒一包，占用约 0.5%。改 `SEND_PERIOD_S` 或 `LORA_SF` 时对照这张表；发得比表里还勤，固件会自动往后推，串口提示“占空比限制”。

其他地区的频段、功率和发射时间限制各不相同，先查当地规定，再改 `LORA_FREQ_KHZ`、`LORA_POWER_DBM` 和 `LORA_DUTY_PERCENT`（0 = 不限），模块也要买对应频段的。

## 安全说明

- 签名用 HMAC-SHA256 截取前 4 字节。猜中一个签名的概率是四十亿分之一，而 LoRa 每小时只能发几十到几百包，暴力猜不现实。
- 只签名不加密：读数是明文，别人用同样的参数能收到。读数要保密时需要加密，见 ROADMAP。
- 密钥只放在 `secrets.h`，它不进仓库。换密钥时所有设备一起换。

## 测试

```bash
cd firmware
pio test -e native     # 纯逻辑单元测试，在电脑上运行，不需要开发板
pio run -e sim         # 编译仿真固件，然后在 ../sim 里 velxio-cli lint .
```

单元测试用 NIST 和 RFC 4231 的标准向量核对 SHA-256 和 HMAC，用 Python 算出的签名核对报文编码；覆盖篡改任意字节、换密钥、字段越界、序号跨重启不回退、防重放、丢包统计、节点表满时淘汰、占空比在任意一小时内不超限，以及 `millis()` 回绕。`firmware/fuzz/` 里有三个模糊测试（命令解析、报文编解码、链路逻辑），运行方法见 [固件约定](../../docs/firmware-guide.md#模糊测试)。

开 PR 或合并到 master 后，GitHub Actions 会跑单元测试，编译 SX1276、SX1262、仿真三种固件，并检查仿真工程，配置在 [`.github/workflows/lora-link.yml`](../../.github/workflows/lora-link.yml)。

## 常见问题

- **`[radio] 初始化失败，错误码 -2`**：读不到模块。检查 SPI 接线和 3.3V 供电，确认 `LORA_CHIP` 和实际模块一致（SX1262 要用 `esp32-sx1262` 环境）。
- **SX1262 初始化失败或收不到**：多半是 TCXO 电压或天线开关设置不对，见 [接线](docs/wiring.md#换成-sx1262-模块)。
- **网关什么也收不到**：两端的频率、SF、带宽、编码率、同步字必须完全一样；模块频段要和 `LORA_FREQ_KHZ` 对应（433 MHz 的模块发不了 868 MHz）；先把两块板子放近试。
- **网关提示“签名不对”**：两端的 `LORA_KEY` 不一样，或者一端用了 `secrets.h`、另一端没用。
- **网关提示“比上次的 # 还旧”**：节点的闪存被清过，在网关上 `forget 节点号`。
- **`[tx] 发送超时`**：中断引脚没接好（SX1276 是 DIO0，SX1262 是 DIO1）。
- **串口没有输出**：确认波特率是 115200；换一根能传数据的 USB 线。

## 目录

```
lora-link/
├── README.md
├── ROADMAP.md
├── docs/wiring.md               # 接线
├── hardware/bom.csv             # 物料清单（README 里的表由它生成）
├── sim/                         # Velxio 仿真工程（回送模式）
└── firmware/
    ├── platformio.ini           # esp32（SX1276）、esp32-sx1262、sim、native 四个环境
    ├── LoraLink/
    │   ├── LoraLink.ino         # 主程序：模块、收发、串口
    │   ├── config.h             # 引脚、无线参数、周期
    │   ├── packet.h             # 报文格式、签名、解码（纯逻辑）
    │   ├── sha256.h             # SHA-256 和 HMAC（纯逻辑）
    │   ├── lora_link.h          # 序号、防重放、占空比（纯逻辑）
    │   ├── sensors.h            # BME280
    │   ├── radio_irq.h          # 无线模块中断
    │   ├── app.h                # 串口命令解析、状态灯
    │   └── secrets.example.h    # 密钥模板，复制为 secrets.h
    ├── test/                    # pio test -e native
    └── fuzz/                    # 模糊测试
```
