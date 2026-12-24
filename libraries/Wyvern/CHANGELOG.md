# 更新记录

版本号规则见 README 的“版本”一节。

## 0.3.0（2026-12-11）

新增
- `wyvern_ota.h`：ESP32 无线升级，原来是智能小车固件和摄像头固件各一份相同的 `ota.h`，现在两者都用库里这一份，单测和模糊测试也一起搬进库。口令连错 5 次关端口（1 分钟起翻倍，最长 1 小时），设备空闲 3 秒才开端口，新固件稳定 30 秒才确认、之前重启自动回滚。它覆盖了核心的弱符号 `verifyRollbackLater()`，所以不放进 `Wyvern.h`，整个程序只能有一个源文件包含。
- `wyvern_relay.h`：`SwitchGuard` 继电器、水泵、加热器这类开关量负载的保护（最短开启、最短关闭、最长连续开启后强制休息、`forceOff` 急停、`holdOff` 上电延时），`Relay` 继电器输出（高 / 低电平触发，初始化时先写“关”的电平再切输出）。示例 `HysteresisSwitch` 改用它们。
- `wyvern_crc.h`：按用途命名的 CRC-8（SMBus、1-Wire / DS18B20、Sensirion SHT3x / SHT4x）、CRC-16（Modbus RTU、CCITT-FALSE、XMODEM）和 CRC-32，可分段计算。`crc32` 从 wyvern_settings.h 挪到这里，用法不变。
- `wyvern_tone.h`：`TonePlayer` 不阻塞地按时长推进音符（停顿、重复、循环、打断），`Buzzer` 无源或有源蜂鸣器；ESP32 核心 2.x 上给 `tone()` 另分一个 LEDC 通道，不和 `PwmOut` 冲突。示例 `KeypadCode` 加了按键音和开锁、报错、锁定的提示音。
- `wyvern_modbus.h`：Modbus RTU 主站。`ModbusRtu` 组帧、逐字节收回复、校验 CRC 和回显、超时（纯逻辑）；`ModbusMaster` 接任何 `Stream`（硬件或软件串口），自动控制 RS485 模块的 DE 脚、守 3.5 个字符的帧间隔，发送后不阻塞。支持功能码 01～06、16 和广播写。新示例 `ModbusSensor` 读 RS485 温湿度变送器。
- I2C 传感器驱动：`wyvern_humidity.h`（`Sht4x`、`Sht3x`、`Aht20`）、`wyvern_bme280.h`（`Bme280`，也认 BMP280；补偿按数据手册的整数算法，本地和 Bosch 官方 BME280_SensorAPI 对照 130 万组，温度最多差 0.02 °C、气压 0.08 Pa，差别来自官方驱动把移位改成了除法）、`wyvern_bh1750.h`（`Bh1750`）、`wyvern_ina219.h`（`Ina219`）、`wyvern_scd4x.h`（`Scd4x`，SCD40 / SCD41 二氧化碳；初始化分步进行，按传感器自己的节拍对齐读取，时钟差 ±3% 时十分钟内一个读数都不漏）、`wyvern_ads1115.h`（`Ads1115` 16 位模数转换，每个周期轮流转换选中的输入）。全部不阻塞：发测量命令后 `loop()` 照常运行，等够数据手册的转换时间才读；读数带 CRC 校验（Sensirion、AHT20），连续失败 3 次后重新初始化，传感器拔掉再插上、断电重启都能自己恢复；`ok()`、`errors()` 可直接放进状态报告。驱动是模板，传 `Wire` 或任何同样接口的对象，在电脑上用模拟总线测试和模糊测试。新示例 `RoomClimate`、`PowerMeter`、`AirQuality`、`PrecisionVoltmeter`。
- `wyvern_i2c.h`：`i2cProbe`、`i2cWrite`、`i2cRead`、`i2cReadReg16`、`i2cWriteReg16` 读写函数，`I2cSensor` 传感器驱动的公共流程（自己写驱动时继承它，只实现初始化、发命令、读结果三步；初始化可以分几步、每步之间等待，忙等待的间隔和次数可以按设备改，按自己节拍出数据的传感器可以让周期从拿到数据时算起）；`startNow()` 不等周期立即测，Arduino 下 `measureNow(sensor, Wire)` 阻塞测一次，给深度睡眠唤醒后测完就睡的程序用。初始化、计时、重试的状态机放在非模板类里，程序用几种传感器也只编译出一份（Uno 上用三种传感器的 RoomClimate 小 1.3 KB）。`Bme280::setPressureEnabled(false)` 不测气压。`i2cScan` 不再依赖 Arduino。
- `wyvern_weather.h`：露点、绝对湿度、体感温度（酷热指数）、按气压算海拔和海平面气压，输入无效时得 NaN。
- `interpolate()`（wyvern_numeric.h）：按折线查表，把非线性读数换算成物理量。
- `Uptime`（wyvern_timing.h）：开机秒数，按整秒累加，`millis()` 回绕后不归零。原来项目模板和五个示范项目各有一份。
- `Backoff`（wyvern_timing.h）：失败重试的指数退避，连 WiFi、MQTT 时用。原来项目模板的 `net.h` 和 env-node 各写一份。
- `splitWords()` 和 `Word`（wyvern_text.h）：把一行按空白拆成词，指向原串不复制，`Word::is()` 忽略大小写比较；词数超出时返回上限加一，调用方可以回“参数太多”。原来项目模板和五个示范项目各写一遍。
- `LineReader::push()` 返回 `LineResult`（`None`、`Line`、`TooLong`），超长的行在结束时报一次，固件可以回一句“太长”；`feed()` 不变。
- `Debouncer::reset()`、`ButtonLogic::reset()`：开机时把当前电平当作稳定状态，上电时已经按着的键不报按下、单击、长按和连发。
- `Watchdog::causedLastReset()` 支持 RP2040（arduino-pico 核心），用 pico-sdk 的 `watchdog_enable_caused_reboot()`，软件重启不算。

