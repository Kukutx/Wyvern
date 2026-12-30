# Wyvern · 双足飞龙

[![repo-check](https://github.com/Kukutx/Wyvern/actions/workflows/repo-check.yml/badge.svg?branch=master)](https://github.com/Kukutx/Wyvern/actions/workflows/repo-check.yml)
[![templates](https://github.com/Kukutx/Wyvern/actions/workflows/templates.yml/badge.svg?branch=master)](https://github.com/Kukutx/Wyvern/actions/workflows/templates.yml)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)

[English](README.md) · **简体中文** · [Italiano](README.it.md)

Wyvern 是一个硬件与嵌入式开发的项目仓库。Arduino、ESP32、STM32、RP2040 上的传感器、控制和软硬件集成项目都放在这里，共用一套目录约定、构建流程、文档写法和检查工具：新项目一条命令生成，每个 PR 和 master 上的提交都会自动跑单元测试、编译固件，支持仿真的开发板还会检查 Velxio 仿真工程，Uno 和 Nano 项目的仿真测试场景也会免费完整跑一遍。

名字取自欧洲纹章里的双足飞龙：体型小、动作快，和小型嵌入式设备的特点相近。

## 项目

<!-- projects:start -->
| 项目 | 平台 | 说明 |
| --- | --- | --- |
| [smart-car](projects/smart-car/) | ESP32 + Python | 手机网页遥控、自然语言 AI 控制（能看图）的双电机小车；可选码盘闭环、循迹、舵机扫描、摄像头、离线语音 |
| [env-node](projects/env-node/) | ESP32 + BME280 / DHT22 | 环境数据节点：温湿度和气压、24 小时曲线网页、Prometheus 与 Home Assistant 接入，Wi-Fi 和 MQTT 在手机网页上设置，没有路由器时自动开热点；[在浏览器里就能烧录](https://kukutx.github.io/Wyvern/flash/) |
| [plant-waterer](projects/plant-waterer/) | Arduino Uno + 土壤湿度传感器 | 自动浇花：土干了分次少量浇水，带缺水、传感器故障和每日用量保护，LCD 显示，可在 Velxio 免费仿真 |
| [ble-beacon](projects/ble-beacon/) | ESP32-C3 + BME280 | 电池供电的温湿度信标：每分钟醒来测一次，变化够大才用蓝牙广播（BTHome），其余时间深度睡眠；Home Assistant 自动发现，不需要 Wi-Fi |
| [macropad](projects/macropad/) | Raspberry Pi Pico | USB 宏键盘：插上就是键盘，一个键输入组合键、一段文字或媒体键，短按长按各一个功能，可在 Velxio 免费仿真 |
| [fan-controller](projects/fan-controller/) | STM32F411CE Black Pill + 4 针风扇 | 风扇温控：按温度曲线调节 4 针 PC 风扇的转速（25 kHz 硬件 PWM），测速、堵转和传感器故障时全速保护，曲线在串口里改、断电不丢 |
| [lora-link](projects/lora-link/) | ESP32 + SX1276 / SX1262 | LoRa 点对点传感器链路：不用 Wi-Fi，把几百米到几公里外的温湿度传回来；报文签名防伪造、序号防重放、按欧盟 1% 占空比自动控制发送间隔，网关每包输出一行 JSON |
| [motion-light](projects/motion-light/) | Arduino Nano + 人体传感器 + 光敏电阻 | 感应夜灯：天黑并且有人经过时渐亮，人走后延时熄灭，不会被自己的灯光骗成“天亮”；[新手教程](docs/tutorial.md)用它从零走完整个流程，可在 Velxio 免费仿真 |
<!-- projects:end -->

## 五分钟上手

1. 装好 [VS Code](https://code.visualstudio.com/) 和 PlatformIO 插件、Git、Python 3.10 以上。Windows 上的驱动和常见问题见 [上手指南](docs/getting-started.md)。
2. 克隆仓库：

   ```bash
   git clone https://github.com/Kukutx/Wyvern.git
   cd Wyvern
   ```

3. 从模板新建项目（先用 `boards` 看有哪些开发板预设）：

   ```bash
   python tools/wyvern.py boards
   python tools/wyvern.py new my-sensor --board esp32 --title "温湿度记录仪"
   ```

   生成的项目已经能编译、能上传、有单元测试和 CI，打开后搜索 `TODO(new-project)` 填写自己的内容，包括根目录英文、意大利语 README 项目表里那一行的说明。

4. 编译、上传、看串口：

   ```bash
   cd projects/my-sensor/firmware
   pio run -t upload
   pio device monitor        # 看到 READY 即启动成功，输入 help 查看命令
   ```

5. 提交前检查一遍：`python tools/wyvern.py check`。

## 目录约定

```
Wyvern/
├── projects/<项目名>/      一个硬件项目一个目录
│   ├── README.md           功能、物料、接线、烧录、使用、常见问题
│   ├── ROADMAP.md          已完成和下一步
│   ├── firmware/           PlatformIO 工程；源码目录同时是 Arduino IDE 草图
│   ├── hardware/bom.csv    物料清单，README 里的物料表由它生成
│   ├── docs/               接线说明等补充资料
│   └── sim/                可选：Velxio 仿真工程（电路 + 自动化测试步骤）
├── libraries/              多个项目共用的 Arduino 库，项目用 symlink:// 引用
├── templates/              新项目模板和开发板预设（boards.json）
├── tools/                  仓库工具：wyvern.py（新建、检查、物料表、仿真打包和本地运行）、sim/（Uno / Nano 本地仿真）等
├── docs/                   通用文档
└── .github/                CI 工作流；各项目共用的构建步骤在 actions/firmware/
```

## 约定

- **固件**用 PlatformIO 管理开发板和依赖；源码目录同时是 Arduino IDE 能直接打开的草图文件夹。
- **唯一配置源**：引脚和参数集中在 `config.h`；WiFi 密码等写进 `secrets.h`（不进仓库），仓库里只放 `secrets.example.h`。物料清单只写 `hardware/bom.csv`，README 里的表由工具生成。
- **可测试**：能抽成纯逻辑的代码放进头文件，在电脑上跑单元测试（`pio test -e native`），不依赖开发板。
- **安全兜底在固件里**：超时停机、限位、过流保护不依赖网络、电脑或云端服务。
- **先仿真再上板**：没有实物时先用 [Velxio](https://velxio.dev/) 验证逻辑。
- **CI**：每个项目一个 GitHub Actions 工作流，构建步骤共用 [`.github/actions/firmware`](.github/actions/firmware/action.yml)。开 PR 或合并到 master 时自动测试、编译并上传固件。

详细规则见 [CONTRIBUTING.md](CONTRIBUTING.md)。

## 文档

| 文档 | 内容 |
| --- | --- |
| [上手指南](docs/getting-started.md) | 装工具和驱动、第一次烧录、串口调试、常见问题 |
| [新手教程](docs/tutorial.md) | 用感应夜灯从零走一遍：想清楚需求、选料、生成项目、先写纯逻辑和单测、接硬件、仿真、提交 |
| [开发板速查](docs/boards.md) | 各开发板的电平、可用引脚、上电敏感引脚、烧录方式、仿真支持 |
| [接线与物料清单规范](docs/wiring-and-bom.md) | 接线表和 BOM 的写法，供电、电平、共地等常见电气问题 |
| [固件约定](docs/firmware-guide.md) | 目录结构、非阻塞主循环、中断、配置与密钥、日志、串口命令、单元测试 |
| [Velxio 仿真](docs/velxio.md) | 在浏览器里仿真、编写仿真测试、在 CI 里自动仿真 |
| [故障排查](docs/troubleshooting.md) | 按现象查：上传失败、反复重启、串口乱码、传感器读不到、电机异常、连不上 Wi-Fi、编译失败 |
| [贡献指南](CONTRIBUTING.md) | 新项目流程、提交信息、PR 检查清单 |

## 开发板预设

| 预设 | 开发板 | 电平 | WiFi | Velxio 仿真 |
| --- | --- | --- | --- | --- |
| `esp32` | ESP32 DevKit V1 | 3.3V | ✓ | ✓ |
| `esp32s3` | ESP32-S3-DevKitC-1 | 3.3V | ✓ | ✓ |
| `esp32c3` | ESP32-C3-DevKitM-1 | 3.3V | ✓ | ✓ |
| `uno` | Arduino Uno R3 | 5V | | ✓ |
| `nano` | Arduino Nano | 5V | | ✓ |
| `blackpill` | STM32F411CE Black Pill | 3.3V | | 仅网页版（付费） |
| `pico` | Raspberry Pi Pico | 3.3V | | ✓ |

新增开发板只需在 [`templates/boards.json`](templates/boards.json) 里加一项，CI 会自动用新预设生成项目并编译验证。

## 许可

[MIT](LICENSE)
