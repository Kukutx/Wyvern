# plant-waterer：自动浇花控制器

一块 Arduino Uno、一个电容式土壤湿度传感器和一个 5V 小水泵：土干了就分几次少量浇水，浇到设定的湿度为止。出门几天不用找人浇花。

不联网，所有判断都在板子上完成。阈值和浇水时长可以在串口里改，存在 EEPROM 里，断电不丢。

| 项目 | 内容 |
| --- | --- |
| 开发板 | Arduino Uno R3（ATmega328P） |
| 逻辑电平 | 5V |
| 状态 | 固件完成，单元测试和 CI 编译通过，待真板验证 |

## 功能

- **分次浇水**：湿度低于开始阈值（默认 35%）时开泵 5 秒，停 60 秒等水渗开，再看湿度；没到目标（默认 55%）就再浇，一轮最多 5 次。分次少浇，水来得及渗到传感器，不容易浇过头。
- **间隔保护**：一轮结束后 30 分钟内不再自动浇水。
- **每日上限**：每 24 小时自动开泵累计不超过 120 秒，管子脱落时也不会把水箱抽干、把地板泡了。
- **浇了没用就锁住**：一轮浇完湿度几乎没升（水泵坏了、管子脱落、传感器拔出了土），水泵锁定，屏幕和串口提示检查，长按按键解除。
- **缺水保护（可选）**：装浮球开关后，水箱没水立即停泵，加水后自动恢复。
- **传感器故障检测**：读数贴着 0 或满量程、或离校准范围太远，判为故障并停泵。
- **按键**：短按手动浇一次，浇水时短按停止；长按 2 秒解除锁定。
- **LCD1602（可选）**：显示湿度、阈值、当前阶段和剩余时间。
- **串口命令行**：查看状态（JSON）、改参数、校准传感器。
- 可以在 Velxio 里免费仿真：电位器当湿度传感器，LED 当水泵；CI 每次都会把自动测试场景完整跑一遍。

## 物料清单

<!-- bom:start -->
<!-- 本表由 hardware/bom.csv 生成，改表请改 CSV 后运行 python tools/wyvern.py check --fix -->

| 编号 | 物料 | 规格 | 数量 | 说明 |
| --- | --- | --- | --- | --- |
| U1 | Arduino Uno R3 | ATmega328P，原装或兼容板都可以 | 1 | 主控 |
| U2 | 电容式土壤湿度传感器 | v1.2 或 v2.0，模拟输出 | 1 | 测土壤湿度；不要用两根裸金属探针的电阻式，几周就会腐蚀 |
| U3 | LCD1602 I2C 显示屏（可选） | 带 PCF8574 转接板，地址 0x27 或 0x3F | 1 | 显示湿度和状态；不装就在 config.h 里关掉 |
| K1 | 单路继电器模块 | 5V 线圈，带光耦，高电平或低电平触发都可以 | 1 | 开关水泵；也可以换成 IRLZ44N 等逻辑电平 MOSFET |
| M1 | 5V 小型潜水泵 | 3~5V 直流，带软管 | 1 |  |
| D1 | 二极管 1N4007 或 1N5819 | 并在水泵两端，负极（有白圈的一端）接水泵正极 | 1 | 吸收水泵断电时的反向电压，保护继电器触点 |
| S1 | 轻触按键 | 6×6 mm | 1 | 手动浇水、停止、解除锁定 |
| S2 | 浮球开关（可选） | 水位正常时闭合、缺水时断开（多数浮球翻过来装就能切换） | 1 | 水箱缺水保护 |
|  | 5V 电源 | 2A 以上 USB 电源或 DC 适配器 | 1 | 水泵启动电流大，不要只靠电脑 USB 供电 |
|  | 杜邦线与面包板 | 公对母、公对公若干 | 1 |  |
|  | USB 数据线 | A 口转 B 口 | 1 | 烧录和串口调试 |
|  | 水箱与软管 | 任意干净容器 | 1 |  |
<!-- bom:end -->

## 接线

| Uno | 接到 |
| --- | --- |
| A0 | 湿度传感器 AOUT |
| D7 | 继电器 IN（继电器触点串在水泵电源里） |
| D2 | 按键，另一端接 GND |
| D3 | 浮球开关，另一端接 GND（可选） |
| A4 / A5 | LCD SDA / SCL |

电源、二极管、MOSFET 替代方案和传感器怎么插，见 [docs/wiring.md](docs/wiring.md)。

## 烧录