改进
- `formatFixed()`、`JsonWriter::value()`、`JsonWriter::field()` 加了只接受 `float` 的重载，结果和传 `double` 相同；原来传 `float` 时调用处有隐式的 float → double 提升，开了 `-Wdouble-promotion`（单精度 FPU 的芯片上常用来抓意外的双精度运算）就报警告。整数带小数位数的写法不受影响。

修正
- `liIonPercent()` 改用 `interpolate()` 查表；电压是 NaN（比如 ADC 读数异常）时返回 0，原来会返回 100。

测试与 CI
- 模拟层新增 arduino-pico 核心（`MOCK_ARCH_RP2040`，环境 `native_rp2040`）：`PwmOut`、`Settings`、`Watchdog` 在这个核心上的分支第一次有单测。
- `tools/check_examples.py`：全部示例在 7 种模拟平台上用 gcc 和 clang 编译（`-Wconversion -Werror`），CI 的 libraries 工作流每次都跑，几秒钟出结果。顺带修好 3 个示例在 clang 下的警告。
- 模拟层的 AVR 平台补上 `bit()`、`round()`、`constrain()` 等 AVR 核心定义成宏的名字，库里和示例里用了这些名字的函数在电脑上就会编译失败（Modbus 的取位函数因此叫 `bitAt()`）；新增 `Stream`、`Serial1`、`Serial2` 和 `SoftwareSerial.h`。
- 模糊测试新增 I2C 传感器驱动（总线应答、回复、调用时机任意，接受的读数和另写的参考解码对照）、Modbus 回复判定（请求参数、回复字节任意，结果和取值与另写的参考实现逐字节对照）、`SwitchGuard`（和按 64 位时间写的参考模型逐步对照，起点任意以覆盖 `millis()` 回绕）和 `interpolate`（结果落在相邻两点之间）。
- 示例真板编译的平台都固定到确切版本，并加上 ESP32 核心 2.0.17（`esp32dev_core2`）。PlatformIO 官方的 espressif32 平台升到 9.0.0 后 `esp32dev` 实际编的是核心 4.x，库里给 2.x 写的分支（LEDC 通道分配、IDF 4 看门狗）已经没有编译覆盖；`esp32dev_core3` 从浮动的 pioarduino 改成官方 8.0.0（核心 3.3）。
- 示例的真板编译加上 Pico 的 arduino-pico 核心（`pico_earle`，平台固定到和项目模板相同的提交）。之前 CI 只编译 Pico 的 mbed 核心，项目模板默认的 arduino-pico 核心上的代码从没编译过。

