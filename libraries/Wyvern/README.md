# Wyvern 共享库

Wyvern 各项目共用的固件基础件：非阻塞定时与多任务调度、状态机与事件总线、中断队列、传感器滤波与统计、查表插值、PID、日志与串口命令行、可调参数表、JSON 输出、CRC 校验、掉电保存的设置、看门狗、I2C 总线恢复、温湿度 / 气压 / 光照 / 电流传感器驱动、露点和体感温度换算、模拟输入换算、两轮差速底盘、直流电机和步进电机驱动、继电器和水泵保护、蜂鸣器提示音、按键、矩阵键盘与旋钮、超声波、码盘、舵机、热敏电阻，以及 ESP32 无线升级。全部是头文件，不分配堆内存；纯逻辑部分在电脑上有单元测试和模糊测试，硬件部分支持 AVR、Arduino Uno R4、ESP32（Arduino 核心 2.x、3.x、4.x）、STM32、ESP8266、RP2040（arduino-pico 和 mbed 两种核心）和其他 Arduino mbed 板。

## 引用

**PlatformIO**（推荐）：在项目的 `platformio.ini` 里写

```ini
lib_deps =
    Wyvern=symlink://../../../libraries/Wyvern
```

路径相对 `platformio.ini` 所在目录；按 `projects/<项目>/firmware/` 的约定就是上面这样。用 `symlink://` 而不是复制，库改了项目立即生效。

`library.json` 把本库的依赖扫描设成 `chain+`，PlatformIO 会按 `#if` 判断该带哪个存储库（ESP32 用 Preferences，其他板用 EEPROM），不用在项目里另外设 `lib_ldf_mode`。默认的 `chain` 模式不看条件编译，在 Uno R4 Minima 上会把核心为 R4 WiFi 写的 Preferences 和 WiFiS3 一起拉进来编译，然后报错。

**Arduino IDE**：运行一次 `python tools/link_arduino_libs.py`，它把 `libraries/` 下的库链接进 Arduino 的库目录（Windows 用目录联接，不需要管理员权限）。之后在草图里：

```cpp
#include <Wyvern.h>
```

Arduino IDE 靠这一行找到本库，所以即使只用其中一部分，也先包含 `Wyvern.h`。

**网页仿真器**（Velxio、Wokwi 等）：工作区不分目录，把 `src/` 下的全部文件和草图放在一起即可。头文件都平铺在 `src/`、带 `wyvern_` 前缀，正是为了这种场合能原样复制，也不会和草图自己的 `config.h` 之类重名。

## 内容

