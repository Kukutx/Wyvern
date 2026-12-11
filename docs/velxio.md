# Velxio 仿真

[Velxio](https://velxio.dev/) 是开源（AGPLv3）的浏览器电路与单片机仿真器，用真实的 CPU 仿真运行编译好的固件，元件库里有常用的传感器、显示屏、电机和输入器件。没有实物、或者改了逻辑想先验证一遍时，用它比反复烧录快。

本仓库的做法：**同一份固件**，加一个 `WYVERN_SIM` 编译开关处理仿真和真板的少量差异；电路和自动化测试步骤写成文件放在项目的 `sim/` 里，既能导入网页版手动操作，也能在 CI 里自动运行。

## 支持情况

| 开发板 | 运行位置 | 费用 |
| --- | --- | --- |
| Arduino Uno、Nano、Mega | 浏览器内 | 免费 |
| Raspberry Pi Pico / Pico W | 浏览器内 | 免费 |
| ESP32、ESP32-S3、ESP32-C3 | Velxio 服务器（QEMU） | 免费可用，免费计划单次运行有时长限制 |
| STM32（Blue Pill、Black Pill 等） | 仅 velxio.dev 网页版 | 付费计划；免费账号每个系列有 3 次试用 |
| CI 自动仿真（`velxio-cli run`） | Velxio 服务器 | 付费计划（含 CI 分钟数） |
| CI 工程检查（`velxio-cli lint`） | 本机或 CI 上 | 免费，不需要账号和网络 |
| Uno / Nano 场景本地运行（[`tools/sim`](../tools/sim/avr-run.mjs)，avr8js） | 本机或 CI 上 | 免费，不需要账号和网络 |

计划和价格会调整，以 [velxio.dev](https://velxio.dev/) 为准（本文依据 2026 年 12 月的官方文档）。

## 项目里的仿真文件

```
projects/<项目>/
├── firmware/platformio.ini   # [env:sim]：仿真固件，带 -D WYVERN_SIM=1
└── sim/
    ├── velxio.toml           # 开发板类型、固件路径、默认测试场景
    ├── diagram.json          # 电路：元件和连线（Wokwi 格式，Velxio 原样读取）
    ├── scenario.yaml         # 自动化测试步骤
    └── libraries.txt         # 可选：网页版要安装的 Arduino 库，一行一个
```

`velxio.toml` 示例：

```toml
[velxio]
version = 1
board = "esp32"                                        # Velxio 的开发板类型
firmware = "../firmware/.pio/build/sim/firmware.bin"   # 先 pio run -e sim
diagram = "diagram.json"
scenario = "scenario.yaml"
```

固件路径按开发板不同：AVR 用 `firmware.hex`；ESP32 系列用 `firmware.bin`（同目录下的 `bootloader.bin`、`partitions.bin` 会一起读取）；RP2040 用 `elf = ".../firmware.elf"`。新建项目时工具会按开发板写好。

## 仿真模式下固件的差异

`platformio.ini` 的 `sim` 环境给编译器加 `-D WYVERN_SIM=1`，`config.h` 里据此切换。常见的差异：

| 方面 | 真板 | 仿真 |
| --- | --- | --- |
| WiFi | 按 `secrets.h` 连接家里的网络 | 连 Velxio 内置的开放网络 `Velxio-GUEST` |
| 传感器 | 实际型号（如 BME280） | 元件库里有的型号（如 DHT22、BMP280） |
| 时间参数 | 真实值（如浸润等待 60 秒） | 可以缩短，测试跑得快 |

差异越少越好，只改仿真里确实做不到的部分。

## 在网页上手动仿真

1. 打包成网页版能导入的工程：

   ```bash
   python tools/wyvern.py sim-pack projects/env-node
   # 生成 projects/env-node/sim/build/env-node-velxio.zip
   ```

   不想在本机运行的话，CI 每次编译后会把这个 zip 作为构建产物上传：在 GitHub 的 Actions 页面打开对应项目的运行记录，下载 `velxio-<项目名>`。

2. 打开 [velxio.dev](https://velxio.dev/)，点文件树上方的 “打开” 图标，选这个 zip。电路、代码、所需的库会一起导入。
3. 点运行，打开串口监视器。点选传感器元件可以拖动温度、距离等数值，观察固件的反应。

打包工具做的事：把 `firmware/<草图名>/` 下的源码平铺进 zip（不包含 `secrets.h` 和 `secrets.example.h`），把 `[env:sim]` 里的 `-D` 参数写成 `.ino` 开头的 `#define`（网页版不能传编译参数），按 `lib_deps` 或 `sim/libraries.txt` 生成库清单，再放入 `diagram.json`。

### ESP32 的网络

- 画布上没有放 “WiFi Access Point” 元件时，Velxio 编译时会把代码里所有的 WiFi 名改写成内置网络 `Espressif`、密码清空，所以固件里写什么 SSID 都能连上，串口里显示连接的是 `Espressif` 也属正常。
- 仿真里的 ESP32 能访问互联网（HTTP、MQTT 都可以）。固件开了网页服务时，点工具栏上变绿的 WiFi 图标，就能在浏览器里打开它。
- 访问自己电脑上的服务（本机 MQTT、Home Assistant）需要 Velxio 的本地网关，属于付费功能。
- **CI 里没有网络**：WiFi 可能显示已连接，但收发不了数据。固件不能因为联网失败而卡住，测试场景也不要依赖网络。

## 自动化测试场景

`scenario.yaml` 的步骤按顺序执行，时间都是仿真时间，结果可重复：

```yaml
# projects/env-node/sim/scenario.yaml
name: env-node 读数
version: 1
steps:
  - wait-serial: "READY"           # 等串口出现这段文字
  - set-control:                   # 改元件的数值
      part-id: dht
      control: temperature
      value: 31.5
  - delay: 6s                      # 等一个采样周期
  - write-serial: "status\n"       # 往串口发命令
  - wait-serial: "\"t\":31.5"
```

检查输出引脚用 `expect-pin`，例如确认水泵继电器（接 Uno 的 D7）已经打开：

```yaml
  - expect-pin:
      part-id: uno
      pin: "7"
      expected: 1
```

| 步骤 | 作用 |
| --- | --- |
| `wait-serial` | 等串口输出包含这段文字（子串匹配） |
| `write-serial` | 向开发板串口写入文字 |
| `delay` | 等待一段仿真时间，如 `500ms`、`2s` |
| `set-control` | 设置元件的控制量：按键的 `pressed`、传感器的数值、电位器的 `value` 等 |
| `expect-pin` | 立即读取某个元件引脚的电平，不符则失败 |
| `take-screenshot` | 截取某个元件（如显示屏）的画面，可与基准图比较 |

`part-id` 是 `diagram.json` 里元件的 `id`。控制量名称写错时，运行会失败并列出该元件支持的名称。

## 本机命令行

```powershell
# Windows PowerShell
irm https://velxio.dev/ci/install.ps1 | iex
```

```bash
# macOS / Linux
curl -fsSL https://velxio.dev/ci/install.sh | sh
```

```bash
cd projects/env-node/firmware && pio run -e sim   # 先编译仿真固件
cd ../sim
velxio-cli lint .        # 检查工程：路径、元件 id、连线、场景步骤。免费，不联网
velxio-cli login         # 运行仿真需要登录付费账号
velxio-cli run .         # 按 scenario.yaml 运行
```

## 免费的本地仿真（Uno / Nano）

Uno 和 Nano 项目的场景可以不登录 Velxio，在本机或 CI 里直接跑。[`tools/sim/avr-run.mjs`](../tools/sim/avr-run.mjs) 用 [avr8js](https://github.com/wokwi/avr8js)（Wokwi 和 Velxio 网页版的 AVR 内核同源）运行编译好的 `.hex`，读同一份 `velxio.toml`、`diagram.json`、`scenario.yaml`：

```bash
python tools/wyvern.py sim plant-waterer   # 在仓库根目录运行，需要 Node.js 20 或更新和 PlatformIO
```

这条命令依次做三件事：第一次运行时在 `tools/sim` 里 `npm ci` 安装依赖，`pio run -e sim` 编译仿真固件，再运行场景。仿真时间预算取项目工作流里的 `sim-timeout-ms`，和 CI 一致。常用参数：

| 参数 | 作用 |
| --- | --- |
| `--no-build` | 不重新编译，用已有的 `.pio/build/sim/firmware.hex`（比如固件是用 Arduino IDE 或别的方式编译的） |
| `--timeout 毫秒` | 改仿真时间预算，和 `velxio-cli run --timeout` 同义，默认 10000 |
| `--echo` | 同时打印固件的串口输出 |

每一步成功会打印 `ok … at 3.214 s`；失败时打印原因、最后一段串口输出和 LCD 屏幕内容，退出码为 1。不用 Python 时也可以直接调用运行器：`node tools/sim/avr-run.mjs projects/plant-waterer/sim --timeout 30000`。

它覆盖的范围比 Velxio 小：

| 支持 | 不支持 |
| --- | --- |
| 开发板引脚、串口收发、定时器、EEPROM | 板载外设以外的传感器模型（DHT22、超声波等） |
| 电位器（`set-control … value`，0–1023 对应 0–5 V） | 截图比较（`take-screenshot` 跳过，改为打印 LCD 文字） |
| 按键（`set-control … pressed`，按接线判断高低电平） | `expect-pin` 检查元件引脚（只支持开发板引脚） |
| LCD1602 I2C（应答 I2C，还原屏幕文字） | ESP32、RP2040、STM32 |

用到不支持的元件或步骤时会直接报错，不会悄悄跳过。场景要在两边都能跑，就只用上表左列的元件和步骤；需要更复杂的电路时，项目照常写 Velxio 场景，本地仿真只对 Uno / Nano 生效。

## 在 CI 里自动仿真

每个项目的工作流在编译后都会：

1. 编译 `sim` 环境的固件；
2. 运行 `velxio-cli lint`，检查仿真工程（免费）；
3. Uno / Nano 项目用上一节的本地仿真按 `scenario.yaml` 跑一遍（免费），失败则 CI 失败；
4. 如果仓库配置了 `VELXIO_CLI_TOKEN`，在 Velxio 上也跑一遍，失败则 CI 失败；没有配置则跳过这一步；
5. 打包网页版工程，上传为构建产物。

两种运行共用工作流里的 `sim-timeout-ms`（仿真时间预算，默认 10000 毫秒），场景较长的项目在自己的工作流里调大。

开启第 4 步：

1. 在 velxio.dev 订阅包含 CI 分钟数的计划。
2. 运行 `velxio-cli login --ci --name wyvern`，它会打印一次令牌。
3. 在 GitHub 仓库的 Settings → Secrets and variables → Actions 里新建 secret，名为 `VELXIO_CLI_TOKEN`，值为上一步的令牌。

CI 用的 velxio-cli 版本和校验值固定在 [`tools/ci/install-velxio-cli.sh`](../tools/ci/install-velxio-cli.sh)，升级时改那一个文件。

## 仿真覆盖不到的

- 电源问题：电机启动导致的电压跌落、开发板复位、电池电量。
- 实际接线：接触不良、接反、引脚选错（仿真里接对了不代表实物接对）。
- 模拟量的噪声和漂移、传感器的真实精度。
- 射频距离、干扰、真实网络环境。
- 机械结构：电机转向、轮子打滑、水泵流量。

这些只能上真板验证，验证结果和调好的参数写回项目 README。

## 依据

- Velxio 官方文档（velxio.dev/docs，源码仓库 velxio/velxio_docs）：开发板支持、WiFi 仿真、CI、`velxio.toml` 和场景格式，2026 年 12 月查阅。
- Velxio 网页版导入 Wokwi 格式 zip 的规则来自其开源前端代码（`frontend/src/utils/wokwiZip.ts`）。
- 本地仿真里元件的引脚名、控制量和 LCD 的 I2C 接法对照 Velxio 前端的元件定义；`--timeout` 和 `wait-serial` 的语义对照 Velxio CI 文档（预算是整个场景的仿真时间，`wait-serial` 从上一次匹配之后开始找）。
