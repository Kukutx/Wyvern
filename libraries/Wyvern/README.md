# Wyvern 共享库

Wyvern 各项目共用的固件基础件：非阻塞定时、传感器滤波、PID、串口指令、两轮差速底盘、直流电机驱动、超声波、码盘、舵机。全部是头文件，不分配堆内存；纯逻辑部分在电脑上有单元测试，硬件部分支持 AVR、ESP32（Arduino 核心 2.x 和 3.x）、STM32、ESP8266、RP2040。

## 引用

**PlatformIO**（推荐）：在项目的 `platformio.ini` 里写

```ini
lib_deps =
    Wyvern=symlink://../../../libraries/Wyvern
```

路径相对 `platformio.ini` 所在目录；按 `projects/<项目>/firmware/` 的约定就是上面这样。用 `symlink://` 而不是复制，库改了项目立即生效。

**Arduino IDE**：运行一次 `python tools/link_arduino_libs.py`，它把 `libraries/` 下的库链接进 Arduino 的库目录（Windows 用目录联接，不需要管理员权限）。之后在草图里：

```cpp
#include <Wyvern.h>
```

Arduino IDE 靠这一行找到本库，所以即使只用其中一部分，也先包含 `Wyvern.h`。

**网页仿真器**（Velxio、Wokwi 等）：工作区不分目录，把 `src/` 下的全部文件和草图放在一起即可。头文件都平铺在 `src/`、带 `wyvern_` 前缀，正是为了这种场合能原样复制，也不会和草图自己的 `config.h` 之类重名。

## 内容

| 头文件 | 内容 | 依赖 Arduino |
| --- | --- | --- |
| `wyvern_numeric.h` | `clamp`、`applyDeadzone`、`rampToward`、`mapRange`（结果限幅、不会除以 0） | 否 |
| `wyvern_timing.h` | `Every` 周期任务、`Lease` 指令有效期、`Debouncer` 消抖、`Blinker` 闪灯图案 | 否 |
| `wyvern_filter.h` | `Ema` 滑动平均、`MedianFilter` 中值滤波、`Hysteresis` 迟滞比较 | 否 |
| `wyvern_pid.h` | `Pid`：微分作用在测量值上，积分限幅防饱和 | 否 |
| `wyvern_text.h` | `LineReader` 按行读串口（定长缓冲）、`parseInts` 解析逗号分隔整数 | 否 |
| `wyvern_diff_drive.h` | `arcadeMix` / `tankMix` 摇杆混控、`blockForward` 障碍拦截、轮速斜坡 | 否 |
| `wyvern_drive_goal.h` | `DriveGoal`：码盘闭环走准距离、角度，带超时和堵转检测 | 否 |
| `wyvern_odometry.h` | `Pose` 里程计、脉冲与距离 / 角度换算、角度归一 | 否 |
| `wyvern_line_follow.h` | 三路红外循迹决策 | 否 |
| `wyvern_battery.h` | 分压换算、带回差的电量分级、锂电剩余电量估算 | 否 |
| `wyvern_pwm.h` | `PwmOut`：各平台统一的 PWM，可设频率和分辨率 | 是 |
| `wyvern_hbridge.h` | `HBridgeMotor`：TB6612 / L298N（PWM + 方向）和 DRV8833 / L9110S（双 PWM） | 是 |
| `wyvern_hcsr04.h` | `HcSr04`：中断方式非阻塞测距，引脚不支持中断时退回 `pulseIn` | 是 |
| `wyvern_pulse_counter.h` | `PulseCounter`：码盘、霍尔、流量计计数，可消抖 | 是 |
| `wyvern_servo.h` | `ServoOut`：50Hz 舵机输出（ESP32、STM32、ESP8266、RP2040） | 是 |

时间一律由调用方传入（通常是 `millis()`），用无符号减法比较，`millis()` 回绕（约 49.7 天）不影响判断。

## 示例

`examples/` 下的草图在 Arduino IDE 的“文件 → 示例 → Wyvern”里也能找到：

- `NonBlockingBlink`：不用 `delay()` 的闪灯和按键消抖
- `SerialCommands`：串口文本指令
- `UltrasonicRanger`：非阻塞超声波 + 中值滤波
- `HysteresisSwitch`：模拟量阈值开关（浇花、温控）
- `DiffDriveRobot`：两轮差速小车骨架，带断联停车和避障

## 各平台说明

| 平台 | PWM 实现 | 备注 |
| --- | --- | --- |
| ESP32，核心 3.x | `ledcAttach`，通道由核心分配 | |
| ESP32，核心 2.x | `ledcSetup` / `ledcAttachPin`，本库只分配偶数通道 | 相邻通道共用定时器，只用偶数通道可保证不同频率互不干扰，最多 8 路；与 ESP32Servo 等库同用时用 `begin()` 的 `channel` 参数错开 |
| STM32（STM32duino） | `analogWriteFrequency` / `analogWriteResolution` | 频率和分辨率是全局设置，所有 PWM 脚共用 |
| ESP8266、RP2040（Earle Philhower 核心） | `analogWriteFreq` / `analogWriteRange` | 同上，全局设置 |
| AVR、SAMD、mbed 等 | `analogWrite` | 频率由核心决定，固定 8 位；`ServoOut` 不可用，请用官方 Servo 库 |

`HcSr04` 和 `PulseCounter` 各自最多 4 个实例使用中断；Uno 只有 2、3 号脚支持外部中断，其他脚上的 `HcSr04` 会自动退回 `pulseIn`。

## 测试

```bash
cd libraries/Wyvern
pio test                 # 纯逻辑 + 硬件层（模拟 Arduino），5 种模拟平台各跑一遍
```

硬件层的测试用 `test/mock/Arduino.h` 模拟引脚、PWM 和中断，同一份 `test_hw` 分别按通用、ESP32 2.x、ESP32 3.x、STM32、ESP8266 编译运行，覆盖各平台的条件编译分支。真板交叉编译由 CI 完成：`ci/platformio.ini` 列出的每块开发板都会编译一遍全部示例。

## 版本

版本号写在三处，CI 检查它们一致：`library.properties`、`library.json`、`src/Wyvern.h` 里的 `WYVERN_VERSION`。改了公开接口就升版本号：不兼容的改动升主版本，新增功能升次版本。
