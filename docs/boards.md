# 开发板速查

选引脚、接模块之前查这里。每块板子列出：逻辑电平、不要动的引脚、有限制的引脚、默认总线引脚。具体到某个模组版本时以官方数据手册为准。

新建项目用的开发板预设在 [`templates/boards.json`](../templates/boards.json)，命令行里 `python tools/wyvern.py boards` 可以列出来。

## 总览

| 预设 | 开发板 | 电平 | 内存 | 无线 | Velxio |
| --- | --- | --- | --- | --- | --- |
| `esp32` | ESP32 DevKit V1（ESP-WROOM-32） | 3.3V | 320 KB RAM | WiFi、蓝牙 | 服务器端仿真 |
| `esp32s3` | ESP32-S3-DevKitC-1 | 3.3V | 512 KB RAM，部分型号带 PSRAM | WiFi、BLE | 服务器端仿真 |
| `esp32c3` | ESP32-C3-DevKitM-1 | 3.3V | 400 KB RAM | WiFi、BLE | 服务器端仿真 |
| `uno` | Arduino Uno R3（ATmega328P） | 5V | 2 KB RAM | 无 | 浏览器内仿真 |
| `nano` | Arduino Nano（ATmega328P） | 5V | 2 KB RAM | 无 | 浏览器内仿真 |
| `blackpill` | STM32F411CE Black Pill | 3.3V | 128 KB RAM | 无 | 仅网页版，付费计划 |
| `pico` | Raspberry Pi Pico（RP2040） | 3.3V | 264 KB RAM | 无（Pico W 有 WiFi） | 浏览器内仿真 |