| 头文件 | 内容 | 依赖 Arduino |
| --- | --- | --- |
| `wyvern_numeric.h` | `clamp`、`applyDeadzone`、`rampToward`、`mapRange`（结果限幅、不会除以 0）、`interpolate` 折线查表（传感器曲线、电池放电曲线） | 否 |
| `wyvern_timing.h` | `Every` 周期任务、`Lease` 指令有效期、`Debouncer` 消抖、`Blinker` 闪灯图案、`Uptime` 开机秒数（不怕 `millis()` 回绕）、`Backoff` 失败重试的指数退避（连 WiFi、MQTT） | 否 |
| `wyvern_filter.h` | `Ema` 滑动平均、`MedianFilter` 中值滤波、`Hysteresis` 迟滞比较、`RunningStats` 平均 / 最值 / 标准差（不存样本） | 否 |
| `wyvern_pid.h` | `Pid`：微分作用在测量值上，积分限幅防饱和 | 否 |
| `wyvern_text.h` | `LineReader` 按行读串口（定长缓冲，超长行整行丢弃并报告）、`splitWords` 把一行拆成词（不复制、忽略大小写比较）、`parseInts` 解析逗号分隔整数 | 否 |
| `wyvern_diff_drive.h` | `arcadeMix` / `tankMix` 摇杆混控、`blockForward` 障碍拦截、轮速斜坡 | 否 |
| `wyvern_drive_goal.h` | `DriveGoal`：码盘闭环走准距离、角度，带超时和堵转检测 | 否 |
| `wyvern_odometry.h` | `Pose` 里程计、脉冲与距离 / 角度换算、角度归一 | 否 |
| `wyvern_line_follow.h` | 三路红外循迹决策 | 否 |
| `wyvern_battery.h` | 分压换算、带回差的电量分级、锂电剩余电量估算 | 否 |
| `wyvern_thermistor.h` | NTC 热敏电阻：ADC 读数换算阻值，B 值或 Steinhart–Hart 公式换算温度，断线 / 短路返回 `NAN` | 否 |
| `wyvern_scheduler.h` | `Scheduler`：多个周期任务，可增删、暂停、改周期，记录最大延迟 | 否 |
| `wyvern_log.h` | `Logger` 分级日志（时间戳、单条定长缓冲，超长截断；Arduino 下格式串可写 `F("...")`，AVR、ESP8266 上不占 RAM）、`RateLimiter` 限频 | 否 |
| `wyvern_cli.h` | `CommandLine` 串口命令表（就地拆分参数）、`parseLongArg` / `parseFloatArg` 严格解析 | 否 |
| `wyvern_config.h` | `ConfigTable` 可调参数表：字段直接指向自己的配置结构体，按名字读写、检查范围和长度，一行接进串口命令（`set gain 2.5`），整表导出 JSON | 否 |
| `wyvern_crc.h` | 按用途命名的 CRC：`crc8Smbus`、`crc8Maxim`（1-Wire、DS18B20）、`crc8Sensirion`（SHT3x / SHT4x）、`crc16Modbus`、`crc16Ccitt`、`crc16Xmodem`、`crc32`；逐位计算不占查表空间，可分段计算 | 否 |
| `wyvern_json.h` | `JsonBuffer` 定长缓冲区拼 JSON（自动逗号、转义，溢出可检测，NaN 写 `null`）；`formatFixed` 不靠 printf 格式化小数，AVR 也能用 | 否 |
| `wyvern_queue.h` | `IsrQueue`：中断和主循环之间传数据的定长队列，不关中断，满了计数丢弃；多核芯片上也安全 | 否 |
| `wyvern_state.h` | `StateMachine`：状态机的进入时间、上一个状态、“刚进入”信号，状态本身用自己的枚举 | 否 |
| `wyvern_events.h` | `EventBus`：事件总线，定长订阅表；主循环里 `publish()` 立即分发，中断里 `post()` 排队、`dispatch()` 再分发 | 否 |
| `wyvern_weather.h` | `dewPointC` 露点、`absoluteHumidity` 绝对湿度、`heatIndexC` 体感温度（美国国家气象局酷热指数算法）、`altitudeM` / `seaLevelHpa` 按气压算海拔和海平面气压；输入无效时得 `NAN` | 否 |
| `wyvern_i2c.h` | `i2cWrite` / `i2cRead` / `i2cReadReg16` 等读写函数、`i2cScan` 扫描地址、`I2cSensor` 传感器驱动的公共流程（初始化、周期测量、等转换、失败重试、掉线重连，`startNow()` 不等周期立即测）；Arduino 下多出 `measureNow` 同步测一次（深度睡眠唤醒后测完就睡的程序用）和 `i2cRecoverBus`，让卡死的总线恢复（从机拉住 SDA 时打时钟、发 STOP） | 恢复总线的部分是 |
| `wyvern_humidity.h` | 温湿度传感器 `Sht4x`（SHT40 / 41 / 43 / 45）、`Sht3x`（SHT30 / 31 / 35）、`Aht20`（含 AHT21 / AHT25 / DHT20）：不阻塞，CRC 校验，三档精度 | 否（传 `Wire`） |
| `wyvern_bme280.h` | `Bme280` 温度、湿度、气压（开机读芯片 ID，BMP280 也能用）：强制模式、可调过采样，可以不测气压（省三分之一的测量时间），补偿按数据手册的整数算法、和 Bosch 官方驱动对照过；断电重启丢了配置会自动重写 | 否（传 `Wire`） |
| `wyvern_bh1750.h` | `Bh1750` 环境光照度：单次测量后自动掉电，三档分辨率，可调测量时间（暗处更灵敏或测直射阳光） | 否（传 `Wire`） |
| `wyvern_ina219.h` | `Ina219` 电流、电压、功率：按采样电阻阻值自己换算（不用芯片的校准寄存器），四档量程、可设平均次数，超量程有标志 | 否（传 `Wire`） |
| `wyvern_scd4x.h` | `Scd4x` 二氧化碳浓度、温度、湿度（SCD40 / SCD41）：周期、低功耗、单次（只有 SCD41）三种模式；初始化分步进行、不卡 `loop()`，先问数据好了没有再读，按传感器的节拍对齐；可传气压做补偿，可设海拔、温度补偿、关自动自校准 | 否（传 `Wire`） |
| `wyvern_ads1115.h` | `Ads1115` 16 位模数转换：4 路单端或 2 路差分，六档量程、八档采样率，每个周期把选中的输入轮流转换一次；初始化写配置后读回比对 | 否（传 `Wire`） |
| `wyvern_analog.h` | 读数换算毫伏；Arduino 下给出各平台 `analogRead()` 的默认满量程 `kAnalogMax`、参考电压，`readMilliVolts()` 多次采样取平均（ESP32 用核心带校准的读法） | 逻辑部分否 |
| `wyvern_button.h` | `ButtonLogic` 单击 / 双击 / 长按 / 连发；`Button` 读引脚 | 逻辑部分否 |
| `wyvern_keypad.h` | `KeyMatrixLogic` 矩阵键盘整帧消抖、按下 / 松开事件排队；`Keypad` 逐行扫描 3×4、4×4 薄膜键盘（非扫描行保持高阻，多键同按不短路），`getKey()` 取字符 | 逻辑部分否 |
| `wyvern_quadrature.h` | `QuadratureDecoder` 查表正交解码（抖动不计数）；`RotaryEncoder` 旋钮 / 电机编码器，中断或轮询 | 逻辑部分否 |
| `wyvern_stepper.h` | `StepPlanner` 梯形加减速、正好停在目标；`Stepper` 接 step/dir 驱动板或四线单极电机 | 逻辑部分否 |
| `wyvern_settings.h` | 设置记录编解码（魔数、版本号、CRC32）；`Settings` 掉电保存到 NVS（ESP32）或 EEPROM，内容没变不写 | 逻辑部分否 |
| `wyvern_relay.h` | `SwitchGuard` 开关量负载保护：最短开 / 关时间、最长连续开启（传感器失灵时的兜底）、急停；`Relay` 继电器输出，高 / 低电平触发都行，初始化时不误吸合 | 逻辑部分否 |
| `wyvern_tone.h` | `TonePlayer` 按时长推进音符序列（停顿、重复、循环、随时打断）；`Buzzer` 无源（`tone()`）或有源蜂鸣器，按键音、报警、开机曲都不阻塞 | 逻辑部分否 |
| `wyvern_modbus.h` | `ModbusRtu` Modbus RTU 组帧、逐字节收回复、CRC 和回显校验、超时；`ModbusMaster` 经 RS485 读写温湿度变送器、电能表、继电器板（功能码 01～06、16），不阻塞，自动控制 DE 脚和帧间隔 | 逻辑部分否 |
| `wyvern_pwm.h` | `PwmOut`：各平台统一的 PWM，可设频率和分辨率 | 是 |
| `wyvern_hbridge.h` | `HBridgeMotor`：TB6612 / L298N（PWM + 方向）和 DRV8833 / L9110S（双 PWM） | 是 |
| `wyvern_hcsr04.h` | `HcSr04`：中断方式非阻塞测距，引脚不支持中断时退回 `pulseIn` | 是 |
| `wyvern_pulse_counter.h` | `PulseCounter`：码盘、霍尔、流量计计数，可消抖 | 是 |
| `wyvern_servo.h` | `ServoOut`：50Hz 舵机输出（ESP32、STM32、ESP8266、RP2040、Arduino mbed） | 是 |
| `wyvern_watchdog.h` | `Watchdog`：硬件看门狗，各平台统一 `begin` / `feed`，可查上次是否看门狗复位 | 是 |

