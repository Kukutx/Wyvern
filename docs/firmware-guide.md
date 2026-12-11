# 固件约定

所有项目共用的固件写法。新项目从模板生成时已经按这些约定搭好，照着往里填就行。

## 目录结构

```
firmware/
├── platformio.ini        # 开发板、依赖、编译参数；环境：<开发板>、sim、native
├── <草图名>/             # 源码目录，同时是 Arduino IDE 草图文件夹（名字和 .ino 相同）
│   ├── <草图名>.ino      # 主程序：setup()、loop()、和硬件打交道的代码
│   ├── config.h          # 所有可调参数
│   ├── secrets.example.h # 密钥模板（需要联网时）
│   └── *.h               # 纯逻辑模块，可单元测试
└── test/
    └── test_<模块>/test_main.cpp
```

PlatformIO 通过 `src_dir = <草图名>` 编译同一个目录，所以 PlatformIO 和 Arduino IDE 用的是同一份代码。

## 分层：纯逻辑和硬件分开

- **纯逻辑**（解析命令、换算、滤波、状态机、限幅）写在头文件里，只依赖 `<stdint.h>` 这类标准头，不 `#include <Arduino.h>`。这样能在电脑上做单元测试。
- **硬件相关**（`digitalWrite`、`Wire`、`WiFi`、传感器库）留在 `.ino` 或单独的驱动头文件里，尽量薄，只负责把读数交给纯逻辑、把结果写到引脚。
- 判断写在纯逻辑里，比如 “土壤湿度低于阈值且距上次浇水超过 30 分钟才浇水”，这样阈值、边界、溢出都能测到。

多个项目都会用到的代码（定时器、限幅、电机驱动等）放进仓库根目录的 `libraries/`，项目在 `platformio.ini` 里用 `lib_deps = 库名=symlink://../../../libraries/库名` 引用，不要在项目之间复制粘贴。

## 配置：`config.h` 是唯一来源

- 引脚、阈值、周期、开关全部用宏定义在 `config.h`，代码其他地方不出现魔法数字。
- 命名：引脚 `PIN_<用途>`，时间 `<名称>_MS`，功能开关 `ENABLE_<功能>`（0 或 1），每个宏后面写注释说明单位和什么时候改。
- 能在编译期检查的约束用 `static_assert`，如 `static_assert(MOISTURE_ON < MOISTURE_OFF, "开泵阈值要低于停泵阈值")`。
- 仿真和真板的差异集中在 `WYVERN_SIM` 一个开关上，由 `platformio.ini` 的 `sim` 环境设置，代码里用 `if (WYVERN_SIM)` 或 `#if WYVERN_SIM` 分支。

## 密钥：`secrets.h` 不进仓库

```cpp
// config.h
#if __has_include("secrets.h")
#include "secrets.h"
#endif
#ifndef WIFI_SSID
#define WIFI_SSID ""   // 没有 secrets.h 时照样能编译，只是不联网
#endif
```

- `secrets.h` 已在 `.gitignore` 里排除，仓库里只放 `secrets.example.h`，字段相同、值是示例。
- 没有 `secrets.h` 也必须能编译、能运行（退化为离线模式）。CI 会分别在有、无 `secrets.h` 两种情况下编译。
- `tools/wyvern.py check` 会拦截误提交的 `secrets.h`。

## 主循环不阻塞

`loop()` 里不用 `delay()` 等待，用 `millis()` 判断时间到了没有：

```cpp
static uint32_t lastReadMs = 0;
const uint32_t now = millis();
if (now - lastReadMs >= READ_PERIOD_MS) {   // 无符号减法，millis() 回绕后依然正确
  lastReadMs = now;
  readSensor();
}
```

- 比较时间一律写成 `now - last >= period`，不要写 `now >= last + period`，后者在 `millis()` 约 49.7 天回绕时出错。
- 需要多步的动作（浇水 3 秒、停 1 分钟、再测量）写成状态机，每次 `loop()` 只推进一步。
- 网络连接、传感器读取失败要能重试，不能卡死主循环。WiFi 重连用递增的间隔（模板里的 `net.h`）。

## 安全兜底在固件里

- **上电默认安全**：执行器（电机、水泵、继电器、加热）在 `setup()` 一开始就设为关闭；先 `digitalWrite` 关闭电平再 `pinMode(OUTPUT)`，避免上电瞬间误动作。
- **超时停机**：任何持续动作都有最长时间，收不到指令或超过时长自动停止，不依赖网络和上位机。
- **限次和限量**：比如每天最多浇水几次、电机最大占空比，写成 `config.h` 里的上限。
- **传感器失效要能识别**：读数超出物理范围、长时间不变、读取失败时进入安全状态并报告，不要拿着错误数据继续控制。

## 串口

- 波特率统一 115200。
- 启动完成打印一行 `READY`，仿真测试和自动化脚本以它为准。
- 至少支持 `help` 和 `status` 两个命令；`status` 输出一行 JSON，方便脚本解析。
- 日志带模块前缀，如 `[wifi] 已连接，IP 192.168.1.20`，便于过滤。
- AVR（Uno、Nano）只有 2KB RAM：字符串常量用 `F("...")`，不用 `String` 拼接。

## 单元测试

```bash
cd projects/<项目>/firmware
pio test -e native
```

- 每个纯逻辑头文件对应一个 `test/test_<模块>/test_main.cpp`，用 [Unity](https://github.com/ThrowTheSwitch/Unity) 断言。
- 重点测边界：阈值两侧、最大最小值、计时器回绕、错误输入、超长输入。
- 修 bug 时先写一个能复现它的测试。

## 依赖版本

`platformio.ini` 里的 `platform` 和 `lib_deps` 都固定大版本（如 `platformio/espressif32 @ ^9.0.0`、`adafruit/Adafruit BME280 Library @ ^2.3.0`），避免上游发布新大版本时项目突然编译不过。升级时改版本号、推送，让 CI 验证。新项目的开发板版本来自 [`templates/boards.json`](../templates/boards.json)。

截至 2026 年 12 月，`espressif32` 9.x 对应 ESP32 Arduino 核心 4.0（基于 ESP-IDF 6.1），网上不少教程还是 1.x、2.x 时代的写法（如 LEDC 的 `ledcSetup`），照搬前先确认 API 是否已变。

## 版本

`config.h` 里的 `FW_VERSION` 按 `主.次.修订` 递增：行为变化升次版本号，只修 bug 升修订号。`status` 命令会输出版本号，排查问题时先确认版本。

## 代码风格

- 要在 Uno、Nano 上跑的代码按 C++11 写：AVR 工具链默认用 `gnu++11` 编译，也没有 `<vector>`、`<string>` 这些标准库。只给 ESP32、STM32、RP2040 写的代码可以用更新的标准。单元测试在电脑上用 C++17。
- 优先 `constexpr`、`enum class`、`static` 函数和命名空间，少用全局可变变量。
- 注释写 “为什么”，不复述代码。