工具
- `tools/gen_lib_api.py`：模块表里分组名含“单独包含”的头文件不要求、也不允许被 `Wyvern.h` 包含，接口文档里注明要单独 `#include`；嵌套命名空间（如 `wyvern::ota`）里的声明前面注明所在命名空间。
- `tools/gen_lib_api.py`：头文件说明里 `// - ` 开头的列表原来不认，11 个模块的 API.md 里列表被拼成一段、续行被当成代码块；现在认这种写法，续行接在列表项后面，缩进更深的列表项渲染成子项。

## 0.2.0（2026-12-11）

新增
- `wyvern_button.h`：`ButtonLogic` 单击 / 双击 / 长按 / 连发，`Button` 读引脚。
- `wyvern_quadrature.h`：`QuadratureDecoder` 查表正交解码，`RotaryEncoder` 中断或轮询计数。
- `wyvern_stepper.h`：`StepPlanner` 梯形加减速规划，`Stepper` 支持 step/dir 驱动板和四线单极电机。
- `wyvern_thermistor.h`：NTC 阻值和温度换算（B 值、Steinhart–Hart）。
- `wyvern_log.h`：`Logger` 分级日志、`RateLimiter` 限频。Arduino 下格式串可以写 `F("...")`，AVR、ESP8266 上留在闪存里；示例改用后在 Uno 上每个省 66~150 字节 RAM。
- `wyvern_cli.h`：`CommandLine` 串口命令表、`parseLongArg` / `parseFloatArg`。
- `wyvern_scheduler.h`：`Scheduler` 多个周期任务。
- `wyvern_keypad.h`：`KeyMatrixLogic` 矩阵键盘消抖和按键事件，`Keypad` 逐行扫描（非扫描行保持高阻），`getKey()` 按键位表取字符。
- `wyvern_config.h`：`ConfigTable` 可调参数表，整数、小数、开关、文本四种字段，写入前检查格式和范围，失败不改原值；`command()` 直接当串口 `get` / `set` 命令的处理函数，`toJson()` 整表导出。
- `wyvern_settings.h`：`crc32`、设置记录编解码，`Settings` 掉电保存（ESP32 用 NVS；AVR、ESP8266、STM32、RP2040 用 EEPROM 库）。
- `wyvern_json.h`：`JsonWriter` / `JsonBuffer` 在定长缓冲区里拼 JSON（接受 Arduino `String`），`formatFixed` 不用 printf 格式化小数。
- `wyvern_queue.h`：`IsrQueue` 中断和主循环之间传数据的定长队列（单生产者单消费者，不关中断，多核芯片上也安全）。
- `wyvern_state.h`：`StateMachine` 状态机的进入时间、上一个状态和“刚进入”信号。
- `wyvern_events.h`：`EventBus` 事件总线，定长订阅表；可在中断里排队、主循环里分发，订阅者里可以嵌套发布、退订自己。
- `RunningStats`（wyvern_filter.h）：读数的个数、平均、最小、最大、标准差，不保存样本；`JsonTelemetry` 示例用它输出每秒的平均和波动。
- `wyvern_analog.h`：各平台 `analogRead()` 的默认满量程和参考电压（`kAnalogMax`、`kAnalogRefMilliVolts`），`readMilliVolts()` 取平均并换算毫伏，ESP32 上用核心带校准的 `analogReadMilliVolts()`。示例不再各自按平台定义 ADC 满量程。
- `wyvern_watchdog.h`：`Watchdog` 跨平台硬件看门狗（AVR、ESP32 核心 2.x / 3.x、ESP8266、STM32、RP2040、Arduino mbed、Uno R4），`causedLastReset()` 查上次是否看门狗复位。
- `wyvern_i2c.h`：`i2cRecoverBus()` 按 I2C 规范恢复被从机拉住 SDA 的总线（主控在读的中途复位后常见），`i2cScan()` 扫描设备地址。
- `Settings` 支持 Arduino Uno R4（Renesas 核心的 EEPROM 库）；示例在 CI 里加上 Uno R4 Minima 交叉编译。
- `PwmOut`、`ServoOut` 支持 Arduino mbed 核心（Pico、Nano RP2040 Connect、Nano 33 BLE、Portenta）：每个引脚单独设频率。
- `HcSr04::end()`：解除中断、释放中断槽位；`HcSr04::setTemperature()` 按气温校正声速（0°C 时不校正会多读约 3.5%）。
- `LineReader::line()` 增加可写版本，可直接交给 `CommandLine::dispatch` 就地拆分。
- 示例 `KnobDimmer`、`StepperCommands`、`NtcThermometer`、`PersistentConfig`、`JsonTelemetry`、`DoorMonitor`、`I2cScanner`、`KeypadCode`。
- `API.md`：从头文件注释生成的接口文档。
- 本机单测加 `-Wdouble-promotion`：ESP32、Cortex-M4F 的 FPU 只有单精度，float 被隐式提升成 double 会走软件浮点。
- CI 的单测在 6 种模拟平台上都开 ASan/UBSan、用 clang 再编一遍，并加一轮 `-m32`（32 位 long，和 ESP32、ARM、RP2040 一致）；`tools/native_test.py` 新增 `--all-envs`、`--flag`，并把 `platformio.ini` 里的 `-W` 警告选项一起带上，`-Wdouble-promotion` 从此在 `-Werror` 下生效。
- 模糊测试 `fuzz/fuzz_text.cpp`（解析、命令行、按行读、设置记录、JSON 输出）、`fuzz/fuzz_motion.cpp`（步进规划、PID、滤波、混控、闭环、解码、按键），CI 自动发现。

