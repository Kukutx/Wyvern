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

### 交给别人用的设备：网页配网

`secrets.h` 适合自己开发。设备要交给不会编译固件的人时，让他们用手机填 Wi-Fi，做法参考 env-node（[`provision.h`](../projects/env-node/firmware/EnvNode/provision.h)、[`config_store.h`](../projects/env-node/firmware/EnvNode/config_store.h)、[`web.h`](../projects/env-node/firmware/EnvNode/web.h)）：

- `secrets.h` 里的值是出厂默认，网页保存的设置存在 NVS（`Preferences`）里，优先于它；串口命令能清除网页设置、恢复默认。
- 没有可用的 Wi-Fi 时开热点和强制门户（`DNSServer` 把所有域名解析到自己），手机连上后自动弹出设置页。
- 改设置的接口要防别的网页代发请求：检查 `Host` 是设备自己的地址（防 DNS 重绑定），要求自定义请求头（浏览器跨站请求不能随意加头，防 CSRF）；只允许从热点修改，或者局域网里先通过 Digest 登录。
- 读设置时不返回密码，只返回“已设置”标志；密码留空表示保留原值。
- 表单解析和校验写成纯函数，配单元测试和模糊测试：长度、可打印字符、URL 编码不完整等坏输入都要拒绝，并且出错时不改动已有设置。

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
- 也不要存一个绝对的截止时间点，再用有符号差值 `(int32_t)(now - deadline) >= 0` 判断到没到：它只在 24.8 天内有效。如果条件可能很久都不满足（比如土一直是湿的），过了 24.8 天“早就到了”会被当成“还没到”，设备要再等几周才动作。状态机里的计时改成累加经过的毫秒，见 plant-waterer 的 [`controller.h`](../projects/plant-waterer/firmware/PlantWaterer/controller.h)。
- 运行时间不要直接用 `millis() / 1000`，它 49.7 天归零一次。用共享库的 `wyvern::Uptime`（wyvern_timing.h）按整秒累加，ESP32 也可以用 64 位的 `esp_timer_get_time()`。
- 需要多步的动作（浇水 3 秒、停 1 分钟、再测量）写成状态机，每次 `loop()` 只推进一步。
- 网络连接、传感器读取失败要能重试，不能卡死主循环。WiFi 重连用递增的间隔（模板里的 `net.h`）。
- I2C 传感器优先用共享库的驱动：BME280 / BMP280、SHT4x、SHT3x、AHT20、BH1750、INA219、SCD40 / SCD41、ADS1115（`wyvern_bme280.h`、`wyvern_humidity.h` 等）。它们发出测量命令后不等待，转换完成才去读，带校验、掉线自己恢复，`ok()` 直接告诉你读数还能不能信。唤醒后测一次就睡的程序用 `wyvern::measureNow(sensor, Wire)` 同步测一次（env-node、ble-beacon、lora-link 就是这样用的）。Adafruit 的 BME280、SHT4x、SHT31、AHTX0 驱动则在读取时用 `delay()` 等转换完成。库里没有的传感器，继承 `wyvern::I2cSensor` 写驱动，只需实现初始化、发命令、读结果三步（见 `wyvern_i2c.h`）。

## 中断

- 中断函数只做最少的事：置标志、计数、记时间，真正的处理放到 `loop()` 里。不在中断里打印串口、读写闪存或等待。
- 中断和 `loop()` 共用的变量加 `volatile`。`loop()` 里“读出再清零”这类多步操作要关中断做完，见 fan-controller 的 `takeTachPulses()`；在 8 位的 AVR 上，读一个超过一字节的变量也算多步。
- ESP32 的中断函数加 `IRAM_ATTR`，并且写在头文件里，不要写在 `.ino` 里：构建工具会给 `.ino` 里的函数自动加原型，原型和定义上的 `IRAM_ATTR` 各自展开成不同的段名，编译器警告并忽略其中一个。见 lora-link 的 [`radio_irq.h`](../projects/lora-link/firmware/LoraLink/radio_irq.h)。

## 安全兜底在固件里

- **上电默认安全**：执行器（电机、水泵、继电器、加热）在 `setup()` 一开始就设为关闭；先 `digitalWrite` 关闭电平再 `pinMode(OUTPUT)`，避免上电瞬间误动作。
- **超时停机**：任何持续动作都有最长时间，收不到指令或超过时长自动停止，不依赖网络和上位机。
- **限次和限量**：比如每天最多浇水几次、电机最大占空比，写成 `config.h` 里的上限。
- **传感器失效要能识别**：读数超出物理范围、长时间不变、读取失败时进入安全状态并报告，不要拿着错误数据继续控制。