下面的头文件不在 `Wyvern.h` 里：它们定义了全局符号，整个程序只能有一个源文件包含，用到时在草图里另写一行 `#include`。

| 头文件 | 内容 | 依赖 Arduino |
| --- | --- | --- |
| `wyvern_ota.h` | ESP32 无线升级：设了口令才开，口令连错 5 次关端口（1 分钟起翻倍），设备空闲 3 秒才开端口，新固件稳定 30 秒才确认、之前重启自动回滚。`AuthBackoff`、`Gate` 是纯逻辑 | 逻辑部分否，升级部分只支持 ESP32 |

完整接口见 [API.md](API.md)（由 `python tools/gen_lib_api.py` 从头文件注释生成，CI 检查它和代码一致）。

时间一律由调用方传入（通常是 `millis()`），用无符号减法比较，`millis()` 回绕（约 49.7 天）不影响判断。

## 示例

`examples/` 下的草图在 Arduino IDE 的“文件 → 示例 → Wyvern”里也能找到：

- `NonBlockingBlink`：不用 `delay()` 的闪灯和按键消抖
- `SerialCommands`：串口文本指令
- `UltrasonicRanger`：非阻塞超声波 + 中值滤波
- `HysteresisSwitch`：模拟量阈值开关（浇花、温控），带水泵保护（最短开关时间、最长连续开启）
- `DiffDriveRobot`：两轮差速小车骨架，带断联停车和避障
- `KnobDimmer`：旋钮调光，单击 / 双击 / 长按，多任务调度和日志
- `StepperCommands`：串口命令控制步进电机（28BYJ-48 + ULN2003，或 A4988 / DRV8825）
- `NtcThermometer`：热敏电阻测温，迟滞控制风扇，传感器断线告警限频
- `PersistentConfig`：参数表 + 串口 `get` / `set` 命令修改设置，掉电保存
- `KeypadCode`：矩阵键盘密码锁，错 3 次锁定、输入超时清除（带按键音和提示音）
- `JsonTelemetry`：每秒从串口输出一行 JSON，电脑端直接解析
- `DoorMonitor`：门磁报警，中断把跳变放进队列，主循环消抖、用状态机计时
- `I2cScanner`：开机恢复 I2C 总线，每 5 秒列出总线上的设备地址
- `ModbusSensor`：经 RS485 每 2 秒读一次 Modbus 温湿度变送器（XY-MD02 一类），失败时打印原因
- `RoomClimate`：温湿度（BME280 / SHT4x / SHT3x / AHT20 开机自动识别）和光照，每 2 秒输出一行 JSON，含气压、露点、绝对湿度、体感温度
- `PowerMeter`：INA219 功率计，累计 mWh、mAh，每秒输出一行 JSON
- `AirQuality`：SCD40 / SCD41 测二氧化碳，接了 BME280 就用它的气压做补偿，超过 1000 ppm 亮灯提示通风，每 5 秒输出一行 JSON
- `PrecisionVoltmeter`：ADS1115 四路电压，每 0.5 秒输出一行 JSON，附带 Ain0 一段时间内的平均值和噪声

