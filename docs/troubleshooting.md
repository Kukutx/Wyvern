# 故障排查

按现象查。每条先写最常见的原因，越往后越少见。某个项目特有的问题写在该项目 README 的“常见问题”里；装工具、第一次烧录的问题见 [上手指南](getting-started.md#常见问题)。

排查前先做两件事：

1. 打开串口监视器（`pio device monitor`，波特率 115200），输入 `status` 看固件版本和状态。很多问题串口日志里已经写了原因。
2. 对照项目 README 的接线表，逐根检查一遍。照片比文字描述更容易发现问题。

## 电脑找不到开发板 / 上传失败

| 现象 | 原因和做法 |
| --- | --- |
| 插上后设备管理器里没有新端口 | 数据线只能充电（最常见），换一根确定能传数据的线；或者缺驱动：板载 CH340 装 WCH 的驱动，CP2102 装 Silicon Labs 的驱动。macOS 和 Linux 一般不用装 |
| ESP32 卡在 `Connecting........` | 按住 BOOT 键，看到 `Connecting` 后再松开。经常要这样做的话，可能是 GPIO0、2、12 接了模块，上电时电平不对，见 [开发板速查](boards.md#esp32-devkit-v1esp32) |
| ESP32 报 `A fatal error occurred: ... chip stopped responding` | USB 口供电不够或线太长。换机箱后面的 USB 口、短线；外接的电机、灯带先断开再上传 |
| Uno / Nano 报 `stk500_getsync(): not in sync` | 板子型号选错：很多 Nano 兼容板是旧引导程序，把 `platformio.ini` 里的 board 改成 `nanoatmega328`。另外 D0、D1 接了模块也会占用串口，上传时先拔掉 |
| Black Pill 上传失败 | 默认用 ST-Link，检查 SWDIO、SWCLK、GND、3.3V 四根线；用 USB 的 DFU 方式时，按住 BOOT0 再按一下 NRST 进入 DFU，Windows 上用 Zadig 把驱动换成 WinUSB |
| Pico 找不到端口 | 第一次上传前按住 BOOTSEL 再插 USB，电脑上会出现一个 U 盘；之后就能直接上传 |
| 上传成功后端口消失或换了编号 | ESP32-S3、C3 用原生 USB 时，复位后端口会重新枚举。等两秒再开串口监视器，或者换用标有 UART 的接口 |
| 端口被占用 | 关掉其他串口监视器（Arduino IDE、另一个终端里的 `pio device monitor`、其他串口工具） |

## 开机后反复重启

先看串口里重启前最后几行：

| 串口里的提示 | 原因和做法 |
| --- | --- |
| `Brownout detector was triggered` | 电压被拉低了。电机、舵机、继电器、灯带启动时电流大，不要从开发板的 3.3V / 5V 引脚取电，单独供电并共地；电源端并一个 470µF 以上的电解电容。USB 线太细太长也会这样 |
| `Task watchdog got triggered` 或 `rst:0x8 (TG1WDT_SYS_RESET)` | 主循环被卡住了：`delay()` 太长、`while` 等某个条件、网络操作阻塞。按 [固件约定](firmware-guide.md#主循环不阻塞) 改成非阻塞 |
| `Guru Meditation Error` 后面跟一串地址 | 程序崩溃。ESP32 项目的 `platformio.ini` 都开了 `esp32_exception_decoder`，用 `pio device monitor` 看就会显示崩在哪个函数哪一行。常见原因是空指针、数组越界、栈溢出（局部数组太大，改成 `static` 或放到全局） |
| `flash read err` 或 `invalid header` | 固件没烧完整，或者分区表和固件不匹配。重新上传；改过分区（`board_build.partitions`）后要用 USB 上传一次，无线升级不会改分区表 |
| Uno / Nano 没有任何提示就重启 | 常见原因是内存用完了：`pio run` 输出里 RAM 超过 80% 就要注意。字符串常量用 `F("...")` 放到 Flash 里 |

## 串口没有输出或全是乱码

- 波特率不对：项目统一用 115200。ESP32 开机时以 74880 输出一段 ROM 信息，这一段乱码是正常的。
- ESP32-C3、S3 接的是原生 USB 口：Arduino IDE 里把 USB CDC On Boot 设为 Enabled，或者改接 UART 口。
- 刚上电的输出没看到：板子复位得比串口监视器打开得快。打开监视器后按一下复位键。
- Uno / Nano 的 D0、D1 接了别的模块：串口和这两个脚是同一个，拔掉后再试。

## 传感器读不到或数值不对

**I2C 设备（BME280、LCD1602、OLED 等）**

- 地址不对：BME280 是 0x76 或 0x77（看 SDO 接哪），LCD1602 转接板是 0x27 或 0x3F。项目的 `config.h` 里可以改地址。
- SDA、SCL 接反，或者没接到默认引脚：ESP32 是 GPIO21 / 22，Uno 是 A4 / A5，见 [开发板速查](boards.md)。
- 电平不匹配：5V 的模块接 3.3V 的板子，要用电平转换，做法见 [接线与物料清单规范](wiring-and-bom.md#电平)。
- 线太长（超过 50 厘米）或者同一总线上模块太多：降低速度，或者换短线，必要时加 4.7kΩ 上拉电阻。

**DHT22 / DHT11**

- 数据线要有 4.7k–10kΩ 上拉电阻，带小电路板的模块一般已经焊好了。
- 两次读取间隔不能小于 2 秒，读得太快会一直失败。

**模拟传感器（土壤湿度、电位器、光敏电阻）**

- ESP32 开了 Wi-Fi 后，ADC2 的引脚读不了数，模拟输入接 ADC1 的引脚。
- ESP32 的 ADC 在两端不线性，0.1V 以下和 3.1V 以上读数不准。需要准确时用 `analogReadMilliVolts()`，或者做两点校准（plant-waterer 的 `cal dry` / `cal wet` 就是这个做法）。
- 读数跳得厉害：多次读取取平均，传感器的电源和地线直接连到开发板，不要和电机共用一段线。

## 电机、继电器、水泵工作不正常

- 一启动开发板就重启：见上文“Brownout”，电机和开发板分开供电、共地。
- 完全不动：外部电源和开发板没有共地，控制信号没有参考电平。
- 继电器反着动作：很多继电器模块是低电平触发，固件里要把输出电平反过来（比如 plant-waterer 的 `PUMP_ACTIVE_LOW`）。
- 电机或水泵断开时开发板死机：感性负载断电时有反向电压，直接用 MOSFET 驱动时要并联续流二极管（如 1N5819，负极接电源正极）。
- 上电瞬间电机抖一下：控制脚选了上电时会输出信号的引脚，换一个，见 [开发板速查](boards.md)。

## 连不上 Wi-Fi

- ESP32 只支持 2.4GHz。双频路由器给 2.4GHz 单独起个名字更容易排查。
- Wi-Fi 名和密码区分大小写，前后不要有空格。
- 路由器只开了 WPA3：改成 WPA2/WPA3 混合模式。
- 信号太弱：串口里会打印信号强度，低于 -80 dBm 时连接不稳定。
- 打不开 `http://<名字>.local/`：有的安卓手机和公司网络不支持 mDNS，改用串口里打印的 IP 地址。
- 无线升级（OTA）失败：电脑和开发板要在同一个网段；上传时设备会反过来连接电脑，电脑防火墙要允许上传工具接收连接；口令和 `secrets.h` 里的 `OTA_PASSWORD` 一致。

## 编译失败

- `xxx.h: No such file or directory`：缺库。PlatformIO 的库写在 `platformio.ini` 的 `lib_deps` 里，会自动下载；Arduino IDE 要在库管理器里手动装，名字见项目 README。
- `'ledcSetup' was not declared` 这类 API 不存在：网上的例子是旧版 ESP32 核心的写法。仓库用的平台版本见 [固件约定](firmware-guide.md#依赖版本)。
- Arduino IDE 能编译、PlatformIO 不行（或反过来）：`.ino` 会被自动加上函数声明，条件编译里定义的类型不要直接写在顶层函数的参数里。
- 下载平台或库失败：PlatformIO 需要访问 `registry.platformio.org` 和 `dl.registry.platformio.org`，检查网络或代理。

## 仿真

- Velxio 里固件不运行：先在项目的 `firmware` 目录运行 `pio run -e sim`，仿真工程用的是仿真版固件。
- 本地仿真报“不支持的元件”：本地仿真只覆盖 Uno / Nano 的常用元件，其余的用 Velxio，见 [Velxio 仿真](velxio.md#免费的本地仿真uno--nano)。
- 场景超时：仿真时间预算是整个场景的总时长，在项目工作流里调大 `sim-timeout-ms`，本地运行加 `--timeout`。

## 报告问题

还是解决不了时开 Issue，附上：

- 项目名和 `status` 命令输出的固件版本；
- 开发板型号和购买链接（兼容板差异很大）；
- 串口日志（从上电开始）；
- 接线照片或接线表。