1. 用 VS Code（装好 PlatformIO 插件）打开 `projects/plant-waterer/firmware` 文件夹。
2. 按实际接线修改 `PlantWaterer/config.h`：低电平触发的继电器把 `PUMP_ACTIVE_LOW` 改成 1；装了浮球开关把 `USE_TANK_SWITCH` 改成 1；没有 LCD 把 `USE_LCD` 改成 0；LCD 地址是 0x3F 的改 `LCD_ADDRESS`。
3. 运行 `pio run -t upload` 上传。
4. `pio device monitor` 打开串口，看到 `READY` 即启动成功，输入 `help` 查看命令。

也可以用 Arduino IDE 打开 `firmware/PlantWaterer/PlantWaterer.ino`，开发板选 Arduino Uno，在库管理器里装 LiquidCrystal I2C，再在仓库根目录运行一次 `python tools/link_arduino_libs.py`，把共享库 Wyvern 链接进 Arduino 的库目录。

## 第一次使用

1. **校准**（每个传感器都不一样，这一步不能省）：
   - 传感器擦干放在空气里，串口输入 `cal dry`；
   - 插进一杯水里（不超过板子上的白线），输入 `cal wet`。
2. 把传感器插进花盆，等一两分钟，输入 `status` 看 `moisture`。刚浇透水的土一般在 60%~80%，干到该浇的土在 20%~35%。
3. 按植物调阈值，例如多肉 `set start 15`、`set target 30`；喜湿的绿萝 `set start 40`、`set target 65`。
4. 先在旁边看一轮：短按按键手动浇一次，确认水管出水正常、没有漏到花盆外面。

## 状态与提示

| LCD 第 2 行 | 板载 L 灯 | 含义 |
| --- | --- | --- |
| `Idle   today 10s` | 每 2 秒短闪 | 待机，今天自动浇了 10 秒 |
| `Pump 2/5      4s` | 常亮 | 第 2 次开泵，还剩 4 秒 |
| `Soak 2/5     55s` | 每 2 秒短闪 | 停泵等水渗开，55 秒后看湿度 |
| `Pause        25m` | 每 2 秒短闪 | 一轮结束，25 分钟内不自动浇 |
| `Daily limit hit` | 每 2 秒短闪 | 今天的自动浇水用量已满，手动浇水仍可用 |
| `Tank empty!` | 快闪 | 水箱缺水 |
| `Sensor error` | 快闪 | 湿度读数不合理，检查接线或重新校准 |
| `No moisture rise` | 快闪 | 浇了一整轮湿度几乎没变，水泵已锁定，检查后长按按键 |

第 1 行是当前湿度和“开始-目标”阈值，例如 `Soil  42%  35-55`。

## 串口命令

波特率 115200。

| 命令 | 作用 |
| --- | --- |
| `help` | 显示帮助 |
| `status` | 当前状态，一行 JSON |
| `water` | 手动浇一次 |
| `stop` | 停止当前这一轮 |
| `clear` | 解除锁定 |
| `set <参数> <值>` | 改参数并保存，见下表 |
| `cal dry` / `cal wet` | 校准：记录干燥 / 湿润时的原始读数 |
| `defaults` | 恢复出厂参数 |

`status` 输出示例：

```json
{"fw":"0.1.0","uptime_s":3600,"moisture":42,"raw":411,"phase":"idle","pump":false,"pulse_no":0,"remaining_s":0,"tank":true,"today_s":10,"daily_limit":false,"start":35,"target":55,"pulse":5,"soak":60,"pulses":5,"cooldown":30,"daily":120,"dry":520,"wet":260}
```

`phase` 可能是 `idle`、`watering`、`soaking`、`pause`、`tank_empty`、`sensor_fault`、`locked`。

## 参数

用 `set <参数> <值>` 修改，立即生效并存入 EEPROM。出厂值在 [`firmware/PlantWaterer/config.h`](firmware/PlantWaterer/config.h)。

| 参数 | 出厂值 | 范围 | 含义 |
| --- | --- | --- | --- |
| `start` | 35 | 1~95 | 湿度低于它（%）开始一轮浇水 |
| `target` | 55 | 大于 `start`，≤100 | 浇到它（%）为止 |
| `pulse` | 5 | 1~60 | 每次开泵秒数。常见 5V 小水泵 5 秒大约出 100 ml，扬程和管长都有影响，先手动浇一次量一下 |
| `soak` | 60 | 5~3600 | 每次开泵后等多少秒再看湿度。土越密、花盆越大，设得越长 |
| `pulses` | 5 | 1~20 | 一轮最多开泵几次 |
| `cooldown` | 30 | 0~1440 | 一轮结束后多少分钟内不再自动浇 |
| `daily` | 120 | ≥`pulse`，≤3600 | 每 24 小时自动开泵累计上限（秒） |
| `dry` / `wet` | 520 / 260 | 0~1023，相差至少 50 | 校准值，一般用 `cal` 命令设置 |