所有 3.3V 的板子引脚都**不能直接接 5V 信号**（Black Pill 的部分引脚除外，见下文）。5V 模块的输出接 3.3V 板子时，用电阻分压或电平转换模块，做法见 [接线与物料清单规范](wiring-and-bom.md#电平)。

## ESP32 DevKit V1（`esp32`）

| 类别 | 引脚 | 说明 |
| --- | --- | --- |
| 不要用 | GPIO6–11 | 接着模组内部的 SPI flash，动了就死机 |
| 上电时被读取 | GPIO0、2、5、12、15 | 上电瞬间的电平决定启动模式。GPIO12 上电为高会把 flash 电压设成 1.8V，导致无法启动；GPIO0 上电为低进入下载模式。这几个脚不要接上电时会被拉高或拉低的模块 |
| 上电时会输出信号 | GPIO1、3、5、14、15 | 开机时会短暂输出波形，不要接继电器、电机驱动这类“一抖就动作”的负载 |
| 只能输入 | GPIO34、35、36、39 | 没有内部上下拉，按键要外接上拉电阻 |
| 串口 | GPIO1（TX）、GPIO3（RX） | 接着 USB 转串口芯片，调试和上传用 |
| ADC 限制 | ADC2：GPIO0、2、4、12–15、25–27 | WiFi 打开后 ADC2 不能用，模拟输入请用 ADC1（GPIO32–39） |
| 推荐通用引脚 | GPIO4、13、16–19、21–23、25–27、32、33 | 输出、PWM、中断都可以 |

- 默认 I2C：SDA = GPIO21，SCL = GPIO22。默认 SPI（VSPI）：SCK 18、MISO 19、MOSI 23、SS 5。
- 板载 LED：GPIO2。
- 单个引脚输出电流按 20mA 以内设计；继电器、电机、灯带一律经三极管、MOSFET 或驱动模块。
- 用 WROVER 模组（带 PSRAM）时，GPIO16、17 被 PSRAM 占用。

## ESP32-S3-DevKitC-1（`esp32s3`）

| 类别 | 引脚 | 说明 |
| --- | --- | --- |
| 不要用 | GPIO26–32 | 接着 flash |
| 视型号不要用 | GPIO33–37 | N8R8、N16R8 等带八线 PSRAM 的型号占用这几个脚 |
| 上电时被读取 | GPIO0、3、45、46 | GPIO0 上电为低进入下载模式 |
| USB | GPIO19（D-）、GPIO20（D+） | 原生 USB，用于标有 USB 的那个接口 |
| 串口 | GPIO43（TX）、GPIO44（RX） | 接着标有 UART 的接口 |
| ADC 限制 | ADC2：GPIO11–20 | WiFi 打开后不能用，模拟输入请用 ADC1（GPIO1–10） |
| 板载 RGB 灯 | GPIO48（v1.0）或 GPIO38（v1.1） | WS2812 彩灯，要用 `neopixelWrite()` 或灯带库驱动，不能直接 `digitalWrite` |

- 推荐通用引脚：GPIO1、2、4–18、21、38–42、47（注意避开上面列出的）。
- 模板默认把心跳灯放在外接的 GPIO4 上。

## ESP32-C3-DevKitM-1（`esp32c3`）

| 类别 | 引脚 | 说明 |
| --- | --- | --- |
| 上电时被读取 | GPIO2、8、9 | GPIO9 接 BOOT 键，上电为低进入下载模式；GPIO8 下载时必须为高 |
| USB | GPIO18（D-）、GPIO19（D+） | 原生 USB/JTAG |
| 串口 | GPIO21（TX）、GPIO20（RX） | 接着 USB 转串口芯片 |
| ADC | ADC1：GPIO0–4 | GPIO5 属于 ADC2，开 WiFi 后不能用 |
| 板载 RGB 灯 | GPIO8 | WS2812 彩灯 |

- 推荐通用引脚：GPIO0、1、3、4、5、6、7、10。
- Arduino 核心默认 I2C 是 SDA = GPIO8、SCL = GPIO9，正好是上电敏感脚。I2C 模块自带上拉，一般不影响启动，但更稳妥的做法是 `Wire.begin(4, 5)` 换到别的脚。
- 常见的 ESP32-C3 SuperMini 小板引脚不同（LED 在 GPIO8 且低电平点亮，串口走原生 USB），用它时要改 `config.h` 并在 `platformio.ini` 里加 `-D ARDUINO_USB_CDC_ON_BOOT=1`。

## Arduino Uno R3 / Nano（`uno`、`nano`）

| 类别 | 引脚 | 说明 |
| --- | --- | --- |
| 尽量不用 | D0、D1 | 硬件串口，接着 USB；占用后上传和串口调试会出问题 |
| PWM | D3、5、6、9、10、11 | `analogWrite` 只在这几个脚有效 |
| 外部中断 | D2、D3 | `attachInterrupt` 只支持这两个脚 |
| I2C | A4（SDA）、A5（SCL） | |
| SPI | D10（SS）、11（MOSI）、12（MISO）、13（SCK） | |
| 只能模拟输入 | A6、A7（仅 Nano） | 不能当数字引脚用 |
| 板载 LED | D13 | 和 SPI 的 SCK 共用 |

- 单脚输出按 20mA 以内设计，所有引脚合计不超过 200mA。
- 3.3V 模块的输出（比如 HC-SR501 人体传感器）一般能被认作高电平：ATmega328P 在 5V 供电时高电平门限是 0.6 × VCC = 3.0V，余量只有约 0.3V，线长或干扰大时加电平转换。反方向（开发板输出接 3.3V 模块的输入）必须分压或电平转换。
- 只有 2 KB RAM：字符串常量用 `F("...")` 放进 flash，避免使用 `String` 拼接。
- 用了 `Servo` 库后 D9、D10 的 PWM 失效；`tone()` 会影响 D3、D11 的 PWM。
- Nano 兼容板多为旧引导程序，上传报 `not in sync` 时，`platformio.ini` 里把 `board` 改成 `nanoatmega328`。

## STM32F411CE Black Pill（`blackpill`）

| 类别 | 引脚 | 说明 |
| --- | --- | --- |
| 不要用 | PA13（SWDIO）、PA14（SWCLK） | 烧录和调试接口，占用后 ST-Link 连不上 |
| USB | PA11（D-）、PA12（D+） | 原生 USB，串口监视器走这里 |
| 驱动能力弱 | PC13、PC14、PC15 | 只能吸收约 3mA、低速，PC13 只适合点板载 LED |
| 启动相关 | BOOT0 按键、PB2（BOOT1） | PB2 尽量不用 |
| 板载 LED | PC13 | 低电平点亮 |
| 按键 | PA0（KEY） | 板载按键，按下为低 |

- 默认 I2C1：SCL = PB6、SDA = PB7。`Serial1`：TX = PA9、RX = PA10。
- 除 PA0、PB5 外的 I/O 在数据手册引脚表里都标 FT（耐 5V），但只限数字输入和开漏输出；用作模拟输入时不耐 5V，推挽输出高电平也只有 3.3V。拿不准时按 3.3V 处理。
- 硬件定时器能直接输出高频 PWM（比如 4 针风扇要的 25 kHz），见 [fan-controller](../projects/fan-controller/)。
- 市面上有不少用兼容芯片的板子，烧录或 USB 识别出问题时先确认芯片丝印。

## Raspberry Pi Pico（`pico`）

| 类别 | 引脚 | 说明 |
| --- | --- | --- |
| 不在排针上 | GP23、24、25、29 | 板内用途：电源模式、VBUS 检测、板载 LED、VSYS 电压检测 |
| ADC | GP26、27、28（ADC0–2） | 12 位，参考电压 3.3V |
| 默认 I2C | GP4（SDA）、GP5（SCL） | arduino-pico 核心的 `Wire` 默认值 |
| 默认串口 | GP0（TX）、GP1（RX） | 对应 `Serial1`；`Serial` 是 USB 串口 |
| 板载 LED | GP25 | Pico W 的 LED 接在无线芯片上，用 `LED_BUILTIN` 即可 |

- 所有 GPIO 都能输出 PWM，都能做中断。
- 引脚不耐 5V。3V3 引脚对外供电按 300mA 以内设计。
- VSYS 可接 1.8–5.5V 的电池或电源，板载 DC-DC 转成 3.3V。

## Velxio 仿真支持

| 开发板 | 在哪里运行 | 费用 |
| --- | --- | --- |
| Uno、Nano、Pico | 浏览器内（avr8js、rp2040js） | 免费 |
| ESP32、ESP32-S3、ESP32-C3 | Velxio 服务器上的 QEMU | 免费可用，免费计划单次运行有时长限制 |
| STM32 系列 | 仅 velxio.dev 网页版 | 需要付费计划 |

CI 里在 Velxio 上自动仿真（`velxio-cli run`）需要付费计划的令牌；`velxio-cli lint` 免费；Uno 和 Nano 的测试场景另有免费的本地仿真（avr8js），CI 每次都跑。详见 [Velxio 仿真](velxio.md)。以上情况为 2026 年 12 月查阅 Velxio 文档所得，计划和限制可能调整，以[官网](https://velxio.dev/)为准。

## 新增开发板预设

在 [`templates/boards.json`](../templates/boards.json) 里加一项，字段含义：

| 字段 | 含义 |
| --- | --- |
| `label`、`mcu` | 显示名和主控型号，写进生成的 README 和物料表 |
| `family` | `esp32`、`avr`、`stm32`、`rp2040` 之一，决定仿真固件的文件格式 |
| `platform`、`board` | PlatformIO 的 platform 和 board |
| `env_extra`、`build_flags` | 追加到 `platformio.ini` 真板环境里的行和编译参数 |
| `logic_voltage` | 逻辑电平说明 |
| `led_pin`、`led_active_low`、`led_note` | 心跳灯引脚、是否低电平点亮、给人看的说明 |
| `wifi` | 是否生成 WiFi 相关文件（`net.h`、`secrets.example.h`） |
| `serial_wait` | 串口是否走原生 USB；是的话开机最多等 2 秒再打印 |
| `upload` | 上传方式说明 |
| `velxio_kind`、`diagram_type`、`diagram_id` | Velxio CI 的开发板类型、`diagram.json` 里的元件类型和 id；不支持仿真时三项都留空 |

提交后 `templates` 工作流会用新预设生成项目、跑单元测试并编译，编译不过就说明预设有问题。