## 各平台说明

| 平台 | PWM 实现 | 备注 |
| --- | --- | --- |
| ESP32，核心 3.x、4.x | `ledcAttach`，通道由核心分配 | |
| ESP32，核心 2.x | `ledcSetup` / `ledcAttachPin`，本库只分配偶数通道 | 相邻通道共用定时器，只用偶数通道可保证不同频率互不干扰，最多 8 路；与 ESP32Servo 等库同用时用 `begin()` 的 `channel` 参数错开 |
| STM32（STM32duino） | `analogWriteFrequency` / `analogWriteResolution` | 频率和分辨率是全局设置，所有 PWM 脚共用 |
| ESP8266、RP2040（Earle Philhower 核心） | `analogWriteFreq` / `analogWriteRange` | 同上，全局设置 |
| Arduino mbed 核心（Pico、Nano RP2040 Connect、Nano 33 BLE、Portenta） | 每个引脚一个 `mbed::PwmOut` | 频率按引脚设置，互不影响；`Settings` 在这些核心上没有存储后端，`begin()` 返回 false |
| AVR、Arduino Uno R4（Renesas）、SAMD 等 | `analogWrite` | 频率由核心决定，固定 8 位；`ServoOut` 不可用，请用官方 Servo 库 |

### 看门狗

