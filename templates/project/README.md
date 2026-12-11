# {{title}}

<!-- {{todo}}：用一两句话说清楚这个设备做什么、解决什么问题。 -->

| 项目 | 内容 |
| --- | --- |
| 开发板 | {{board_label}}（{{mcu}}） |
| 逻辑电平 | {{logic_voltage}} |
| 状态 | 开发中 |

## 功能

- {{todo}}：列出用户能感知到的功能，每条一句话。
- 串口命令行：`help`、`status`、`led on|off|auto`，状态以一行 JSON 输出，方便脚本读取。
{{#wifi}}
- 可选联网：填好 `secrets.h` 后自动连接 WiFi，掉线自动重连。
{{/wifi}}

## 物料清单

<!-- bom:start -->
<!-- bom:end -->

## 接线

见 [docs/wiring.md](docs/wiring.md)。

## 烧录

1. 用 VS Code（装好 PlatformIO 插件）打开 `projects/{{name}}/firmware` 文件夹。
{{#wifi}}
2. 需要联网时，复制 `{{sketch}}/secrets.example.h` 为 `secrets.h` 并填写 WiFi 名和密码。这个文件不会进仓库。
{{/wifi}}
{{^wifi}}
2. 按需修改 `{{sketch}}/config.h` 里的引脚和参数。
{{/wifi}}
3. 点状态栏的 → 上传，或在终端运行 `pio run -t upload`。上传方式：{{upload}}。
4. `pio device monitor` 打开串口，看到 `READY` 即启动成功，输入 `help` 查看命令。

也可以用 Arduino IDE 打开 `firmware/{{sketch}}/{{sketch}}.ino`，开发板选 {{board_label}}。
{{#libs}}
固件用到仓库里的共享库 {{lib_list}}，Arduino IDE 要先把它们链接进库目录：在仓库根目录运行一次 `python tools/link_arduino_libs.py`（PlatformIO 不需要）。
{{/libs}}

## 使用

{{todo}}：写给使用者看的操作步骤。

## 串口命令

| 命令 | 作用 |
| --- | --- |
| `help` | 显示帮助 |
| `status` | 打印状态，一行 JSON |
| `led on` / `led off` / `led auto` | LED 常亮 / 常灭 / 心跳闪烁 |

## 调参

所有参数都在 [`firmware/{{sketch}}/config.h`](firmware/{{sketch}}/config.h)。

| 参数 | 默认 | 什么时候改 |
| --- | --- | --- |
| `PIN_STATUS_LED` | {{led_pin}} | LED 接在别的引脚上 |
| `HEARTBEAT_PERIOD_MS` | 1000 | 想让心跳灯闪得快一点或慢一点 |
| `STATUS_PERIOD_MS` | 0 | 想定时自动打印状态 |

## 测试

```bash
cd firmware
pio test -e native     # 纯逻辑单元测试，在电脑上运行，不需要开发板
```

`firmware/fuzz/` 里是模糊测试，用随机输入检查串口解析等纯逻辑，运行方法见 [固件约定](../../docs/firmware-guide.md#模糊测试)。

开 PR 或合并到 master 后，GitHub Actions 会自动跑单元测试并编译固件，配置在 [`.github/workflows/{{name}}.yml`](../../.github/workflows/{{name}}.yml)。
{{#sim}}

## 仿真

[`sim/`](sim/) 里是 Velxio 仿真工程：电路在 `diagram.json`，自动化测试步骤在 `scenario.yaml`。

```bash
cd firmware && pio run -e sim    # 编译仿真固件
cd ../sim && velxio-cli lint .   # 检查工程，免费
```

{{#local_sim}}
CI 每次都会用免费的本地仿真把 `scenario.yaml` 完整跑一遍，不需要 Velxio 账号。本机运行（在仓库根目录）：

```bash
python tools/wyvern.py sim {{name}}   # 编译仿真固件，再跑场景；需要 Node.js 20 或更新
```

{{/local_sim}}
在网页上手动仿真、以及 CI 里自动仿真的做法，见 [docs/velxio.md](../../docs/velxio.md)。
{{/sim}}

## 常见问题

- **串口没有输出**：确认波特率是 115200；换一根能传数据的 USB 线。
{{#serial_wait}}
- **开机信息看不到**：这块板子的串口走原生 USB，固件开机最多等 2 秒；串口监视器打开晚了就会错过，按一下复位键即可。
{{/serial_wait}}
- {{todo}}：把调试中遇到的问题和解决办法记在这里。

## 目录

```
{{name}}/
├── README.md
├── ROADMAP.md
├── docs/wiring.md             # 接线
├── hardware/bom.csv           # 物料清单（README 里的表由它生成）
{{#sim}}
├── sim/                       # Velxio 仿真工程
{{/sim}}
└── firmware/
    ├── platformio.ini
    ├── {{sketch}}/               # 固件源码，也是 Arduino IDE 草图目录
    │   ├── {{sketch}}.ino        # 主程序
    │   ├── config.h           # 所有可调参数
{{#wifi}}
    │   ├── secrets.example.h  # WiFi 密码模板（复制为 secrets.h）
    │   ├── net.h              # WiFi 连接与重连
{{/wifi}}
    │   └── app.h              # 纯逻辑，可单元测试
    └── test/                  # pio test -e native
```
