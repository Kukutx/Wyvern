# 手机遥控智能小车（ESP32）

ESP32 自己开一个 WiFi 热点，手机连上后用浏览器打开 `http://192.168.4.1`，页面上的摇杆就是遥控器，不用装 App。小车用 TB6612FNG 驱动两个直流减速电机做差速转向，前面装一个 HC-SR04 超声波，离障碍物太近时禁止继续前进。

```
手机浏览器 ──WiFi 热点──▶ ESP32 ──PWM/方向──▶ TB6612FNG ──▶ 左右电机
   摇杆页面   WebSocket        │
                               └──Trig/Echo──▶ HC-SR04
```

## 功能

- 网页遥控：摇杆、双摇杆、坦克、按键四种操控方式，横竖屏都能用；速度档 20%~100%，转向灵敏度和精细控制可调；中英意三语、深浅色主题；也支持键盘和蓝牙手柄。详见 [web/README.md](web/README.md)。
- 低延迟：控制指令走 WebSocket，断线自动重连，期间改用 HTTP。
- 安全停车：500ms 收不到指令（手机锁屏、切后台、走出信号范围）自动停车；起步和换向有斜坡，减少电机冲击和电压骤降。
- 避障：前方小于 20cm 时禁止前进，后退和原地转向不受影响；网页上可开关，并实时显示距离。
- 串口调试：串口监视器里输入同样的指令也能控制，方便仿真和排错。
- AI 控制：接入家里 WiFi 后，可以在电脑上用自然语言指挥（“前进 50 厘米然后右转”“回到起点”“看看前面有什么”），模型可选云端 Claude 或本地 Ollama，见 [AI 控制](#ai-控制)。
- 建图导航和视觉：网关用超声波把房间画成地图，绕开障碍开到指定位置或记住的地点（“去厨房门口”“回起点”）；接了摄像头还能按颜色找东西并开过去。
- 无线升级：设置口令后，同一网络里不用插线就能更新固件，见 [无线升级](#无线升级可选)。
- 可选扩展：测速码盘（距离和角度闭环）、电池电压保护、舵机扫描、三路循迹、车载摄像头、离线语音遥控器，按需加装，见 [扩展模块](#扩展模块可选)。
- 所有引脚、热点名、速度上限都在 [`firmware/SmartCar/config.h`](firmware/SmartCar/config.h) 一个文件里改。

## 物料清单

| 物料 | 数量 | 说明 |
| --- | --- | --- |
| ESP32 DevKit V1（ESP-WROOM-32，30 或 38 针） | 1 | 主控 |
| TB6612FNG 电机驱动模块 | 1 | 也可用 L298N，见下文 |
| 2WD 小车底盘套件（亚克力底板 + 2 个 TT 减速电机 + 2 个轮子 + 万向轮） | 1 | 电机额定 3~6V |
| HC-SR04 超声波模块 | 1 | 可选；建议买 3.3V 兼容的 HC-SR04P，省掉分压电阻 |
| 18650 锂电池 | 2 | 串联约 7.4V，选带保护板的 |
| 2 节 18650 电池盒（带开关） | 1 | |
| DC-DC 降压模块（MP1584 或 LM2596） | 1 | 调到 5.0V 给 ESP32 供电 |
| 1kΩ、2kΩ 电阻 | 各 1 | 5V 版 HC-SR04 的 Echo 分压用；用 HC-SR04P 则不需要 |
| 杜邦线、面包板或洞洞板 | 若干 | |
| Micro-USB 数据线 | 1 | 烧录用，必须是能传数据的线 |

## 接线

### 电源

```
18650×2 (7.4V) ──开关──┬──▶ TB6612 VM
                       └──▶ 降压模块 IN ──(调到 5.0V)──▶ ESP32 VIN
                                                     └──▶ HC-SR04 VCC
ESP32 3V3 ──▶ TB6612 VCC（逻辑供电）
所有 GND 接在一起：电池负极、降压模块 GND、ESP32 GND、TB6612 GND、HC-SR04 GND
```

降压模块要先单独通电，用万用表把输出调到 5.0V，再接 ESP32。电压调错会直接烧板子。

### 信号

| ESP32 引脚 | 接到 | 作用 |
| --- | --- | --- |
| GPIO25 | TB6612 PWMA | 左轮速度 |
| GPIO26 | TB6612 AIN1 | 左轮方向 |
| GPIO27 | TB6612 AIN2 | 左轮方向 |
| GPIO13 | TB6612 PWMB | 右轮速度 |
| GPIO32 | TB6612 BIN1 | 右轮方向 |
| GPIO33 | TB6612 BIN2 | 右轮方向 |
| GPIO4 | TB6612 STBY | 驱动使能 |
| GPIO18 | HC-SR04 Trig | 触发 |
| GPIO19 | HC-SR04 Echo | 回波（5V 版需分压，见下） |
| GPIO2 | 板载 LED | 慢闪 = 等待遥控，常亮 = 已连接 |

TB6612 的 AO1/AO2 接左电机，BO1/BO2 接右电机。电机两根线不分正负，转向反了在 `config.h` 里把 `INVERT_LEFT` 或 `INVERT_RIGHT` 改成 1 即可，不用重新接线。

**HC-SR04 分压**：5V 版 HC-SR04 的 Echo 输出 5V，ESP32 引脚只耐 3.3V。接法是 Echo → 1kΩ → GPIO19，GPIO19 再经 2kΩ 接 GND，GPIO19 上得到约 3.3V。HC-SR04P 用 3.3V 供电时 Echo 可直连。

引脚避开了 ESP32 上电时会读取电平的 GPIO0、5、12、15，也避开了只能输入的 GPIO34~39。

### 改用 L298N

L298N 更常见，但自身压降约 2V，电机会慢一些。接法：ENA→GPIO25、IN1→GPIO26、IN2→GPIO27、ENB→GPIO13、IN3→GPIO32、IN4→GPIO33，拔掉 ENA/ENB 上的跳线帽；STBY 不用接。L298N 板载 5V 稳压只在输入不高于 12V 时可用，可以直接拿它的 5V 输出给 ESP32 VIN，省掉降压模块。代码不用改。

## 烧录

推荐 [PlatformIO](https://platformio.org/)（VS Code 插件）：

1. 用 VS Code 打开 `projects/smart-car/firmware` 文件夹。
2. 按需修改 `SmartCar/config.h`，至少把 `AP_PASSWORD` 改成你自己的（不少于 8 位）。
3. 点底部状态栏的 → 上传；或命令行 `pio run -e esp32dev -t upload`。
4. `pio device monitor` 打开串口，看到 `热点 Wyvern-Car 已开启` 即成功。

用 Arduino IDE 也可以：先在仓库根目录运行一次 `python tools/link_arduino_libs.py`，把仓库的共享库 `libraries/Wyvern` 链接到 Arduino 的库目录；再打开 `firmware/SmartCar/SmartCar.ino`，开发板选 “ESP32 Dev Module”，在库管理器里安装 Markus Sattler 的 **WebSockets** 库，然后上传。PlatformIO 会自动引用共享库，不需要这一步。

上传时如果一直卡在 `Connecting...`，按住板子上的 BOOT 键直到开始写入。

## 使用

1. 打开电池开关，板载蓝灯慢闪。
2. 手机连接 WiFi `Wyvern-Car`，密码是 `config.h` 里的 `AP_PASSWORD`。手机提示“此网络无法上网”时选择保持连接。
3. 浏览器打开 `http://192.168.4.1`，右上角显示绿色的“实时连接”后，拖动摇杆即可。右上角的设置里可以换操控方式、语言和主题。可以“添加到主屏幕”，下次一点就开。
4. 摇杆松手即停；切到其他 App 或锁屏也会立即停车。

在电脑浏览器打开同一地址时，可以用方向键或 WASD 控制（空格停车），也可以接手柄。

### 接入家里 WiFi（可选）

复制 `firmware/SmartCar/secrets.example.h` 为 `secrets.h`（不会进仓库），填入家里 WiFi 名和密码后重新烧录。小车会在保留热点的同时接入家庭网络，同一网络里的手机和电脑可以直接打开 `http://wyvern-car.local`（Windows 若解析不了 `.local`，用串口打印的 IP）。AI 控制需要这一步。

### 无线升级（可选）

第一次用 USB 烧录前，在 `secrets.h` 里设置 `OTA_PASSWORD`（至少 8 位）。之后只要电脑和小车在同一网络里（家里 WiFi，或者电脑直接连小车热点），就可以不插线更新：

```bash
cd firmware
export WYVERN_OTA_PASSWORD=你的口令        # Windows PowerShell：$env:WYVERN_OTA_PASSWORD="你的口令"
pio run -e esp32dev-ota -t upload          # 找不到 wyvern-car.local 时加 --upload-port 小车的IP（连热点时是 192.168.4.1）
```

Arduino IDE 里“工具 → 端口”会多出一个网络端口 `wyvern-car`，选它上传，按提示输入口令。

升级一开始小车就停车并关掉电机驱动，写完自动重启；中途断开或失败时恢复原状，继续运行旧固件。
为了安全，小车只在停稳 3 秒后才接受升级（车在跑时上传会提示找不到设备）；口令连续输错 5 次会暂停无线升级 1 分钟，再错时间翻倍。
新固件要稳定运行 30 秒才算确认，这之前崩溃或重启，下次上电会自动回到旧固件。
口令只用于挑战应答式校验，不会明文发出去，但固件本身是不加密传输的，只在自己信任的网络里用。
`OTA_PASSWORD` 留空就不开启，`config.h` 里把 `ENABLE_OTA` 设为 0 可以连代码一起去掉。车载摄像头的无线升级见 [camera/](camera/README.md#无线升级)。

## AI 控制

电脑上运行 [AI 网关](ai-bridge/)，打字或说话下指令，由大模型拆成具体动作发给小车：

```bash
cd ai-bridge && pip install -e ".[all]"
wyvern-ai chat --car sim                          # 先用内置模拟器试，不需要硬件
wyvern-ai web --car http://wyvern-car.local       # 连真车，浏览器打开 http://localhost:8765
```

模型默认用云端 Claude，加 `--provider ollama` 改用本地模型。网关启动时读取小车的 `/api/info`，装了哪些模块就给模型哪些工具：
有码盘时“前进 50 厘米”由固件闭环完成，装了舵机能先扫描再绕行，接了摄像头能看图回答。为什么这样设计、安全如何保证，见 [docs/ai.md](docs/ai.md)。
网页界面除了对话，还能直接在地图上画路线让车走、一键回到记住的地点、用方向键手动驾驶、看摄像头实时画面。

## 调参

| 参数（`config.h`） | 默认 | 什么时候改 |
| --- | --- | --- |
| `MAX_DUTY` | 200 | 车太快或电机发烫时调小；电池电压低于 6V 时可调到 255 |
| `MIN_DUTY` | 60 | 摇杆推一点点电机只响不转时调大 |
| `RAMP_STEP` | 12 | 起步太肉调大；起步时 ESP32 重启（电压骤降）调小 |
| `OBSTACLE_CM` | 20 | 车速快、刹不住时调大 |
| `INVERT_LEFT/RIGHT` | 0 | 推前进时某个轮子反转 |
| `JOY_DEADZONE` | 8 | 摇杆在中间时车还会微动 |

## 扩展模块（可选）

每个模块在 `config.h` 里有一个开关，默认都关；不装也不影响基本功能。全部打开的编译环境是 `pio run -e esp32dev-full`。

| 模块 | 开关 | 接线 | 带来什么 |
| --- | --- | --- | --- |
| 测速码盘 ×2（HC-020K 等，20 槽码盘） | `ENABLE_ENCODERS` | 左 GPIO34、右 GPIO35（模块输出 5V 时分压） | `/api/move`、`/api/turn` 闭环，误差几个百分点；里程计 `/api/status` 的 `odo` |
| 电池电压检测 | `ENABLE_BATTERY` | 电池正极 → 100kΩ → GPIO36 → 47kΩ → GND | 低电量提示，低于 6.4V 拒绝行驶，保护 18650 |
| SG90 舵机云台（超声波装在上面） | `ENABLE_SERVO` | 信号 GPIO17，电源接 5V | `/api/scan` 左右扫描测距，AI 用来找空旷方向 |
| 三路循迹模块（TCRT5000） | `ENABLE_LINE` | 左 GPIO21、中 GPIO22、右 GPIO23 | `/api/line` 沿黑线行驶 |
| 车载摄像头（ESP32-CAM） | 独立板子 | 只接 5V 和 GND | AI 的 `look` 工具，手机看实时画面，见 [camera/](camera/) |
| 离线语音遥控器（ESP32-S3 + INMP441） | 独立板子 | 见 [voice/](voice/) | 说“你好小智，前进”直接控车，不用电脑和网络（另有英文版） |

码盘的轮径、轮距（`WHEEL_DIAMETER_MM`、`TRACK_WIDTH_MM`）按实物量一下填进 `config.h`，转角才准。
`/api/info` 会告诉调用方当前固件开了哪些模块和各项限值。

## 常见问题

- **一推摇杆 ESP32 就重启**：电机启动电流把电压拉低了。确认电池电量足，ESP32 和电机共地，降压模块输出稳定；也可以调小 `RAMP_STEP`。
- **连上热点但页面打不开**：确认地址是 `http://` 不是 `https://`；部分手机会自动切回移动数据，先关掉移动数据再试。
- **右上角显示“HTTP · 多少 ms”**：WebSocket（81 端口）没连上，已自动降级为 HTTP，能用但延迟稍高，页面会在后台继续尝试重连。一般是浏览器或网络拦截了 81 端口。
- **距离一直显示 `--`**：超声波没接或 Echo 没有信号，检查供电和分压电阻。避障在没有读数时不会拦截。
- **`wyvern-car.local` 打不开**：确认 `secrets.h` 里的 WiFi 名和密码正确（串口会打印是否接入成功），电脑和小车在同一网络；部分路由器的访客网络会隔离设备。

## 先仿真再上板

没有实物时可以先在 [Velxio](https://velxio.dev/) 里跑同一份固件，验证电机方向逻辑、避障和网页控制，步骤见 [docs/velxio-sim.md](docs/velxio-sim.md)。

## 目录

```
smart-car/
├── README.md
├── ROADMAP.md
├── docs/
│   ├── ai.md                # AI 方案与安全设计
│   └── velxio-sim.md        # Velxio 仿真步骤
├── ai-bridge/               # 电脑端 AI 网关（Python）
├── web/                     # 遥控页和 AI 网关页的源码、构建脚本、假固件、浏览器测试
├── camera/                  # 车载摄像头固件（ESP32-CAM）
├── voice/                   # 离线语音遥控器：zh-idf/ 中文（ESP-IDF）、WyvernVoice/ 英文（Arduino）
└── firmware/
    ├── platformio.ini       # esp32dev（真板）、esp32dev-full（全部模块）、esp32dev-sim（仿真）、native（单元测试）
    ├── SmartCar/            # 固件源码，也是 Arduino IDE 草图目录
    │   ├── SmartCar.ino     # 主程序：WiFi、HTTP、WebSocket、/api/*、控制循环
    │   ├── config.h         # 所有可调参数
    │   ├── config_check.h   # 编译期检查 config.h（引脚冲突、只能输入的引脚、阈值颠倒）
    │   ├── secrets.example.h  # 家里 WiFi、API 口令模板（复制为 secrets.h）
    │   ├── protocol.h       # 指令和参数的严格解析
    │   ├── net_guard.h      # 访问控制：热点放行、家庭网络要口令、输错锁定
    │   ├── motor_guard.h    # 控制周期看门狗
    │   └── web_page.h       # 手机遥控页面（由 web/build.py 生成，不要手改）
    └── test/                # 本机单元测试：pio test -e native

电机、测距、码盘、舵机这些驱动，以及摇杆混控、闭环走距离、里程计、电池分级、循迹决策，
都来自仓库的共享库 [libraries/Wyvern](../../libraries/Wyvern/)，测试也在那里。
```

## 路线图

已完成和后续计划见 [ROADMAP.md](ROADMAP.md)。