修复
- `mapRange`：32 位 long 的板子上大区间（如 0..4095 → 0..1000000）中间结果溢出；现在任何 32 位输入都不会溢出。
- `parseInts`：`strtol` 会跳过 `\v`、`\f` 等空白，分隔符是空格时连续两个空格也被接受；现在只把空格、制表符当填充，空字段一律失败。
- `parseLongArg` / `parseFloatArg`：开头是换行等空白时会被接受；`parseFloatArg` 接受十六进制和溢出成 inf 的值。现在按文法先检查，各平台结果一致。
- `DriveGoal`：超时判断改用无符号经过时间，超过 2^31 ms 的超时不再立刻判超时。闭环纠偏先限幅再乘，脉冲差很大时不会溢出（结果不变）。
- `QuadratureDecoder::errors()` 计满后停在 65535，不回绕。
- `ticksForDistance` / `ticksForSpin`：输入极大、无穷时 float 转 long 越界（未定义行为），现在取 32 位上限；NaN 返回 0。
- `StepPlanner`：`setMaxSpeed` 限制在 0.001~1000000 步/秒，避免步距放不进 32 位；加速度极小时 `stop()` 的刹车距离取上限。
- PlatformIO：`library.json` 设 `libLDFMode: chain+`。默认的 `chain` 模式不判断 `#if`，会把 `wyvern_settings.h` 里只给 ESP32 用的 `<Preferences.h>` 也当成依赖；Uno R4 Minima 上因此编译了核心自带、只适用于 R4 WiFi 的 Preferences 和 WiFiS3，报 `D24` 未定义。

## 0.1.0（2026-12-11）

首个版本：数值工具、定时、滤波、PID、按行读串口、两轮差速混控、码盘闭环、里程计、循迹、电池，
以及 PwmOut、HBridgeMotor、HcSr04、PulseCounter、ServoOut 硬件封装。smart-car 固件改用本库。
