# env-node：ESP32 环境数据节点

一块 ESP32 加一个 BME280（或 DHT22），放在房间、阳台或仓库里记录温度、湿度和气压。浏览器打开设备地址就能看实时数值和最近 24 小时的曲线；也可以接入 Home Assistant、Prometheus/Grafana，或者把数据导出成 CSV。

不需要电脑一直开着，也不依赖云服务。Wi-Fi 和 MQTT 可以在手机上设置，不用改代码重新编译；没有路由器时，设备会自己开热点，手机连上就能看。

| 项目 | 内容 |
| --- | --- |
| 开发板 | ESP32 DevKit V1（ESP-WROOM-32） |
| 传感器 | BME280（温度、湿度、气压）或 DHT22（温度、湿度） |
| 逻辑电平 | 3.3V |
| 状态 | 固件完成，单元测试和 CI 编译通过，待真板验证 |

| 仪表盘 | 手机上的网络设置 |
| --- | --- |
| <img src="docs/images/dashboard.png" alt="仪表盘：当前读数、最低最高值和 6 小时曲线" width="600"> | <img src="docs/images/setup.png" alt="网络设置页：扫描到的 Wi-Fi 列表" width="220"> |

截图用的是模拟数据。

## 功能

- 每 5 秒读一次传感器，按分钟取平均，保存最近 24 小时（在内存里，重启后清空）。
- 网页仪表盘：当前温度、湿度、气压、露点，所选时间段的最低值和最高值，1 / 6 / 24 小时曲线，鼠标或手指移到曲线上显示具体数值。界面有中文、English、Italiano 三种语言，跟随系统深色模式，不需要外网。
- 数据接口：`/api/now`（当前读数）、`/api/history`（历史）、`/api/history.csv`（下载 CSV）、`/metrics`（Prometheus），格式见 [docs/api.md](docs/api.md)。
- MQTT（可选）：定时发布读数，并通过自动发现直接出现在 Home Assistant 和 Lindworm（三维数字孪生）里。
- 找板子：在 Home Assistant 或 Lindworm 里点一下 Identify，这块板子的蓝灯长亮短灭半分钟，几个节点放在一起也分得清。
- 网页配网：手机连上设备热点会自动弹出设置页，从扫描到的列表里选 Wi-Fi、填密码，MQTT 也在这里填；设置存在闪存里，重启不丢。密码不会在网页上显示。
- 热点兜底：开机 2 分钟还连不上路由器，就打开热点 `Wyvern-Env`；路由器恢复后热点自动关闭。有手机连着热点时，设备每 10 分钟才试一次连路由器，免得热点反复掉线。
- 局域网域名：`http://<节点 ID>.local/`，节点 ID 形如 `env-node-a1b2c3`，后 6 位来自芯片 MAC，多块板子不会重名。
- 无线升级（可选）：设置口令后可以不插 USB 更新固件。
- 读数检查：超出传感器量程的数值丢弃；连续 3 次读失败判为故障，每 30 秒自动重新初始化，接触不良恢复后不用重启。
- 可以在 Velxio 里仿真（用 DHT22 代替 BME280）。

## 物料清单

<!-- bom:start -->
<!-- 本表由 hardware/bom.csv 生成，改表请改 CSV 后运行 python tools/wyvern.py check --fix -->

| 编号 | 物料 | 规格 | 数量 | 说明 |
| --- | --- | --- | --- | --- |
| U1 | ESP32 DevKit V1 | ESP-WROOM-32，30 针或 38 针都可以 | 1 | 主控 |
| U2 | BME280 模块 | I2C，3.3V 供电（常见丝印 GY-BME280） | 1 | 温度、湿度、气压；买时确认不是 BMP280（没有湿度） |
| U3 | DHT22 模块（AM2302）（可选） | 三针带上拉电阻的模块 | 1 | 代替 BME280，只测温湿度，便宜但精度和稳定性差一些 |
|  | 杜邦线 | 母对母 | 4 | 传感器接开发板 |
|  | USB 数据线 | 能传数据的线（只能充电的线识别不到板子） | 1 | 供电、烧录和串口调试 |
|  | USB 电源（可选） | 5V 1A | 1 | 长期放置时供电；手机充电器即可 |
<!-- bom:end -->

## 接线