引脚、是否装了 LCD 和浮球开关、继电器触发电平这些和接线有关的设置只在 `config.h` 里改。

## 测试

```bash
cd firmware
pio test -e native     # 纯逻辑单元测试：状态机、参数校验、按键、命令解析、LCD 排版，不需要开发板
```

`firmware/fuzz/` 里有两个模糊测试：串口命令改参数（任何输入都不能把参数改成不合法的组合），以及浇水状态机（随机的时间、湿度、水箱、按键和参数变化下，缺水或锁定时水泵一定关着、单次开泵不超过上限、该浇的时候一定会浇，包括连续运行几个月之后）。运行方法见 [固件约定](../../docs/firmware-guide.md#模糊测试)。

开 PR 或合并到 master 后，GitHub Actions 会跑单元测试，编译真板固件和仿真固件，再用本地仿真把 `sim/scenario.yaml` 完整跑一遍，配置在 [`.github/workflows/plant-waterer.yml`](../../.github/workflows/plant-waterer.yml)。

## 仿真

[`sim/`](sim/) 里是 Velxio 仿真工程。Uno 在浏览器里仿真，免费版就能用：

```bash
python tools/wyvern.py sim-pack plant-waterer   # 在仓库根目录运行，生成 zip
```

打开 [velxio.dev](https://velxio.dev/)，导入生成的 zip 后点运行。电路里电位器代替湿度传感器（数值越大越湿），蓝色 LED 代替水泵，另外接了按键和 LCD。仿真版把开泵改成 2 秒、渗透 5 秒、间隔 1 分钟，方便观察。把电位器调到三分之一左右，几秒后 LED 就会亮。

`sim/scenario.yaml` 是自动测试：先让土变干，确认 D7 输出高电平，再让土变湿，确认一轮正常结束；然后模拟短按按键和串口 `stop`。它不需要 Velxio 账号，本机也能跑：

```bash
python tools/wyvern.py sim plant-waterer   # 在仓库根目录运行：编译仿真固件，再跑场景
```

详见 [docs/velxio.md](../../docs/velxio.md)。

## 常见问题

- **湿度一直是 0% 或 100%**：没校准，或者校准时传感器没放对。重新 `cal dry`、`cal wet`。
- **湿度几乎不随浇水变化**：部分 v1.2 仿制品用错了芯片（NE555 代替 TLC555）或少焊了电阻，输出基本不变。用万用表量 AOUT，在空气里和水里应该相差 1V 以上；不行就换一个。
- **一开泵 Uno 就重启**：水泵和 Uno 共用了供电不足的电源，或者没有接二极管。按 [docs/wiring.md](docs/wiring.md) 的电源部分接。
- **继电器一直吸合或从不动作**：模块的触发电平和 `PUMP_ACTIVE_LOW` 不一致。
- **LCD 亮但没有字**：调转接板上的蓝色电位器（对比度）；还不行就把 `LCD_ADDRESS` 改成 0x3F 试试。
- **锁定后长按没反应**：长按要按满 2 秒；也可以在串口输入 `clear`。

## 目录

```
plant-waterer/
├── README.md
├── ROADMAP.md
├── docs/wiring.md             # 接线、电源、传感器安装
├── hardware/bom.csv           # 物料清单（README 里的表由它生成）
├── sim/                       # Velxio 仿真工程
└── firmware/
    ├── platformio.ini
    ├── PlantWaterer/          # 固件源码，也是 Arduino IDE 草图目录
    │   ├── PlantWaterer.ino   # 主程序：读传感器、按键、串口、LCD、水泵输出
    │   ├── config.h           # 引脚和出厂参数
    │   ├── controller.h       # 浇水状态机（纯逻辑）
    │   ├── settings.h         # 参数、校验、EEPROM 格式（纯逻辑）
    │   ├── soil.h             # 读数换算与平滑（纯逻辑）
    │   ├── console.h          # 串口命令解析（纯逻辑）
    │   └── display.h          # LCD 排版（纯逻辑）
    ├── test/                  # pio test -e native
    └── fuzz/                  # 模糊测试（libFuzzer）
```

按键消抖与长按、浮球开关消抖、按行读串口、运行时间和 EEPROM 记录的 CRC 来自仓库共享库 [libraries/Wyvern](../../libraries/Wyvern/)，`platformio.ini` 里已引用。