| 平台 | 实现 | 超时 | 能否关闭 | 查复位原因 |
| --- | --- | --- | --- | --- |
| AVR | `avr/wdt.h` | 15 ms 到 8 s 十档（标称值） | 能 | 不支持（引导程序清掉了） |
| ESP32 | 任务看门狗 TWDT，订阅调用 `begin()` 的任务 | 核心 2.x 按秒取整，3.x 起按毫秒；全局设置，超时会复位芯片 | `end()` 退订当前任务 | 支持 |
| ESP8266 | 核心自带的软件看门狗 | 固定约 3.2 秒 | 不能 | 支持 |
| STM32 | `IWatchdog` 库 | 最长约 26 到 32 秒 | 不能 | 支持 |
| RP2040（Earle Philhower 核心） | `rp2040.wdt_begin` | 最长约 8.3 秒（RP2350 约 16.7 秒） | 不能 | 支持 |
| Arduino mbed 核心 | `mbed::Watchdog` | 上限由芯片决定（RP2040 约 8.3 秒） | 取决于芯片 | 芯片支持时可以（Pico 可以） |
| Arduino Uno R4 | `WDT` 库 | 最长约 5.6 秒，只能设置一次 | 不能 | 不支持 |

老版 Nano 的引导程序不处理看门狗复位，复位后会反复重启；遇到这种情况把引导程序换成 Optiboot（Uno 和新版 Nano 自带）。

`HcSr04`、`PulseCounter`、`RotaryEncoder` 各自最多 4 个实例使用中断，`end()` 释放。Uno 只有 2、3 号脚支持外部中断，其他脚上的 `HcSr04` 会自动退回 `pulseIn`，`RotaryEncoder` 退回轮询（loop 里调用 `update()`）。

## 测试

```bash
cd libraries/Wyvern
pio test                 # 纯逻辑 + 硬件层（模拟 Arduino），7 种模拟平台各跑一遍
```

不装 PlatformIO 也能跑，CI 用的就是这种方式（开 ASan/UBSan 和 `-Werror`，`platformio.ini` 里的警告选项照样生效）：

```bash
python tools/native_test.py libraries/Wyvern --all-envs               # 7 种模拟平台
python tools/native_test.py libraries/Wyvern --all-envs --flag=-m32   # 32 位 long，和 ESP32、ARM 一致（需要 g++-multilib）
python tools/check_examples.py --cxx clang++                           # 全部示例在 7 种模拟平台上编译，警告当错误
```

模糊测试在 `fuzz/` 下（libFuzzer + ASan/UBSan，CI 自动发现）：`python tools/native_fuzz.py libraries/Wyvern --time 60`。解析器对照一份按文法逐字符写的参考实现；JSON 输出用严格的解析器读回；运动控制检查输出有限、在限幅内，步进规划无论中途怎么改指令最后都停在目标上；开关保护和一份按 64 位时间写的参考模型逐步对照；查表结果落在相邻两点之间；Modbus 回复的判定和取值对照另写的参考实现；乐曲播放对照按公式算出的时刻；I2C 传感器驱动在总线随机不应答、少回、回错数据时，接受的读数一定 CRC 正确、和另写的参考解码一致（BME280 对照数据手册的浮点版公式），且发命令后等够数据手册的转换时间才读。

硬件层的测试用 `test/mock/Arduino.h` 模拟引脚、PWM 和中断，同一份 `test_hw` 分别按 AVR、ESP32 2.x、ESP32 3.x、STM32、ESP8266、Arduino mbed、arduino-pico 编译运行，覆盖各平台的条件编译分支。真板交叉编译由 CI 完成：`ci/platformio.ini` 列出的每块开发板（Uno、Uno R4、ESP32 核心 2.x / 3.x / 4.x、STM32、ESP8266、Pico 的 mbed 和 arduino-pico 核心，平台都固定到确切版本）都会编译一遍全部示例，各示例的 RAM / Flash 占用写在运行摘要里。

## 版本

版本号写在三处，CI 检查它们一致：`library.properties`、`library.json`、`src/Wyvern.h` 里的 `WYVERN_VERSION`。改了公开接口就升版本号：不兼容的改动升主版本，新增功能升次版本。每个版本的变化记在 [CHANGELOG.md](CHANGELOG.md)。