## 电池供电和深度睡眠

ESP32 深度睡眠时只有 RTC 部分通电，醒来相当于重新上电：`setup()` 从头运行，全局变量回到初始值。做法参考 ble-beacon（[`BleBeacon.ino`](../projects/ble-beacon/firmware/BleBeacon/BleBeacon.ino)、[`beacon.h`](../projects/ble-beacon/firmware/BleBeacon/beacon.h)）：

- 要跨睡眠保留的数据放进 `RTC_DATA_ATTR` 变量，类型必须是没有构造函数的普通结构体（可以用 `static_assert(std::is_trivial<T>::value)` 检查）。带默认值的成员会让它每次醒来被重新初始化，数据就丢了。冷启动时 RTC 内存是 0，用一个 magic 字段判断内容是否有效。
- 用 `esp_reset_reason() == ESP_RST_DEEPSLEEP` 区分定时唤醒和冷启动：定时唤醒时只做必要的事（测量、发送）然后马上睡；冷启动时可以留一个调试窗口，开串口、接受命令。
- 醒着的时间决定一大半耗电：不开串口日志、不等不必要的 `delay()`、传感器用单次测量模式（如 BME280 的强制模式）。
- 续航主要看睡眠电流。开发板上的 USB 转串口芯片、电源灯、稳压芯片往往比芯片本身耗电多得多，长期用电池前用万用表的 µA 档实测。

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

### 模糊测试

解析串口或网络输入的代码、状态机，除了单元测试再写模糊测试，让 libFuzzer 自动构造输入去找越界、溢出和逻辑漏洞：

- 固件目录下的 `fuzz/fuzz_<名字>.cpp` 是一个目标，实现 `extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)`；种子输入放在 `fuzz/corpus/<名字>/`，和代码一起提交。头文件目录与 native 单测相同。
- 目标里用断言写不变量，比如：解析结果不受大小写影响、设置失败时参数原样不动、缺水时水泵一定关着、该浇水时一定会浇。内存越界和未定义行为由 AddressSanitizer / UndefinedBehaviorSanitizer 负责。
- 发现的问题先补一个能复现它的种子或单元测试，再修。
- 新项目模板自带 `fuzz/fuzz_app.cpp`；更完整的例子见 env-node 的 [`fuzz_serial.cpp`](../projects/env-node/firmware/fuzz/fuzz_serial.cpp) 和 plant-waterer 的 [`fuzz_controller.cpp`](../projects/plant-waterer/firmware/fuzz/fuzz_controller.cpp)。

```bash
python tools/native_fuzz.py                                              # 发现所有目标，各跑 30 秒
python tools/native_fuzz.py --jobs 4                                     # 同时跑 4 个目标
python tools/native_fuzz.py projects/<项目>/firmware -k <名字> --time 300   # 只跑一个，跑久一点
```

需要带 compiler-rt 的 clang：Ubuntu 上 `apt install clang libclang-rt-18-dev`；macOS 自带的 Apple clang 不含 libFuzzer，要用 Homebrew 的 llvm。CI 的模糊测试工作流会自动发现这些目标。

## 依赖版本

- `platform` 固定到确切版本（如 `platformio/espressif32 @ 9.0.0`），所有项目用同一个版本。平台版本一变，Arduino 核心可能跟着变，核心升级曾经悄悄改变过 OTA 口令校验这类行为；版本一致，共享库在各项目里的表现也一致。
- `lib_deps` 固定大版本（如 `jgromes/RadioLib @ ^8.0.0`），避免上游发布新大版本时项目突然编译不过。
- 升级时在一个 PR 里同时改 [`templates/boards.json`](../templates/boards.json) 和各项目的 `platformio.ini`，推送后让 CI 验证。

截至 2026 年 12 月，`espressif32` 9.x 对应 ESP32 Arduino 核心 4.0（基于 ESP-IDF 6.1），网上不少教程还是 1.x、2.x 时代的写法（如 LEDC 的 `ledcSetup`），照搬前先确认 API 是否已变。

## 版本

`config.h` 里的 `FW_VERSION` 按 `主.次.修订` 递增：行为变化升次版本号，只修 bug 升修订号。`status` 命令会输出版本号，排查问题时先确认版本。

## 代码风格

- 要在 Uno、Nano 上跑的代码按 C++11 写：AVR 工具链默认用 `gnu++11` 编译，也没有 `<vector>`、`<string>` 这些标准库。只给 ESP32、STM32、RP2040 写的代码可以用更新的标准。单元测试在电脑上用 C++17。
- 优先 `constexpr`、`enum class`、`static` 函数和命名空间，少用全局可变变量。
- 注释写 “为什么”，不复述代码。