| 开发板 | BME280 |
| --- | --- |
| 3V3 | VCC |
| GND | GND |
| GPIO21 | SDA |
| GPIO22 | SCL |

DHT22 的接法、摆放位置的建议见 [docs/wiring.md](docs/wiring.md)。传感器不要贴着开发板装，否则温度会偏高。

## 烧录

最省事的办法是网页烧录：在电脑上用 Chrome 或 Edge 打开 <https://kukutx.github.io/Wyvern/flash/>，插上开发板，点一下按钮，不用装任何软件。写进去的是 BME280 版的默认设置，Wi-Fi 和 MQTT 之后在手机上填，见“第一次设置”。烧过的板子升级时不勾选清空，设置会保留。

要改 `config.h`、用 DHT22 或开无线升级，就自己编译：

1. 用 VS Code（装好 PlatformIO 插件）打开 `projects/env-node/firmware` 文件夹。
2. （可选）复制 `EnvNode/secrets.example.h` 为 `EnvNode/secrets.h`，把 Wi-Fi、MQTT 写进固件，开无线升级也在这里填口令。这个文件不会进仓库。不建这个文件也行：第一次开机时在手机上设置，见下面的“第一次设置”。
3. 用 DHT22 的话，把 `EnvNode/config.h` 里的 `SENSOR_KIND` 改成 `SENSOR_KIND_DHT22`。
4. 运行 `pio run -t upload` 上传。一直卡在 `Connecting...` 时按住板子上的 BOOT 键。
5. `pio device monitor` 打开串口，看到 `READY` 即启动成功。连上 Wi-Fi 后会打印 IP，例如 `[net] 已连接 "MyWiFi"，IP 192.168.1.50，信号 -61 dBm`。

也可以用 Arduino IDE 打开 `firmware/EnvNode/EnvNode.ino`：开发板选 ESP32 Dev Module，Partition Scheme 选 Minimal SPIFFS (1.9MB APP with OTA/128KB SPIFFS)，在库管理器里装 Adafruit BME280 Library、DHT sensor library、PubSubClient（会提示一并安装 Adafruit Unified Sensor 和 Adafruit BusIO，都装上）。

## 第一次设置

1. 设备开机后没有可用的 Wi-Fi 设置时，会打开热点 `Wyvern-Env`（口令 `wyvern123`，在 `config.h` 里改）。
2. 手机连上这个热点，系统一般会自动弹出设置页；没弹出就在浏览器打开 `http://192.168.4.1/setup`。
3. 点“扫描”从列表里选你的 Wi-Fi，填密码；要接 Home Assistant 或 Lindworm 就展开“MQTT”填服务器地址；节点名写它所在的房间，如 `kitchen`。保存后设备重启并连上路由器，页面会显示新的访问地址。

以后换路由器、改密码也是同样的步骤：设备连不上 Wi-Fi 两分钟后会自己打开热点。网页里保存的设置优先于 `secrets.h`；串口输入 `forget` 清除，回到编译时的设置。

为了安全，设置只能在连着设备热点时修改；在 `secrets.h` 里设了 `OTA_PASSWORD` 的话，也可以在局域网里打开 `http://<地址>/setup`，用用户名 `admin` 和这个口令登录后修改。

## 使用

- **看数据**：浏览器打开串口里打印的 IP，或者 `http://env-node-xxxxxx.local/`（Windows 10 以后、macOS、iOS 都支持 `.local`；部分安卓手机不支持，用 IP）。
- **没有路由器**：手机连热点 `Wyvern-Env`，口令 `wyvern123`，打开 `http://192.168.4.1/`。热点名和口令在 `config.h` 里改。
- **导出数据**：网页底部的“下载 CSV”，或者 `http://<地址>/api/history.csv?minutes=60`。

### 状态灯

| 板载蓝灯 | 含义 |
| --- | --- |
| 每 2 秒短闪一下 | 正常，已连上路由器 |
| 每 0.5 秒短闪一下 | 传感器正常，但没连上路由器（可能在热点模式） |
| 均匀快闪 | 传感器读不到数，检查接线；开机头 2 秒也是这样 |
| 长亮短灭，每秒一次 | 收到了“找板子”指令（Identify 按钮，或串口 `identify`），半分钟后恢复 |

### 接入 Home Assistant

1. Home Assistant 里装好 MQTT 服务器（如 Mosquitto 加载项）和 MQTT 集成。
2. 在设置页的“MQTT”里填 Home Assistant 的 IP、用户名和密码（或者写在 `secrets.h` 里重新上传）。
3. 设备连上后会自动出现在“设置 → 设备与服务 → MQTT”下，包含温度、湿度、气压、露点、Wi-Fi 信号五个实体和一个 Identify 按钮，不需要写 YAML。

设备断电或断网约 45 秒后，实体显示为“不可用”。

### 接入 Lindworm

[Lindworm](https://github.com/Kukutx/Lindworm) 是一个三维数字孪生平台。它读同一份自动发现配置，节点连上 MQTT 服务器后自己出现在对应的房间里，读数、历史、告警和 Identify 都能用，不用逐台配置。Lindworm 仓库的 [`examples/wyvern`](https://github.com/Kukutx/Lindworm/tree/main/examples/wyvern) 里有房间模型和一条命令启动的部署文件（MQTT 服务器和 Lindworm）。

### 接入 Prometheus / Grafana

把设备加进 Prometheus 的抓取目标即可，配置示例和指标列表见 [docs/api.md](docs/api.md#get-metrics)。

## 校准

BME280 出厂精度约 ±1°C、±3%RH，DHT22 约 ±0.5°C、±2~5%RH，个体差异常见。把设备和一个可信的温湿度计放在一起半小时，对比后在 `config.h` 里填偏移量：

```c
#define TEMP_OFFSET_C -1.2f   // 设备比参考温度计高 1.2°C
#define HUM_OFFSET_PCT 3.0f   // 设备比参考湿度计低 3%
```

## 调参

所有参数都在 [`firmware/EnvNode/config.h`](firmware/EnvNode/config.h)。

| 参数 | 默认 | 什么时候改 |
| --- | --- | --- |
| `SENSOR_KIND` | `SENSOR_KIND_BME280` | 用 DHT22 |
| `SAMPLE_PERIOD_MS` | 5000 | 想读得更勤或更省电；DHT22 不能低于 2000 |
| `TEMP_OFFSET_C` / `HUM_OFFSET_PCT` | 0 | 校准，见上一节 |
| `HISTORY_BUCKET_S` / `HISTORY_SIZE` | 60 / 1440 | 想保存更长时间：比如 300 秒一个点就是 5 天 |
| `NODE_NAME` | `env-node` | 有多个节点时起个好认的名字，如 `balcony` |
| `AP_SSID` / `AP_PASSWORD` | `Wyvern-Env` / `wyvern123` | 改热点名和口令（至少 8 位） |
| `AP_FALLBACK_MS` | 120000 | 连不上路由器多久后开热点 |
| `WIFI_RETRY_AP_BUSY_MS` | 600000 | 有手机连着热点时，隔多久才试一次连路由器（每次尝试热点会断几秒） |
| `MQTT_PUBLISH_MS` | 60000 | MQTT 发布间隔 |
| `PIN_I2C_SDA` / `PIN_I2C_SCL` / `PIN_DHT` | 21 / 22 / 4 | 传感器接在别的引脚上 |

## 测试

```bash
cd firmware
pio test -e native     # 纯逻辑单元测试（读数检查、历史、退避、命令解析、配网表单、各种输出格式），不需要开发板
```

`firmware/fuzz/` 里是模糊测试：任意串口输入和网页表单都不能越界，表单不能把设置改成不合法的样子，给网页的设置里不会带出密码，命令解析不受大小写和空白影响，JSON 字符串转义后能原样解回，数值格式和节点 ID 始终合法。运行方法见 [固件约定](../../docs/firmware-guide.md#模糊测试)。

开 PR 或合并到 master 后，GitHub Actions 会跑单元测试，并编译真板固件、带 `secrets.h` 的版本和仿真固件，配置在 [`.github/workflows/env-node.yml`](../../.github/workflows/env-node.yml)。

### 没有板子时：虚拟节点

[`firmware/host/`](firmware/host/) 把 `EnvNode.ino` 原样编译到电脑上运行（Linux、macOS、WSL，需要 g++ 或 clang++），连真的 MQTT 服务器，也能打开网页。只有传感器、Wi-Fi 和闪存是假的，读数是编出来的。

```bash
python projects/env-node/firmware/host/virtual_node.py --broker 127.0.0.1 --name kitchen --http 8081
python -m pytest projects/env-node/firmware/host    # 集成测试，要装 mosquitto 和 mosquitto-clients
```

CI 用它检查自动发现、读数、Identify 指令、传感器故障、断电和 MQTT 服务器重启。

## 仿真

[`sim/`](sim/) 里是 Velxio 仿真工程：ESP32 加一个 DHT22（Velxio 没有 BME280，仿真固件自动换成 DHT22）。`scenario.yaml` 把模拟温度调到 31.5°C，再确认固件读到了这个值。

```bash
cd firmware && pio run -e sim               # 编译仿真固件
cd ../sim && velxio-cli lint .              # 检查工程，免费
python tools/wyvern.py sim-pack env-node    # 在仓库根目录运行，打包给 Velxio 网页版
```

在网页版里，ESP32 会连上 Velxio 的模拟网络，点工具栏上的 Wi-Fi 标记可以打开设备网页。仿真里不连 MQTT、不开热点。详细做法见 [docs/velxio.md](../../docs/velxio.md)。

## 常见问题

- **串口提示 `找不到 bme280`**：先查 SDA/SCL 是否接反；再确认模块是 BME280 而不是 BMP280（BMP280 没有湿度，芯片 ID 不同，库会拒绝）。两种模块外观几乎一样，BME280 的芯片是方形，BMP280 是长方形。
- **温度比实际高**：传感器离 ESP32 太近，或者装在不通风的盒子里。见 [docs/wiring.md](docs/wiring.md#摆放)。
- **一直连不上 Wi-Fi**：ESP32 只支持 2.4GHz；Wi-Fi 名和密码区分大小写；`net` 命令可以看当前状态和设置来源。等两分钟热点打开后，按“第一次设置”重新填一遍。
- **连上热点后没有弹出设置页**：在浏览器里手动打开 `http://192.168.4.1/setup`。有的手机要先关掉移动数据。
- **热点连上了但打不开网页**：手机可能因为“这个网络没有互联网”自动切回了移动数据，在提示里选“保持连接”。
- **曲线有断开的地方**：那段时间传感器没读到数，或者设备重启过（历史在内存里，重启清空）。

## 目录

```
env-node/
├── README.md
├── ROADMAP.md
├── docs/
│   ├── wiring.md              # 接线与摆放
│   └── api.md                 # HTTP、MQTT、串口接口
├── hardware/bom.csv           # 物料清单（README 里的表由它生成）
├── sim/                       # Velxio 仿真工程
└── firmware/
    ├── platformio.ini
    ├── EnvNode/               # 固件源码，也是 Arduino IDE 草图目录
    │   ├── EnvNode.ino        # 主程序：采样、串口命令、状态灯
    │   ├── config.h           # 所有可调参数
    │   ├── secrets.example.h  # Wi-Fi、MQTT、OTA 口令模板（复制为 secrets.h）
    │   ├── sensors.h          # BME280 / DHT22 驱动封装
    │   ├── net.h              # Wi-Fi、热点兜底、mDNS、无线升级
    │   ├── web.h              # HTTP 接口
    │   ├── web_page.h         # 仪表盘页面
    │   ├── mqtt_link.h        # MQTT 与 Home Assistant 自动发现
    │   ├── state.h            # 运行状态
    │   ├── config_store.h     # 网页保存的设置（闪存）
    │   ├── provision.h        # 网页配网：表单解析与校验（纯逻辑）
    │   ├── env_math.h         # 读数检查、校准、露点（纯逻辑）
    │   ├── history.h          # 历史压缩与环形缓冲（纯逻辑）
    │   ├── node_logic.h       # 退避、健康判断、分桶、命令解析（纯逻辑）
    │   ├── text_out.h         # 文本输出工具（纯逻辑）
    │   └── report.h           # JSON、CSV、Prometheus、自动发现格式（纯逻辑）
    ├── test/                  # pio test -e native
    ├── host/                  # 虚拟节点：固件在电脑上运行，和 MQTT 的集成测试
    └── fuzz/                  # 模糊测试：串口命令、配网表单、JSON 转义、数值格式、节点 ID
```
