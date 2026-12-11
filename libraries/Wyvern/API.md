# Wyvern 0.3.0 接口文档

<!-- 本文件由 tools/gen_lib_api.py 从 src/ 的头文件注释生成，请改头文件后重新生成，不要手改。 -->

所有内容在命名空间 `wyvern::` 里。草图里 `#include <Wyvern.h>` 即可全部使用（模块表里“单独包含”的头文件除外）；单元测试可以只包含单个头文件。

## 目录

**纯逻辑（不依赖 Arduino，可在电脑上测试）**

- [wyvern_numeric.h](#wyvern_numerich)：clamp、死区、斜坡、区间映射、interpolate 折线查表
- [wyvern_timing.h](#wyvern_timingh)：Every 周期、Lease 有效期、Debouncer 消抖、Blinker 闪灯、Uptime 开机秒数、Backoff 退避
- [wyvern_filter.h](#wyvern_filterh)：Ema 滑动平均、MedianFilter 中值滤波、Hysteresis 迟滞比较、RunningStats 统计
- [wyvern_pid.h](#wyvern_pidh)：Pid 控制器
- [wyvern_text.h](#wyvern_texth)：LineReader 按行读串口、splitWords 拆词、parseInts 解析逗号分隔整数
- [wyvern_diff_drive.h](#wyvern_diff_driveh)：两轮差速：摇杆混控、障碍拦截、斜坡
- [wyvern_drive_goal.h](#wyvern_drive_goalh)：DriveGoal：码盘闭环走准距离 / 角度
- [wyvern_odometry.h](#wyvern_odometryh)：Pose 里程计、脉冲与距离 / 角度换算
- [wyvern_line_follow.h](#wyvern_line_followh)：三路红外循迹决策
- [wyvern_battery.h](#wyvern_batteryh)：分压换算、电量分级、锂电剩余电量
- [wyvern_thermistor.h](#wyvern_thermistorh)：NTC 热敏电阻：ADC 读数换算阻值、B 值 / Steinhart-Hart 换算温度
- [wyvern_log.h](#wyvern_logh)：Logger 分级日志（带时间戳、可截断）、RateLimiter 限频
- [wyvern_cli.h](#wyvern_clih)：CommandLine 串口命令表、参数严格解析
- [wyvern_crc.h](#wyvern_crch)：CRC-8（SMBus、1-Wire、Sensirion）、CRC-16（Modbus、CCITT、XMODEM）、CRC-32
- [wyvern_config.h](#wyvern_configh)：ConfigTable 可调参数表：按名字查改、范围检查、串口 get/set、导出 JSON
- [wyvern_scheduler.h](#wyvern_schedulerh)：Scheduler 多个周期任务（可增删、暂停、改周期）
- [wyvern_json.h](#wyvern_jsonh)：JsonWriter / JsonBuffer 定长缓冲区拼 JSON、formatFixed 不靠 printf 格式化小数
- [wyvern_queue.h](#wyvern_queueh)：IsrQueue 中断与主循环之间传数据的定长队列（不关中断）
- [wyvern_state.h](#wyvern_stateh)：StateMachine 状态机计时、“刚进入”信号
- [wyvern_events.h](#wyvern_eventsh)：EventBus 事件总线：定长订阅表，主循环里立即分发或从中断排队
- [wyvern_weather.h](#wyvern_weatherh)：露点、绝对湿度、体感温度（酷热指数）、按气压算海拔和海平面气压

**I2C 传感器驱动（模板，传 Wire 或任何同样接口的对象；不阻塞、带校验、掉线自己恢复，可在电脑上测试）**

- [wyvern_i2c.h](#wyvern_i2ch)：读写寄存器、i2cScan 扫描地址、I2cSensor 驱动公共流程 → i2cRecoverBus 总线恢复
- [wyvern_humidity.h](#wyvern_humidityh)：温湿度：Sht4x、Sht3x、Aht20（含 AHT21 / AHT25 / DHT20）
- [wyvern_bme280.h](#wyvern_bme280h)：Bme280 温度、湿度、气压（也认 BMP280）
- [wyvern_bh1750.h](#wyvern_bh1750h)：Bh1750 环境光照度
- [wyvern_ina219.h](#wyvern_ina219h)：Ina219 电流、电压、功率
- [wyvern_scd4x.h](#wyvern_scd4xh)：Scd4x 二氧化碳、温度、湿度（SCD40 / SCD41）
- [wyvern_ads1115.h](#wyvern_ads1115h)：Ads1115 16 位模数转换，4 路单端或 2 路差分

**纯逻辑 + 硬件封装（逻辑部分可在电脑上测试，Arduino 下多出右边的类）**

- [wyvern_analog.h](#wyvern_analogh)：读数换算毫伏 → 各平台 ADC 满量程、参考电压，readMilliVolts
- [wyvern_button.h](#wyvern_buttonh)：ButtonLogic 单击 / 双击 / 长按 / 连发 → Button
- [wyvern_keypad.h](#wyvern_keypadh)：KeyMatrixLogic 矩阵键盘消抖、按键事件 → Keypad 逐行扫描
- [wyvern_quadrature.h](#wyvern_quadratureh)：QuadratureDecoder 正交解码 → RotaryEncoder（中断或轮询）
- [wyvern_stepper.h](#wyvern_stepperh)：StepPlanner 梯形加减速步进规划 → Stepper（step/dir、四线）
- [wyvern_settings.h](#wyvern_settingsh)：设置记录编解码（版本号、CRC32） → Settings 掉电保存（EEPROM / NVS）
- [wyvern_relay.h](#wyvern_relayh)：SwitchGuard 最短开关时间、最长连续开启 → Relay 继电器输出（高 / 低电平触发）
- [wyvern_tone.h](#wyvern_toneh)：TonePlayer 不阻塞地按时长推进音符 → Buzzer 无源 / 有源蜂鸣器
- [wyvern_modbus.h](#wyvern_modbush)：ModbusRtu 组帧、收回复、校验、超时 → ModbusMaster RS485 主站（DE 脚、帧间隔）

**硬件（需要 Arduino 框架）**

- [wyvern_pwm.h](#wyvern_pwmh)：PwmOut 跨平台 PWM（可设频率、分辨率）
- [wyvern_hbridge.h](#wyvern_hbridgeh)：HBridgeMotor：TB6612、L298N、DRV8833 等直流电机驱动
- [wyvern_hcsr04.h](#wyvern_hcsr04h)：HcSr04：非阻塞超声波测距
- [wyvern_pulse_counter.h](#wyvern_pulse_counterh)：PulseCounter：码盘、霍尔、流量计脉冲计数
- [wyvern_servo.h](#wyvern_servoh)：ServoOut：50Hz 舵机输出
- [wyvern_watchdog.h](#wyvern_watchdogh)：Watchdog：跨平台硬件看门狗（AVR、ESP32、ESP8266、STM32、RP2040、mbed、Uno R4）

**单独包含（本文件不包含；整个程序只能有一个源文件包含它们，草图里另写一行 #include）**

- [wyvern_ota.h](#wyvern_otah)：AuthBackoff 口令退避、Gate 空闲才开端口 → ESP32 无线升级（延迟确认、失败回滚）

## wyvern_numeric.h

整数与浮点的小工具：限幅、死区、斜坡、区间映射、查表插值。不依赖 Arduino，可在电脑上单测；只用 C++11，AVR 也能编译。注意：AVR 的 Arduino.h 把 abs/min/max/constrain/round 定义成宏，这里的函数都避开这些名字。

- `template <class T> constexpr T clamp(T v, T lo, T hi)`
- `template <class T> constexpr T absOf(T v)`
- `template <class T> constexpr int signOf(T v)`：正数返回 1，负数返回 -1，0 返回 0
- `inline int applyDeadzone(int v, int deadzone, int range = 100)`：去掉中心死区，并把剩余行程重新拉满到 0..range，出死区时不会跳变。输入先限幅到 -range..range。
- `inline int rampToward(int current, int target, int step)`：每次调用向 target 靠近最多 step（step <= 0 时直接到位），用于软起步、软停车。
- `inline long mapRange(long v, long inLo, long inHi, long outLo, long outHi)`：线性映射并限幅到输出区间；输入区间为空时返回 outLo。与 Arduino 的 map() 不同：结果不会超出输出区间，也不会除以 0，中间结果也不会溢出（按 32 位 long 设计：各量的差不超过 2^32，乘积用无符号 64 位算）。
- `inline float mapRangef(float v, float inLo, float inHi, float outLo, float outHi)`

### `struct CurvePoint`

折线上的一点（interpolate 查表用）

- `float x`
- `float y`

- `inline float interpolate(const CurvePoint* points, size_t count, float x)`：按折线查表：points 按 x 从小到大排列，x 落在两点之间时线性插值，超出两端取端点的 y；x 是 NaN 时返回 NaN。用于把非线性的读数换算成物理量：夏普红外测距、电池放电曲线、厂家给的热敏电阻分度表等。x 相同的相邻两点表示台阶，x 正好落在台阶上时取前一点的 y。
- `template <size_t N> inline float interpolate(const CurvePoint (&points)[N], float x)`

## wyvern_timing.h

非阻塞定时：周期任务（Every）、带有效期的指令（Lease）、按键消抖（Debouncer）、状态灯闪烁（Blinker）、开机秒数（Uptime）、失败重试的退避（Backoff）。时间由调用方传入（通常是 millis()），不依赖 Arduino，可在电脑上单测。全部用 uint32_t 减法比较，millis() 约 49.7 天回绕一次也不会出错。

### `class Every`

周期触发：if (tick.due(millis())) { ... } 落后不超过一个周期时按固定节拍补齐（不累积漂移）；落后更多时从当前时刻重新计时，不连发。

- `explicit Every(uint32_t periodMs, bool fireFirst = true)`
- `bool due(uint32_t now)`
- `void restart(uint32_t now)`：从 now 开始重新计时；下一次在 now + period 触发
- `void setPeriod(uint32_t periodMs)`
- `uint32_t period() const`

### `class Lease`

有效期：收到指令时 grant(now, ms)，控制循环里用 active(now) 判断是否还该执行。过期即失效，用来实现“断联自动停车”这类兜底。

- `void grant(uint32_t now, uint32_t durationMs)`
- `void revoke()`
- `bool active(uint32_t now)`：非 const：发现过期时顺手清掉标志，这样即使 millis() 回绕也不会“复活”
- `uint32_t remaining(uint32_t now)`

### `class Debouncer`

消抖：原始电平连续稳定 stableMs 后才认为状态改变。

```cpp
if (btn.update(digitalRead(PIN) == LOW, millis()) && btn.rose()) { ... 按下 ... }
```

- `explicit Debouncer(uint16_t stableMs = 20, bool initial = false)`
- `bool update(bool raw, uint32_t now)`：稳定状态发生变化时返回 true
- `bool state() const`
- `bool rose() const`：本次 update 由 false 变 true
- `bool fell() const`：本次 update 由 true 变 false
- `void reset(bool level)`：直接把 level 当作稳定状态，不报变化。setup() 里用当前读数调用，上电那一刻的电平不算一次按下或松开

### `class Blinker`

闪烁图案：pattern 的低 length 位从低到高依次表示每个时隙亮(1)或灭(0)，每个时隙 slotMs。

```cpp
Blinker led = Blinker::slow();  digitalWrite(LED, led.level(millis()));
```

- `Blinker(uint32_t pattern = 0, uint8_t length = 1, uint16_t slotMs = 100)`
- `void set(uint32_t pattern, uint8_t length, uint16_t slotMs)`
- `bool level(uint32_t now) const`
- `static Blinker off()`
- `static Blinker on()`
- `static Blinker slow()`：1 Hz：等待连接
- `static Blinker fast()`：5 Hz：错误、注意
- `static Blinker heartbeat()`：两短闪一停：运行中

### `class Uptime`

开机以来的秒数：uptime.update(millis())。millis() 约 49.7 天回绕一次，直接除以 1000 会归零；这里按整秒累加，只要每 49 天内至少调用一次 update()（在 loop() 里每圈调用）就一直正确。

- `uint32_t update(uint32_t now)`
- `uint32_t seconds() const`

### `class Backoff`

失败重试的指数退避：连 WiFi、MQTT、服务器失败后，下一次等的时间翻倍，直到上限；成功后复位。路由器或服务器重启时，所有设备不会一起疯狂重试。

```cpp
wyvern::Backoff retry(2000, 60000);  // 第一次失败后等 2 秒，之后 4、8、16 秒……最长 1 分钟
if (!connected && retry.due(millis())) {
  if (tryConnect()) retry.reset();
  else retry.fail(millis());
}
```

- `Backoff(uint32_t minMs, uint32_t maxMs)`
- `bool due(uint32_t now) const`：可以尝试了吗：还没失败过，或者从上次失败起已经等够
- `void fail(uint32_t now)`：这次尝试失败了：从 now 起等 nextDelayMs()，下一次再失败时等待时间翻倍
- `void reset()`：成功了：回到最短等待
- `uint32_t waitMs() const`：最近一次失败后要等的时间（写日志用）
- `uint32_t nextDelayMs() const`：再失败一次时要等的时间

## wyvern_filter.h

传感器读数处理：指数滑动平均（Ema）、中值滤波（MedianFilter）、迟滞比较（Hysteresis）、一段时间内的统计（RunningStats）。不依赖 Arduino，可在电脑上单测。

### `class Ema`

指数滑动平均：alpha 越小越平滑、响应越慢。第一个样本直接作为初值。

- `explicit Ema(float alpha = 0.2f)`
- `float update(float x)`
- `void setAlpha(float alpha)`
- `void reset()`
- `float value() const`
- `bool primed() const`

### `template <class T, size_t N> class MedianFilter`

滑动窗口中值：去掉偶发的跳变值（超声波、红外测距常见）。N 建议取奇数，3 或 5 就够。窗口未满时取已有样本的中值。

- `T update(T x)`
- `T value() const`
- `void reset()`
- `size_t size() const`

### `class Hysteresis`

迟滞比较：高于 high 变为 true，低于 low 变为 false，中间保持不变，避免在阈值附近来回抖动。例：土壤湿度低于 30% 开泵、高于 45% 关泵 → Hysteresis dry(30, 45) 再取反。

- `Hysteresis(float low, float high, bool initial = false)`
- `bool update(float v)`
- `bool state() const`
- `void force(bool s)`

### `class RunningStats`

一段时间内读数的个数、平均值、最小、最大和标准差，不保存样本（Welford 算法，长时间累加也不丢精度）。用来做遥测（每秒报一次平均和波动）、看传感器噪声有多大、量 loop() 耗时。

```cpp
wyvern::RunningStats loopUs;
loopUs.add(static_cast<float>(micros() - start));
if (report.due(now)) { Serial.println(loopUs.highest()); loopUs.reset(); }
```

最小、最大叫 lowest() / highest()：AVR 的 Arduino.h 把 min、max 定义成了宏。

- `void add(float x)`：加入一个读数；NaN 不计入
- `void reset()`
- `uint32_t count() const`
- `float mean() const`：没有读数时下面几个都返回 0
- `float lowest() const`
- `float highest() const`
- `float variance() const`：样本方差（除以 n - 1）；少于两个读数时为 0
- `float stddev() const`

## wyvern_pid.h

PID 控制器：测速闭环、温控、舵机跟随等通用。

- 微分作用在测量值上（不是误差），改设定值时输出不会突跳；
- 积分项限幅在输出范围内，饱和时不会越积越多（抗积分饱和）；
- dt 由调用方传入（秒），控制周期不固定也能用。

不依赖 Arduino，可在电脑上单测。

### `class Pid`

- `Pid(float kp, float ki, float kd, float outMin, float outMax)`
- `float update(float setpoint, float measured, float dtS)`
- `void reset(float integral = 0.0f)`：清空积分和微分历史；目标切换或电机重新起步时调用
- `void setGains(float kp, float ki, float kd)`
- `void setOutputLimits(float outMin, float outMax)`
- `float output() const`
- `float integral() const`

## wyvern_text.h

文本指令：按行读取串口等字符流（LineReader），把一行拆成词（splitWords），解析逗号分隔的整数（parseInts）。不依赖 Arduino：LineReader::poll 接受任何有 available()/read() 的对象（Serial、WiFiClient……）。

```cpp
wyvern::LineReader<48> reader;
while (Serial.available() > 0) {
  switch (reader.push(static_cast<char>(Serial.read()))) {
    case wyvern::LineResult::Line: handle(reader.line()); break;
    case wyvern::LineResult::TooLong: Serial.println(F("ERR line too long")); break;
    default: break;
  }
}

wyvern::Word w[3];                                // 指向原串，不复制
size_t n = wyvern::splitWords(line, w, 3);        // 多于 3 个词时返回 4
if (n == 2 && w[0].is("led") && w[1].is("on")) ...  // 忽略大小写
```

### `enum class LineResult : uint8_t`

LineReader::push 的结果

- `None`：这一行还没完（空行、"\r\n" 的第二个换行也是 None）
- `Line`：凑满一行，用 line() 取
- `TooLong`：一行结束了，但超过缓冲区，整行丢弃。可以借此回一句“太长”

### `template <size_t N> class LineReader`

定长缓冲区按行读取，不用 String，不分配堆内存。支持 \n、\r、\r\n 结尾；超长的行整行丢弃并置 overflowed()，不会把半截当成指令。

- `LineResult push(char c)`：喂一个字符，报告这一行是否结束、是否超长
- `bool feed(char c)`：喂一个字符；凑满一行时返回 true，此时用 line() 取（不含换行）。超长的行返回 false
- `template <class Stream> bool poll(Stream& s)`：读到一整行就返回 true（其余字符留给下次）；没有完整的行返回 false
- `const char* line() const`
- `char* line()`：可写版本：下一次 feed / poll 之前有效，CommandLine::dispatch 可以直接在上面就地拆分
- `bool overflowed() const`：上一行是否因超长被丢弃

### `struct Word`

一行文字里的一个词：指向原串中的一段，不复制，也不以 '\0' 结尾（用 n 取长度）

- `const char* p`
- `size_t n`
- `bool is(const char* lowerWord) const`：和 lowerWord 比较，忽略大小写（只认 ASCII 字母）。lowerWord 要全写成小写，否则永远不相等

- `inline size_t splitWords(const char* line, Word* out, size_t maxWords)`：把 line 按空白（空格、制表符、\r、\n）拆成词，前 maxWords 个写入 out，不改动 line。返回词数；词数超过 maxWords 时返回 maxWords + 1（out 里仍是前 maxWords 个），调用方据此回“参数太多”，也能看第一个词决定报哪条命令的用法
- `inline int parseInts(const char* s, int* out, int maxCount, char sep = ',')`：解析 "0, 100,70,1" 这类以 sep 分隔的十进制整数，写入 out。字段前后可以有空格或制表符（sep 本身是空格或制表符时，它只当分隔符）。返回解析到的个数；格式不对（空字段、非数字、超过 maxCount 个、数值超出 int 范围）返回 -1。

## wyvern_diff_drive.h

两轮差速底盘的纯计算逻辑：摇杆 → 左右轮占空比、前方障碍拦截、软起步。不依赖 Arduino，可在电脑上单测。占空比统一用 -255..255（正数前进），与 HBridgeMotor::set() 的输入一致。

### `struct Wheels`

- `int left`：-255..255，正数前进
- `int right`

- `inline bool operator==(const Wheels& a, const Wheels& b)`
- `inline bool operator!=(const Wheels& a, const Wheels& b)`

### `struct DriveLimits`

- `int deadzone`：摇杆死区，0..99（输入范围 -100..100）
- `int maxDuty`：速度档 100% 时的最大占空比，0..255
- `int minDuty`：电机克服静摩擦的最小占空比；非 0 输出至少这么大

- `inline int pctToDuty(int pct, int topDuty, int minDuty)`：0..100 的轮速百分比 → 占空比；非 0 时至少 minDuty，保证电机能起步
- `inline Wheels arcadeMix(int x, int y, int speedPct, const DriveLimits& lim)`：单摇杆混控（arcade）：x 右为正、y 前为正，范围 -100..100；speedPct 为速度档 0..100。左 = y + x，右 = y - x，超过 100 时按比例缩小，保持转弯半径不变。
- `inline Wheels tankMix(int left, int right, int speedPct, const DriveLimits& lim)`：双摇杆（tank）：左右轮各给 -100..100
- `inline bool isNetForward(Wheels w)`：净前进：两轮合速度向前（原地转向、后退都不算）
- `inline Wheels blockForward(Wheels w, bool blocked)`：前方有障碍时禁止净前进；后退和原地转向（左右轮反向）不受影响
- `inline Wheels rampToward(Wheels current, Wheels target, int step)`：两轮各自向目标靠近最多 step

## wyvern_drive_goal.h

码盘闭环动作：两轮差速底盘按脉冲数走准距离 / 角度。纯逻辑，可在电脑上单测。

单路码盘（如 HC-020K）分不出正反转，方向取自下发的指令。直行时用左右轮脉冲差做比例修正让车走直；接近目标时减速，减少冲过头；超时、堵转（一段时间没有新脉冲）自动结束。

```cpp
wyvern::DriveGoal goal;
goal.start(DriveGoal::Straight, +1, ticksForDistance(50, mpt), 150, left.count(), right.count(), millis(), 5000);
每个控制周期：Wheels w = goal.step(left.count(), right.count(), millis(), params);
```

### `struct DriveGoalParams`

- `int minDuty = 70`：低于它轮子转不动
- `long slowTicks = 12`：距目标还剩这么多脉冲时开始减速
- `int kpX10 = 8`：直行纠偏：每差 1 个脉冲修正 0.8 占空比
- `uint32_t stallMs = 600`：这么久没有新脉冲视为堵转

### `class DriveGoal`

- `static const char* stateName(State s)`
- `void start(Kind kind, int dir, long targetTicks, int duty, long ticksL, long ticksR, uint32_t now, uint32_t timeoutMs)`：dir：直行 +1 前进 / -1 后退；原地转 +1 右转 / -1 左转。targetTicks 为每个轮子要走的脉冲数。
- `Wheels step(long ticksL, long ticksR, uint32_t now, const DriveGoalParams& p)`：每个控制周期调用一次，返回左右轮目标占空比；达成或出错时更新状态并返回 0
- `void cancel(State why)`：只结束正在执行的动作；已结束的保留原因
- `int progressPermille(long ticksL, long ticksR) const`：已完成的比例 0..1000
- `bool running() const`
- `bool forward() const`：直行前进时才需要避障拦截
- `Kind kind() const`
- `State state() const`
- `int dir() const`
- `long target() const`
- `uint32_t startMs() const`

#### `enum Kind : uint8_t`

- `None`
- `Straight`
- `Spin`

#### `enum State : uint8_t`

- `Idle`
- `Running`
- `Done`
- `Blocked`
- `Timeout`
- `Stalled`
- `Cancelled`

## wyvern_odometry.h

两轮差速里程计：由左右轮走过的距离推算位置和朝向。纯逻辑，可在电脑上单测。坐标约定：起点为原点，起始车头朝 +y；heading 为相对 +y 的顺时针角度（度，0..360）。距离单位：轮子与轮距用 mm（量具常用），位置用 cm。

### `struct Pose`

- `float x = 0.0f`：cm
- `float y = 0.0f`：cm
- `float heading = 0.0f`：度，0..360，顺时针

- `const float kPi = 3.14159265f`
- `inline float mmPerTick(float wheelDiameterMm, int ticksPerRev)`：每个脉冲对应的轮子行程（mm）。ticksPerRev 按实际计数的边沿算：20 槽码盘上下沿都计就是 40。
- `inline long ticksForDistance(float cm, float mmPerTickV)`：走 cm 厘米需要的脉冲数（四舍五入，不分方向；超出 32 位范围时取上限）
- `inline long ticksForSpin(float deg, float trackMm, float mmPerTickV)`：原地转 deg 度时每个轮子需要的脉冲数：轮子沿半径为轮距一半的圆弧走
- `inline float wrap360(float deg)`：把角度归一到 [0, 360)。用 fmodf，输入再大也不会循环很多次。
- `inline float angleDiff(float to, float from)`：两个角度之差，归一到 (-180, 180]：从 from 转到 to，正数右转
- `inline void integrate(Pose& p, float dLeftMm, float dRightMm, float trackMm)`：dLeftMm / dRightMm 带符号（前进为正）。用中点朝向积分，转弯时误差更小。

## wyvern_line_follow.h

三路红外循迹的转向决策。纯逻辑，可在电脑上单测。输入三个传感器“是否在线上”，输出摇杆量 (x, y)，交给 arcadeMix() 混控。

### `struct LineDecision`

- `int x`：-100..100，右为正
- `int y`：-100..100，前为正
- `int8_t lastSide`：最近一次看到线在哪边：-1 左，0 中，+1 右
- `bool lost`：三路都没看到线

- `inline LineDecision lineSteer(bool left, bool center, bool right, int8_t lastSide, int turn = 60, int cruise = 70)`：turn：偏线时的修正量；cruise：偏线时的前进量（正中时全速 100）

## wyvern_battery.h

电池电压：分压换算、带回差的电量分级、锂电池剩余电量估算。纯逻辑，可在电脑上单测。电池经分压电阻接到 ADC：Vadc = Vbat × Rlow / (Rhigh + Rlow)。平滑读数用 filter.h 里的 Ema。

### `enum class BatteryLevel : uint8_t`

- `Unknown`
- `Ok`
- `Low`
- `Critical`

- `inline const char* batteryLevelName(BatteryLevel l)`
- `inline float batteryVolts(uint32_t adcMilliVolts, float rHigh, float rLow)`：ADC 读到的毫伏数 → 电池电压（伏）。ESP32 用 analogReadMilliVolts() 得到已校准的毫伏数。
- `inline BatteryLevel classifyBattery(float v, BatteryLevel prev, float low, float critical, float hysteresis)`：带回差的分级：进入 Low / Critical 后要回升 hysteresis 伏才解除，避免在阈值附近来回跳。低于 1V 视为没接电池检测。
- `inline int liIonPercent(float volts, int cells = 1)`：锂离子 / 锂聚合物电池（3.7V 标称）静置电压 → 剩余电量 0..100。cells 为串联节数。负载下电压会偏低，只适合作粗略提示。

## wyvern_thermistor.h

NTC 热敏电阻测温。纯计算，不依赖 Arduino。

常见接法：3.3V（或 5V）→ 串联电阻 → ADC 引脚 → NTC → GND（ntcToGround = true）。串联电阻取 NTC 在常用温度下的阻值（10k NTC 配 10k）时，这一段温度的分辨率最好。

```cpp
float r = wyvern::ntcResistance(analogRead(A0), 4095, 10000.0f);
float c = wyvern::ntcCelsiusBeta(r, 10000.0f, 3950.0f);  // 25°C 时 10kΩ，B 值 3950（看规格书）
```

引脚悬空（NTC 断线）或被短路时返回 NAN，用 isnan() 判断。

- `const float kKelvinOffset = 273.15f`
- `inline float ntcResistance(int adc, int adcMax, float seriesOhm, bool ntcToGround = true)`：由 ADC 读数算 NTC 阻值（Ω）。adcMax：满量程读数（10 位 1023，12 位 4095）
- `inline float ntcCelsiusBeta(float rOhm, float r0Ohm, float beta, float t0Celsius = 25.0f)`：B 值公式：1/T = 1/T0 + ln(R/R0)/B。0~100°C 内误差一般在 1°C 以内
- `inline float ntcCelsiusSteinhart(float rOhm, float a, float b, float c)`：Steinhart–Hart 公式：1/T = A + B·ln(R) + C·ln(R)³。系数由三个温度点标定得到，宽温区更准

## wyvern_log.h

分级日志与限频。不依赖 Arduino：输出对象只要有 print(const char*)（Serial、WiFiClient、测试里的假对象都行）。

```cpp
wyvern::Logger<Print> logger(Serial, wyvern::LogLevel::Info);  // Arduino 下默认用 millis() 打时间戳
logger.info("wifi", "已连接，IP %s", ip);       // [  12.345] I wifi: 已连接，IP 192.168.1.8
logger.debug("pid", "err=%d", err);              // 级别低于 Info，不输出，也不做格式化
```

格式化用 vsnprintf，单条超过缓冲区（默认 128 字节）的部分截掉。AVR（Uno 等）的 printf 不支持 %f，浮点数先用 formatFixed（wyvern_json.h）转成文本，再用 %s 打。

Arduino 下格式串可以写成 F("...")：AVR、ESP8266 上字符串留在闪存里，不占 RAM（Uno 只有 2KB，一句中文日志就是几十字节）。代价是编译器不再检查这种格式串和参数是否匹配。

```cpp
logger.warn("cfg", F("没有可用的存储，设置不会保存"));
```

RateLimiter 用来压住刷屏的消息：同一类消息每 periodMs 最多放行一次，并记下中间省略了多少条。

- `typedef uint32_t (*ClockMsFn)()`
- `inline uint32_t clockMs()`（需要 Arduino）：各核心 millis() 的返回类型不一样（unsigned long / uint32_t，ESP32 2.x 上两者还不是同一类型），函数指针不能混用，统一包一层
- `inline ClockMsFn defaultLogClock()`

### `enum class LogLevel : uint8_t`

- `Error`
- `Warn`
- `Info`
- `Debug`
- `Off`

- `inline char logLevelLetter(LogLevel l)`

### `template <class Out, size_t N = 128> class Logger`

分级日志。Out：输出对象类型（Arduino 上用 Print，Serial、WiFiClient 都是它的子类）；N：单条缓冲区字节数（栈上）

- `explicit Logger(Out& out, LogLevel level = LogLevel::Info, ClockMsFn clock = defaultLogClock())`：clock：返回毫秒数的函数，用于时间戳。Arduino 下默认是 wyvern::clockMs（即 millis()），电脑上默认不打；传 nullptr 不打时间戳
- `void setLevel(LogLevel level)`
- `LogLevel level() const`
- `bool enabled(LogLevel l) const`
- `void error(const char* tag, const char* fmt, ...)`：按 printf 格式写一条日志，自动加时间戳、级别字母、tag 和换行；级别不够时直接返回，不做格式化
- `void warn(const char* tag, const char* fmt, ...)`
- `void info(const char* tag, const char* fmt, ...)`
- `void debug(const char* tag, const char* fmt, ...)`
- `void vlog(LogLevel l, const char* tag, const char* fmt, va_list ap)`：已有 va_list 时用它（例如自己再包一层可变参数函数）
- `void error(const char* tag, const __FlashStringHelper* fmt, ...)`：格式串放在闪存里的版本：logger.info("tag", F("...%d"), v)
- `void warn(const char* tag, const __FlashStringHelper* fmt, ...)`
- `void info(const char* tag, const __FlashStringHelper* fmt, ...)`
- `void debug(const char* tag, const __FlashStringHelper* fmt, ...)`
- `void vlog(LogLevel l, const char* tag, const __FlashStringHelper* fmt, va_list ap)`

### `class RateLimiter`

限频：同一类消息每 periodMs 最多放行一次

- `explicit RateLimiter(uint32_t periodMs)`
- `bool allow(uint32_t now)`：放行时返回 true；被压住的次数累计到 suppressed()，放行后清零前可以先读出来打印
- `uint16_t suppressed() const`：上一次放行之前被压住了多少条

## wyvern_cli.h

串口命令行：一行一条命令，按空格拆成参数，查表调用处理函数。不依赖 Arduino，不分配堆内存。和 wyvern_text.h 的 LineReader 配合：

```cpp
void cmdLed(int argc, char** argv) { ... }      // argv[0] 是命令名本身
const wyvern::Command kCommands[] = {
  {"led", "led <0|1>  开关板载 LED", cmdLed},
  {"speed", "speed <0..100>  设置速度", cmdSpeed},
};
wyvern::CommandLine commands(kCommands, sizeof(kCommands) / sizeof(kCommands[0]));  // 别叫 cli：AVR 上是宏
wyvern::LineReader<64> reader;

void loop() {
  if (reader.poll(Serial) && commands.dispatch(reader.line()) == wyvern::CommandLine::Unknown) {
    commands.printHelp(Serial);   // dispatch 就地拆分这一行；LineReader 下次读入前不再用它
  }
}
```

参数解析用 parseLongArg / parseFloatArg：格式不对、超出范围、带多余字符都返回 false，不做猜测式修正。

### `struct Command`

- `const char* name`
- `const char* help`：一行用法说明，printHelp 原样打印
- `void (*fn)(int argc, char** argv)`

### `class CommandLine`

- `static const uint8_t kMaxArgs = 8`
- `CommandLine(const Command* table, uint8_t count)`
- `Result dispatch(char* line)`：就地拆分 line（把分隔的空格改成 '\0'），找到命令就调用。命令名区分大小写
- `const Command* find(const char* name) const`
- `template <class Out> void printHelp(Out& out) const`：每条命令打印一行 help；Out 只要有 print(const char*)

#### `enum Result : uint8_t`

- `Ok`
- `Empty`
- `Unknown`
- `TooManyArgs`

- `inline bool parseLongArg(const char* s, long lo, long hi, long* out)`：严格解析十进制整数：可带正负号，整串都必须是数字（不接受空白），且在 [lo, hi] 内
- `inline bool parseFloatArg(const char* s, float lo, float hi, float* out)`：严格解析小数（如 "1.5"、"-0.25"、"3"、"1e3"），在 [lo, hi] 内。不接受空白、十六进制、inf、nan，超出 float 表示范围（如 "1e999"）也算失败

## wyvern_crc.h

常用 CRC 校验：传感器、总线协议、存储记录各用各的参数，这里按用途给出名字，免得每个项目抄一份再抄错参数。逐位计算，不用查表（省 Flash 和 RAM，AVR 上每字节几十微秒，传感器和串口协议的数据量足够快）。最后一个参数传上一段的结果可以分段计算；不传时是各算法的初始值。纯逻辑，可在电脑上测试。

```cpp
uint8_t raw[3];  // SHT3x / SHT4x 读回的温度：两字节数据 + 一字节 CRC
bool ok = wyvern::crc8Sensirion(raw, 2) == raw[2];
uint16_t c = wyvern::crc16Modbus(frame, len);  // Modbus RTU：低字节先发
```

校验值（输入 "123456789"）：crc8Smbus 0xF4，crc8Maxim 0xA1，crc8Sensirion 0xF7，crc16Modbus 0x4B37，crc16Ccitt 0x29B1，crc16Xmodem 0x31C3，crc32 0xCBF43926。

- `inline uint8_t crc8Smbus(const void* data, size_t len, uint8_t crc = 0x00)`：CRC-8/SMBUS（多项式 0x07，初值 0）：SMBus 的 PEC、不少 I2C 传感器
- `inline uint8_t crc8Maxim(const void* data, size_t len, uint8_t crc = 0x00)`：CRC-8/MAXIM（1-Wire，多项式 0x31 反射，初值 0）：DS18B20 的 ROM 编码和暂存器、其他 1-Wire 器件
- `inline uint8_t crc8Sensirion(const void* data, size_t len, uint8_t crc = 0xFF)`：Sensirion 的 CRC-8（多项式 0x31，初值 0xFF）：SHT3x、SHT4x、SCD4x、SGP 等，每两字节数据跟一字节 CRC
- `inline uint16_t crc16Modbus(const void* data, size_t len, uint16_t crc = 0xFFFF)`：CRC-16/MODBUS（多项式 0x8005 反射，初值 0xFFFF）：Modbus RTU 帧尾，低字节先发
- `inline uint16_t crc16Ccitt(const void* data, size_t len, uint16_t crc = 0xFFFF)`：CRC-16/CCITT-FALSE（多项式 0x1021，初值 0xFFFF，也叫 CRC-16/IBM-3740）：很多自定义串口和无线协议
- `inline uint16_t crc16Xmodem(const void* data, size_t len, uint16_t crc = 0x0000)`：CRC-16/XMODEM（多项式 0x1021，初值 0）：XMODEM、YMODEM 文件传输
- `inline uint32_t crc32(const void* data, size_t len, uint32_t crc = 0)`：CRC-32（IEEE 802.3，和 zlib、以太网、PNG 相同）：Settings 的存储记录用它

## wyvern_config.h

可调参数表：把设置结构体的成员登记成“名字 + 类型 + 范围”，按名字读写、串口命令修改、导出 JSON。每个参数的名字、范围、显示格式只在表里写一次，命令行、遥测、网页接口都从这里取。

```cpp
struct Config { uint16_t periodMs; float gain; bool beep; char name[16]; };
Config cfg = {500, 1.5f, true, "wyvern"};
const wyvern::ConfigField kFields[] = {
    wyvern::intField("period", cfg.periodMs, 20, 10000),
    wyvern::floatField("gain", cfg.gain, 0.0f, 10.0f, 2),  // 显示 2 位小数
    wyvern::boolField("beep", cfg.beep),                     // 接受 1/0、true/false、on/off
    wyvern::textField("name", cfg.name),                     // 长度按数组大小检查
};
wyvern::ConfigTable config(kFields, sizeof(kFields) / sizeof(kFields[0]));

config.set("period", "250");          // 返回 ConfigStatus::Ok，格式不对或越界时不改动
void cmdConfig(int argc, char** argv) { config.command(argc, argv, Serial); }  // set / get 命令
config.toJson(json);                  // 在当前 JSON 对象里写 "period":250,"gain":1.50,...
```

- 整数成员可以是任意宽度、有无符号（uint8_t、int16_t、long……），范围用 long 表示。
- 解析用 parseLongArg / parseFloatArg：带空白、多余字符、十六进制、越界一律拒绝，不做猜测式修正。
- 表里存的是成员地址，表和结构体要一样长寿（通常都是全局变量）。

### `enum class ConfigType : uint8_t`

- `Int`
- `Float`
- `Bool`
- `Text`

### `enum class ConfigStatus : uint8_t`

- `Ok`
- `UnknownField`
- `BadValue`
- `OutOfRange`
- `TooLong`

- `inline const char* configStatusName(ConfigStatus s)`

### `struct ConfigField`

- `const char* name`
- `ConfigType type`
- `uint8_t decimals`：Float 显示几位小数
- `void* value`
- `union`
- `struct`
- `long lo, hi`
- `float lo, hi`
- `size_t size`：Text 的数组大小（含结尾的 0）
- `bool (*writeInt)(void* p, long v)`：按成员的真实类型读写整数；放不进该类型时不写、返回 false
- `long (*readInt)(const void* p)`

- `template <class T> ConfigField intField(const char* name, T& value, long lo, long hi)`：整数参数：value 可以是任意整数类型，取值限制在 [lo, hi]，同时要放得进 value 的类型（uint8_t 写 300 算越界）
- `inline ConfigField floatField(const char* name, float& value, float lo, float hi, uint8_t decimals = 3)`
- `inline ConfigField boolField(const char* name, bool& value)`
- `template <size_t N> ConfigField textField(const char* name, char (&value)[N])`

### `class ConfigTable`

- `ConfigTable(const ConfigField* fields, uint8_t count)`
- `uint8_t count() const`
- `const ConfigField& at(uint8_t i) const`
- `const ConfigField* find(const char* name) const`
- `ConfigStatus set(const char* name, const char* text) const`：按名字设置；解析失败、越界、文字太长时不改动，返回原因
- `static ConfigStatus set(const ConfigField& f, const char* text)`
- `static bool format(const ConfigField& f, char* out, size_t cap)`：当前值写成文字（set() 能原样读回），以 0 结尾；cap 不够时返回 false。不返回长度：文本字段可以是空串，长度 0 和“放不下”分不开
- `void toJson(JsonWriter& j) const`：在 JSON 当前对象里逐个写 "名字":值（布尔写 true/false）
- `template <class Out> void print(Out& out) const`：每个参数打印一行 “名字 = 值”；Out 只要有 print(const char*)
- `template <class Out> bool command(int argc, char** argv, Out& out) const`：串口命令：“set <名字> <值>” 修改并打印新值，“get” 打印全部，“get <名字>” 打印一个。argv[0] 是命令名本身（set / get 以外的名字也行，按参数个数区分）。处理了返回 true，用法不对返回 false
- `static bool parseBool(const char* s, bool* out)`：接受 1/0、true/false、on/off

## wyvern_scheduler.h

协作式定时任务：把“每 50ms 读传感器、每 1s 发状态”这类事情登记进来，loop() 里调用 run()。不依赖 Arduino、不用中断、不分配堆内存；任务函数要尽快返回（不要在里面 delay）。

```cpp
wyvern::Scheduler<4> tasks;
void readSensors() { ... }
void setup() { tasks.every(50, readSensors); tasks.every(1000, sendStatus); }
void loop() { tasks.run(millis()); }
```

节拍与 Every 一致：落后不超过一个周期时按固定节拍补齐，落后更多时从当前时刻重新计时，不连发。maxLateMs() 记录任务实际执行比计划晚了多少，用来发现 loop() 里有阻塞的代码。

### `template <uint8_t N> class Scheduler`

- `typedef void (*TaskFn)()`
- `int8_t every(uint32_t periodMs, TaskFn fn, bool runNow = true)`：登记周期任务，返回任务编号；没有空位返回 -1。runNow：第一次 run() 就执行，否则等一个周期
- `void remove(int8_t id)`
- `void setEnabled(int8_t id, bool on)`：停用后不执行；重新启用时从下一次 run() 起重新计时
- `void setPeriod(int8_t id, uint32_t periodMs)`
- `bool enabled(int8_t id) const`
- `uint8_t run(uint32_t now)`：执行所有到期的任务，返回本次执行了几个
- `uint32_t maxLateMs() const`
- `void resetStats()`

## wyvern_json.h

JSON 输出：在定长缓冲区里拼 JSON（JsonWriter / JsonBuffer），自动加逗号、转义字符串；小数用 formatFixed 自己格式化，不靠 printf（AVR 的 printf 不支持 %f），NaN 和无穷写成 null。不依赖 Arduino，不分配堆内存。

```cpp
wyvern::JsonBuffer<256> j;
j.beginObject();
j.field("l", left).field("r", right);
j.field("d", distanceCm, 1);                         // 1 位小数
j.field("ip", ip);                                   // 字符串，自动转义
j.beginArray("odo").value(x, 1).value(y, 1).end();
j.end();
if (j.ok()) server.send(200, "application/json", j.c_str());
```

缓冲区不够、括号没配对、对象里缺键名时 ok() 返回 false，不会把半截 JSON 当成完整结果发出去；overflowed() 区分是不是缓冲区太小。字符串按字节原样写出（UTF-8 中文直接写），只转义引号、反斜杠和控制字符，不检查 UTF-8 是否合法。char 和 uint8_t 按数字写。

- `inline size_t formatFixed(char* out, size_t cap, double v, uint8_t decimals)`：把 v 写成 decimals 位小数的十进制文本（四舍五入，最多 9 位小数），写结尾 '\0'，返回长度（不含 '\0'）。v 是 NaN 或无穷、或 cap 放不下时返回 0，out 不变。不用 printf，AVR 上也能用（那里的 printf 不支持 %f）。乘上 10^decimals 后放不进 64 位整数（double 只有 32 位的平台如 AVR 是 32 位）时改用科学计数法，如 3.40e38（尾数最多 8 位小数）。
- `template <class F> inline detail::IfFloat<F, size_t> formatFixed(char* out, size_t cap, F v, uint8_t decimals)`：传 float 时用这个重载，结果和传 double 相同

### `class JsonWriter`

往调用方给的缓冲区里写 JSON。所有写入函数返回 *this，可以连着写。出错（缓冲区满、结构不对）之后的写入一律忽略，最后看 ok()。

- `static const uint8_t kMaxDepth = 16`
- `JsonWriter(char* buf, size_t cap)`
- `void reset()`：清空，重新开始写
- `JsonWriter& beginObject()`
- `JsonWriter& beginArray()`
- `JsonWriter& beginObject(const char* k)`
- `JsonWriter& beginArray(const char* k)`
- `JsonWriter& end()`：结束最内层的对象或数组
- `JsonWriter& key(const char* k)`：对象里的键名；下一个写入的值属于它
- `JsonWriter& value(const char* s)`：字符串；nullptr 写 null
- `JsonWriter& value(const String& s)`：Arduino 的 String。没有这个重载时，String 会经由它给 if (str) 用的转换悄悄匹配到 value(bool)，写出 true
- `JsonWriter& value(bool b)`
- `JsonWriter& value(int v)`
- `JsonWriter& value(long v)`
- `JsonWriter& value(long long v)`
- `JsonWriter& value(unsigned v)`
- `JsonWriter& value(unsigned long v)`
- `JsonWriter& value(unsigned long long v)`
- `JsonWriter& value(double v, uint8_t decimals = 2)`：小数，decimals 位（最多 9）；NaN、无穷写 null
- `template <class F> detail::IfFloat<F, JsonWriter&> value(F v, uint8_t decimals = 2)`：float 版本，结果和 double 版本相同
- `JsonWriter& null()`
- `template <typename T> JsonWriter& field(const char* k, T v)`：key(k).value(v) 的简写
- `JsonWriter& field(const char* k, double v, uint8_t decimals)`
- `template <class F> detail::IfFloat<F, JsonWriter&> field(const char* k, F v, uint8_t decimals)`：float 版本，结果和 double 版本相同
- `bool ok() const`：写完一个完整的 JSON 值、中途没有出错
- `bool overflowed() const`：缓冲区不够（结果被截断）
- `bool failed() const`：出错了：缓冲区不够或用法不对（之后的写入都被忽略）
- `const char* c_str() const`：始终以 '\0' 结尾；出错时是截断的半截，不要当 JSON 用
- `size_t length() const`
- `size_t capacity() const`

### `template <size_t N> class JsonBuffer : public JsonWriter`

自带 N 字节缓冲区的 JsonWriter（含结尾 '\0'，最多写 N-1 个字符）。不能复制：复制出来的对象会指向原来的缓冲区。

- `JsonBuffer()`

## wyvern_queue.h

中断和主循环之间传数据的定长队列（单生产者、单消费者）：不关中断、不分配堆。典型用法是中断里只记下发生了什么，loop() 里再慢慢处理，中断函数保持很短。

```cpp
struct Edge { uint32_t us; uint8_t pin; };
wyvern::IsrQueue<Edge, 16> edges;
void onEdge() { edges.push(Edge{micros(), 2}); }   // 中断里
void loop() {
  Edge e;
  while (edges.pop(e)) { ... }
  if (uint8_t lost = edges.takeDropped()) { ... }  // 处理不过来时丢了几个
}
```

- 只能有一个地方调用 push（一个中断或一个任务），一个地方调用 pop / peek / clear。两个中断都要往里放时，各用一个队列。
- 容量 N 是 2 到 128 之间的 2 的幂，N 个位置都能用。下标是 8 位，AVR 上读写也是原子的。
- 生产者和消费者在不同核心上（ESP32 的任务、RP2040 双核）也可以用：写入数据和移动下标之间有内存屏障。
- T 要能直接赋值复制（整数、指针、只含这些的结构体）。

### `template <class T, uint8_t N> class IsrQueue`

- `bool push(const T& value)`：生产者：放入一个元素；满了不覆盖旧数据，返回 false 并记一次丢弃
- `bool pop(T& out)`：消费者：取出最早的元素；空时返回 false，out 不变
- `bool peek(T& out) const`：消费者：看最早的元素但不取出
- `void clear()`：消费者：丢掉队列里现有的全部元素
- `uint8_t takeDropped()`：消费者：上次调用以来因为满了而丢掉的个数（超过 255 时按 256 取模）
- `uint8_t size() const`：下面几个在两边都能调用；对方同时在操作时，结果只代表调用那一刻
- `bool empty() const`
- `bool full() const`
- `static uint8_t capacity()`

## wyvern_state.h

状态机的公共部分：当前状态、上一个状态、进入时间，以及“刚进入这个状态”的信号。状态本身用调用方的枚举，转移条件照常写在 switch 里；这里只省掉每个状态机都要重写的计时和标志。

```cpp
enum class Pump : uint8_t { Idle, Running, Cooldown };
wyvern::StateMachine<Pump> pump(Pump::Idle);
void loop() {
  uint32_t now = millis();
  switch (pump.update(now)) {
    case Pump::Idle:
      if (soilDry()) pump.go(Pump::Running, now);
      break;
    case Pump::Running:
      if (pump.entered()) digitalWrite(kPumpPin, HIGH);   // 只在进入后的第一轮执行
      if (pump.elapsed(now) >= 5000) pump.go(Pump::Cooldown, now);
      break;
    case Pump::Cooldown:
      if (pump.entered()) digitalWrite(kPumpPin, LOW);
      if (pump.elapsed(now) >= 60000) pump.go(Pump::Idle, now);
      break;
  }
}
```

- 每轮开头调用一次 update(now)：它决定这一轮的 entered()。go() 在这一轮里改状态，新状态的 entered() 在下一轮 update() 之后才为 true，同一轮里多次查询结果一致。
- 第一次 update() 时，初始状态也算“刚进入”，进入时间从这一刻算起。
- 时间用无符号减法比较，millis() 回绕不影响 elapsed()。

### `template <class S> class StateMachine`

- `explicit StateMachine(S initial)`
- `S update(uint32_t now)`：每轮开头调用，返回当前状态
- `void go(S next, uint32_t now)`：转到 next；和当前状态相同时什么也不做（要重新进入用 restart）
- `void restart(uint32_t now)`：重新进入当前状态：计时归零，下一轮 entered() 为 true
- `S state() const`
- `S previous() const`
- `bool is(S s) const`
- `bool entered() const`：这一轮是不是进入当前状态后的第一轮
- `uint32_t elapsed(uint32_t now) const`：进入当前状态以来的毫秒数
- `bool timedOut(uint32_t now, uint32_t ms) const`：在当前状态待满 ms 毫秒
- `uint32_t transitions() const`：状态切换的总次数（含 restart），用于日志和测试

## wyvern_events.h

事件总线：模块之间通过事件通信，发布的一方不用知道谁在听。订阅表定长，不分配堆。

```cpp
enum class Topic : uint8_t { DoorOpened, DoorClosed, LowBattery };
struct Event { Topic topic; int32_t value; };
wyvern::EventBus<Event, 4, 8> bus;  // 最多 4 个订阅者，中断里最多攒 8 个事件

void onEvent(const Event& e, void*) {
  if (e.topic == Topic::LowBattery) Serial.println(e.value);
}
void onDoorPin() { bus.post(Event{Topic::DoorOpened, 0}); }  // 中断里：先排队
void setup() { bus.subscribe(onEvent); }
void loop() {
  bus.dispatch();                                  // 把中断里排的事件逐个分发
  if (batteryLow()) bus.publish(Event{Topic::LowBattery, readMv()});  // 主循环里：立即分发
}
```

- 订阅者按订阅顺序调用，在调用 publish() / dispatch() 的地方执行，不在中断里。
- post() 背后是 IsrQueue：只能有一个地方调用（一个中断或一个任务）。主循环和订阅者里用 publish()。
- 订阅者里可以 publish()（嵌套分发）、unsubscribe()（包括退订自己）。分发过程中新订阅的，是否收到正在分发的这个事件不确定。
- context 原样传给订阅者，用来把对象指针交给普通函数：bus.subscribe(onEvent, &display)。

### `template <class E, uint8_t MaxSubscribers = 4, uint8_t QueueSize = 8> class EventBus`

- `typedef void (*Handler)(const E& event, void* context)`
- `bool subscribe(Handler handler, void* context = nullptr)`：订阅；位置满了、handler 为空或同一组 (handler, context) 已订阅时返回 false
- `bool unsubscribe(Handler handler, void* context = nullptr)`：退订；没订阅过返回 false
- `uint8_t publish(const E& event)`：立即把事件交给所有订阅者，返回调用了几个
- `bool post(const E& event)`：中断或另一个任务里：事件排队，等 dispatch() 分发。队列满了返回 false
- `uint8_t dispatch()`：主循环里：分发排队的事件，返回分发了几个。只处理调用时已经在队列里的，中断一直在发也不会让这里停不下来
- `uint8_t takeDropped()`：上次调用以来因为队列满而丢掉的事件数（超过 255 时按 256 取模）
- `uint8_t pending() const`
- `uint8_t subscribers() const`

## wyvern_weather.h

温湿度、气压的常用换算：露点、绝对湿度、体感温度（酷热指数）、海拔与海平面气压。

```cpp
float dew = wyvern::dewPointC(sensor.celsius(), sensor.humidity());
if (wallCelsius < dew + 1.0f) Serial.println("墙面快要结露");
float feels = wyvern::heatIndexC(25.0f, 80.0f);
float msl = wyvern::seaLevelHpa(bme.readPressure() / 100.0f, 120.0f);  // 所在海拔 120 m
```

- 输入是 NaN（传感器还没读到）时结果是 NaN，不会把无效读数算成看似正常的值；露点和绝对湿度在湿度不大于 0 时也是 NaN（对数没有定义）。
- 露点、绝对湿度用 Magnus 公式（Sonntag 1990 系数），-45～60 °C 内露点误差约 0.35 °C。
- 体感温度按美国国家气象局（NWS）的酷热指数算法：先用简式，结果在 26.7 °C（80 °F）以上时改用 Rothfusz 回归式并做低湿、高湿修正。只适用于炎热天气，低温时结果接近气温本身。
- 海拔和海平面气压按国际标准大气的气压高度公式，适合几千米以内；天气变化会让同一地点的读数差几十米，要准确海拔就用当地气象站给的海平面气压。

- `inline float dewPointC(float celsius, float humidity)`：露点（°C）：空气降到这个温度就会结露
- `inline float absoluteHumidity(float celsius, float humidity)`：绝对湿度（g/m³）：每立方米空气里的水汽质量，比较室内外湿度、判断开窗能不能除湿时用
- `inline float heatIndexC(float celsius, float humidity)`：体感温度（°C），即酷热指数
- `inline float altitudeM(float hpa, float seaLevel = 1013.25f)`：按气压估算海拔（m）。seaLevel 是当地当时的海平面气压（hPa），不知道时用标准大气的 1013.25
- `inline float seaLevelHpa(float hpa, float altitudeMeters)`：把所在海拔测到的气压换算成海平面气压（hPa），天气预报和气象站报的都是这个值

## wyvern_i2c.h

I2C 工具：读写设备的小函数、按周期测量的传感器的公共流程（I2cSensor），总线卡死时恢复，扫描设备地址。

```cpp
void setup() {
  if (!wyvern::i2cRecoverBus(SDA, SCL)) Serial.println("[i2c] 总线恢复失败，检查接线和上拉");
  Wire.begin();
  uint8_t found[8];
  uint8_t n = wyvern::i2cScan(Wire, found, sizeof(found));
  uint16_t config;
  if (wyvern::i2cReadReg16(Wire, 0x40, 0x00, config)) Serial.println(config, HEX);
}
```

- 读写函数、i2cScan 和 I2cSensor 都是模板：传 Wire、Wire1 或任何有 beginTransmission / write / endTransmission / requestFrom / available / read 的对象。本头文件不包含 Wire.h，不用 I2C 的草图不会因此多编译 Wire 库；电脑上测试时传一个模拟总线。
- 卡死的原因：主控在一次读的中途复位（重新上电、看门狗、烧录），从机还在等时钟，一直把 SDA 拉低。这时 Wire 的所有操作都会失败或超时，从机本身不复位就不会好。
- i2cRecoverBus() 按 I2C 规范的做法：在 SCL 上最多打 9 个时钟让从机把剩下的位送完，SDA 释放后再发一个 STOP。要在 Wire.begin() 之前调用（或先 Wire.end()），因为它直接操作这两个引脚。引脚按开漏方式驱动：拉低时输出低电平，释放时切回带上拉的输入，不会把总线推高。

I2cSensor 是按周期测量的传感器驱动的公共流程：初始化 → 发测量命令 → 等转换 → 读结果，一步一步推进，不阻塞。wyvern_humidity.h、wyvern_bme280.h、wyvern_bh1750.h、wyvern_ina219.h 里的驱动都继承它，用法都一样：

```cpp
wyvern::Sht4x sht;
void setup() { Wire.begin(); sht.begin(Wire, millis()); }
void loop() {
  if (sht.update(Wire, millis())) Serial.println(sht.celsius());
  if (!sht.ok()) { /* 没接、掉线或连续读错 */ }
}
```

- update() 每轮 loop 调用，一次最多做一步总线操作（几百微秒），读到新数据的那一轮返回 true。测量按周期进行，周期从发命令的时刻算起，不会因为等转换越拖越长。
- begin() 可以不调用：update() 第一次就会初始化。设备没接或初始化失败时，每个周期重试一次；连续失败 3 次（不应答、校验错、一直忙）后重新初始化，传感器断电重启后会自己恢复。
- 读失败时数值保持上一次的，ok() 变成 false；errors() 是累计失败次数，可以放进状态报告。
- 深度睡眠唤醒后测一次就睡这类用法：begin() 之后调用 measureNow(sensor, Wire)，阻塞到读完（BME280 单倍过采样约 10 ms），返回是否读到。
- 自己写驱动：继承 I2cSensor<自己的类>，构造时传地址和周期，再实现下面四个函数，初始化、周期测量、等转换、失败重试和掉线重连都不用再写。这四个函数可以是 private，加一行 friend class wyvern::I2cSensor<自己的类>;

```cpp
template <class W> bool init(W& wire, uint16_t& settleMs);  // 复位、写配置；settleMs 是到第一次测量要等多久
template <class W> bool start(W& wire);                     // 发测量命令
uint16_t conversionMs() const;                              // 发命令后多久能读
template <class W> SensorRead read(W& wire);                // 读结果、校验、换算
```

- 初始化要分几步、每步之间要等（比如 SCD4x 停止测量后要等 500 ms）：init() 改为返回 SensorRead，Busy 表示这一步做完了、settleMs 后再调用一次，Done 表示全部完成，Failed 下个周期从头再来。做到第几步用 initStep() / setInitStep() 记，begin() 和失败后基类会清零。
- read() 返回 Busy 时基类默认每 5 ms 再读一次，最多 10 次。设备要等得更久，或者一次读要分几步（先问数据好了没有、再读数据），在构造函数里调用 setBusyRetry(间隔, 次数)。
- 传感器按自己的节拍出数据（SCD4x）：调用 setPeriodFromRead(true)，周期改为从拿到数据的时刻算起，每次和传感器重新对齐，两边时钟有偏差也不会越差越多；setMinPeriod() 限制 setPeriod() 的下限。

- `template <class TwoWireT> bool i2cProbe(TwoWireT& wire, uint8_t address)`：设备是否应答这个地址
- `template <class TwoWireT> bool i2cWrite(TwoWireT& wire, uint8_t address, const uint8_t* data, uint8_t len)`：写 len 个字节（一次传输，结尾发 STOP）。地址和每个字节都应答才返回 true
- `template <class TwoWireT> bool i2cRead(TwoWireT& wire, uint8_t address, uint8_t* buf, uint8_t len)`：读 len 个字节。设备给的字节数不对时返回 false，多出来的字节读掉丢弃
- `template <class TwoWireT> bool i2cReadRegs(TwoWireT& wire, uint8_t address, uint8_t reg, uint8_t* buf, uint8_t len)`：从寄存器 reg 起连续读 len 个字节（先写寄存器地址，再读）。BME280 这类地址自动递增的芯片一次读完一组寄存器
- `template <class TwoWireT> bool i2cWriteReg8(TwoWireT& wire, uint8_t address, uint8_t reg, uint8_t value)`
- `template <class TwoWireT> bool i2cReadReg16(TwoWireT& wire, uint8_t address, uint8_t reg, uint16_t& value)`：16 位寄存器（高字节在前，INA219、INA226 等）
- `template <class TwoWireT> bool i2cWriteReg16(TwoWireT& wire, uint8_t address, uint8_t reg, uint16_t value)`
- `template <class TwoWireT> uint8_t i2cScan(TwoWireT& wire, uint8_t* found = nullptr, uint8_t capacity = 0)`：扫描 7 位地址 0x08~0x77（0x00~0x07、0x78~0x7F 是保留地址），应答的地址按从小到大写进 found，最多写 capacity 个；返回应答的设备总数（可能比 capacity 多）

### `enum class SensorRead : uint8_t`

驱动读结果的三种情况：读到了、设备还在转换（过几毫秒再读）、失败（不应答或校验错）

- `Done`
- `Busy`
- `Failed`

### `template <class Derived> class I2cSensor`

按周期测量的 I2C 传感器驱动的公共流程，用法和自己写驱动的方法见本文件开头

- `template <class TwoWireT> bool begin(TwoWireT& wire, uint32_t now = 0)`：立即初始化一次（分步初始化的驱动只做第一步，其余由 update() 推进），返回设备是否应答。失败时 update() 会继续按周期重试
- `template <class TwoWireT> bool update(TwoWireT& wire, uint32_t now)`：每轮 loop 调用，读到新数据的那一轮返回 true
- `bool ok() const`：有过读数，且最近没有连续失败 3 次
- `uint32_t errors() const`：累计失败次数（初始化、发命令、读结果）
- `uint8_t consecutiveErrors() const`
- `uint8_t address() const`
- `uint32_t period() const`
- `void startNow()`：下一次 update() 立即开始测量，不等周期。正在初始化、初始化后的稳定时间里、正在测量时不影响；和上一次总线操作至少隔 1 ms
- `void setPeriod(uint32_t ms)`：改测量周期，下一次测量起生效。不会短于驱动规定的下限（比如 SCD4x 不能比传感器的节拍短）

- `template <class Sensor, class TwoWireT> bool measureNow(Sensor& sensor, TwoWireT& wire, uint32_t timeoutMs = 1000)`（需要 Arduino）：同步测一次：立即开始一次测量，等转换完读回，期间阻塞（每毫秒查一次）。深度睡眠唤醒后测一次就睡、或者本来就隔几秒才读一次、不在乎卡十几毫秒的程序用；读数照常从驱动的取值函数拿。返回是否读到（失败或超时为 false）
- `inline bool i2cRecoverBus(uint8_t sda, uint8_t scl, uint8_t halfPeriodUs = 5)`（需要 Arduino）：让卡住的 I2C 总线恢复空闲。返回 true 表示 SDA、SCL 都已是高电平。halfPeriodUs 是时钟半周期，默认 5 µs（约 100 kHz）。SCL 一直被拉低（短路、从机死锁）时返回 false

## wyvern_humidity.h

温湿度传感器：Sensirion SHT4x（SHT40、SHT41、SHT43、SHT45）、SHT3x（SHT30、SHT31、SHT35），Aosong AHT20（含 AHT21、AHT25、DHT20）。不阻塞，读数带 CRC 校验，掉线后自己恢复。

```cpp
wyvern::Sht4x sensor;          // 或 wyvern::Sht3x sensor; / wyvern::Aht20 sensor;
void setup() {
  Wire.begin();
  if (!sensor.begin(Wire, millis())) Serial.println("没找到温湿度传感器");
}
void loop() {
  if (sensor.update(Wire, millis())) {
    Serial.print(sensor.celsius(), 1);
    Serial.print(" °C  ");
    Serial.println(sensor.humidity(), 1);
  }
}
```

- 流程、失败重试、ok() / errors() 见 wyvern_i2c.h 的 I2cSensor。默认每秒测一次，构造时可改。
- 地址：SHT4x 默认 0x44（型号带 B 的是 0x45）；SHT3x 0x44，ADDR 脚接高电平时 0x45；AHT20 固定 0x38。
- 精度档：SHT4x 高 / 中 / 低档转换最长约 8.3 / 4.5 / 1.6 ms，SHT3x 约 15.5 / 6.5 / 4.5 ms，档位越低噪声越大、功耗越小。AHT20 没有档位，一次约 80 ms。
- 湿度限制在 0～100 %RH：SHT4x 按换算公式可能算出略超出的值，Sensirion 建议截到这个范围。
- 露点、体感温度这些换算在 wyvern_weather.h。
- sensirionWords() 和各型号的换算函数是纯逻辑，可以单独用来解码别的方式读来的数据。

- `inline bool sensirionWords(const uint8_t* b, uint16_t& first, uint16_t& second)`：Sensirion 的 6 字节测量结果：两个 16 位数（高字节在前），各跟 1 字节 CRC-8。两个 CRC 都对才返回 true
- `inline float sensirionCelsius(uint16_t raw)`：SHT3x、SHT4x 温度原始值换算 °C
- `inline float sht4xHumidity(uint16_t raw)`：SHT4x 湿度原始值换算 %RH（截到 0～100）
- `inline float sht3xHumidity(uint16_t raw)`：SHT3x 湿度原始值换算 %RH
- `inline bool aht20Decode(const uint8_t* b, float& celsius, float& humidity)`：AHT20 的 7 字节结果（状态、湿度 20 位、温度 20 位、CRC）：CRC 对时换算并返回 true。不检查忙标志

### `enum class HumidityPrecision : uint8_t`

精度档（SHT4x、SHT3x 通用）

- `High`
- `Medium`
- `Low`

### `class Sht4x : public I2cSensor<Sht4x>`

- `explicit Sht4x(uint8_t address = 0x44, HumidityPrecision precision = HumidityPrecision::High, uint32_t periodMs = 1000)`
- `float celsius() const`：最近一次读数；还没读到时是 NaN
- `float humidity() const`

### `class Sht3x : public I2cSensor<Sht3x>`

- `explicit Sht3x(uint8_t address = 0x44, HumidityPrecision precision = HumidityPrecision::High, uint32_t periodMs = 1000)`
- `float celsius() const`
- `float humidity() const`

### `class Aht20 : public I2cSensor<Aht20>`

- `explicit Aht20(uint8_t address = 0x38, uint32_t periodMs = 1000)`
- `float celsius() const`
- `float humidity() const`

## wyvern_bme280.h

Bosch BME280（温度、湿度、气压）和 BMP280（温度、气压）。不阻塞，掉线或断电重启后自己恢复。

```cpp
wyvern::Bme280 env;                     // 默认地址 0x76，每秒测一次
void setup() { Wire.begin(); env.begin(Wire, millis()); }
void loop() {
  if (env.update(Wire, millis())) {
    Serial.print(env.celsius(), 2);
    Serial.print(" °C  ");
    Serial.print(env.humidity(), 1);    // BMP280 没有湿度，是 NaN
    Serial.print(" %  ");
    Serial.print(env.hpa(), 2);
    Serial.println(" hPa");
  }
}
```

- 地址：SDO 脚接地 0x76（多数模块的默认），接高电平 0x77。开机读芯片 ID 自动区分 BME280 和 BMP280。
- 用强制模式：每个周期发一次测量命令，测完芯片自己回到睡眠，自热最小。这是 Bosch 数据手册给气象监测推荐的用法（过采样 ×1、不开滤波），过采样可在构造时调高，噪声更小、测量更久（×16 时约 113 ms）。
- 补偿按数据手册的整数算法（气压用 64 位），和 Bosch 官方驱动对照过：温度最多差 0.02 °C、气压 0.1 Pa 以内（官方驱动把移位改成了除法，负数时舍入方向不同）。另外做了范围检查：读数是“跳过测量”的标记（传感器断电重启后配置丢了），或算出的温度超出 ±200 °C（数据坏了），都按读失败处理，连续 3 次后重新初始化、重写配置。
- 初始化要读 33 字节校准数据，那一步约 4 ms（100 kHz 总线），之后每步都在 1 ms 以内。
- 流程、失败重试、ok() / errors() 见 wyvern_i2c.h 的 I2cSensor；海拔、海平面气压换算见 wyvern_weather.h。

### `struct Bme280Calibration`

出厂校准参数（每颗芯片不同，开机从芯片里读）

- `uint16_t t1`
- `int16_t t2, t3`
- `uint16_t p1`
- `int16_t p2, p3, p4, p5, p6, p7, p8, p9`
- `uint8_t h1`
- `int16_t h2`
- `uint8_t h3`
- `int16_t h4, h5`
- `int8_t h6`
- `void parseTempPressure(const uint8_t* b)`：寄存器 0x88 起的 26 字节：温度、气压的参数和 h1
- `void parseHumidity(const uint8_t* b)`：寄存器 0xE1 起的 7 字节：湿度参数（只有 BME280 有）。h4、h5 是 12 位有符号数，共用中间那个字节

- `inline bool bme280Temperature(const Bme280Calibration& c, int32_t adcT, int32_t& centiCelsius, int32_t& tFine)`：温度补偿：centiCelsius 是 0.01 °C，tFine 供气压、湿度补偿用。温度超出 ±200 °C（数据坏了）返回 false
- `inline bool bme280Pressure(const Bme280Calibration& c, int32_t adcP, int32_t tFine, uint32_t& pascalQ8)`：气压补偿：pascalQ8 是 Pa × 256。中间值超出真实芯片可能的范围（校准数据坏了）返回 false
- `inline uint32_t bme280Humidity(const Bme280Calibration& c, int32_t adcH, int32_t tFine)`：湿度补偿：返回 %RH × 1024（0～100 %）

### `class Bme280 : public I2cSensor<Bme280>`

- `explicit Bme280(uint8_t address = 0x76, uint32_t periodMs = 1000, Oversampling oversampling = Oversampling::X1)`
- `float celsius() const`：最近一次读数；还没读到、或 BMP280 的湿度是 NaN
- `float humidity() const`
- `float hpa() const`
- `void setPressureEnabled(bool on)`：不测气压：省一路转换（单倍过采样时一次测量从约 9.3 ms 缩到 6.4 ms），hpa() 为 NaN。下一次测量起生效
- `bool hasHumidity() const`：芯片是 BME280（有湿度）；初始化之前和 BMP280 都是 false
- `const Bme280Calibration& calibration() const`

#### `enum class Oversampling : uint8_t`

过采样倍数（温度、气压、湿度用同一档）

- `X1`
- `X2`
- `X4`
- `X8`
- `X16`

## wyvern_bh1750.h

BH1750 环境光传感器（GY-30、GY-302 模块），单位勒克斯。不阻塞，掉线后自己恢复。

```cpp
wyvern::Bh1750 light;                      // 默认地址 0x23，1 lx 分辨率，每秒测一次
void setup() { Wire.begin(); light.begin(Wire, millis()); }
void loop() {
  if (light.update(Wire, millis())) Serial.println(light.lux());
}
```

- 地址：ADDR 脚接地或悬空 0x23，接高电平 0x5C。
- 每次测量用单次模式：测完传感器自己进入掉电状态（约 1 µA），下一个周期再唤醒测一次。
- 分辨率：High 1 lx、High2 0.5 lx（最长约 180 ms），Low 4 lx（最长约 24 ms）。
- setMeasurementTime() 改测量时间寄存器（31～254，默认 69）：调大在暗处更灵敏，测量时间和上限照比例变化（254 时最长约 660 ms、上限约 1.5 万 lx）；调小可测到约 12 万 lx 的直射阳光。换算已经按它修正。
- 流程、失败重试、ok() / errors() 见 wyvern_i2c.h 的 I2cSensor。

### `class Bh1750 : public I2cSensor<Bh1750>`

- `explicit Bh1750(uint8_t address = 0x23, Resolution resolution = Resolution::High, uint32_t periodMs = 1000)`
- `bool setMeasurementTime(uint8_t mtreg)`：31～254，超出范围返回 false、不改。正在进行的测量照旧按原来的值换算，之后重新初始化写进传感器
- `uint8_t measurementTime() const`
- `float lux() const`：最近一次读数（lx）；还没读到时是 NaN
- `static float toLux(uint16_t raw, uint8_t mtreg, Resolution resolution)`：原始读数换算 lx：raw / 1.2 × 69 / mtreg，High2 再除以 2

#### `enum class Resolution : uint8_t`

- `High`
- `High2`
- `Low`

## wyvern_ina219.h

INA219 电流 / 电压 / 功率监测（常见的 GY-219 模块，板载 0.1 Ω 采样电阻）。不阻塞，掉线后自己恢复。

```cpp
wyvern::Ina219 power;                      // 默认地址 0x40、0.1 Ω、±320 mV 量程，每 100 ms 读一次
void setup() { Wire.begin(); power.begin(Wire, millis()); }
void loop() {
  if (power.update(Wire, millis())) {
    Serial.print(power.busVolts(), 2);
    Serial.print(" V  ");
    Serial.print(power.milliamps(), 1);
    Serial.println(" mA");
  }
}
```

- 地址 0x40～0x4F，由 A0、A1 两个脚决定（都接地是 0x40）。
- 芯片连续转换，驱动只读采样电阻电压和总线电压两个寄存器，电流、功率按采样电阻阻值自己算，不用芯片的校准寄存器；换采样电阻时改构造参数即可。
- 量程是采样电阻上的最大电压：±40、80、160、320 mV。0.1 Ω 时依次对应 0.4、0.8、1.6、3.2 A。超出量程时读数停在满量程，saturated() 为 true。电流有正负，方向按 VIN+ → VIN- 为正。
- samples 是每次转换平均的次数（1～128，向下取到 2 的幂），越大越平滑；每路转换约 0.53 ms × samples。
- 总线电压是 VIN- 对地的电压（负载两端），量程 0～26 V（芯片上限，寄存器可读到 32 V）。
- 流程、失败重试、ok() / errors() 见 wyvern_i2c.h 的 I2cSensor。

### `class Ina219 : public I2cSensor<Ina219>`

- `explicit Ina219(uint8_t address = 0x40, float shuntOhms = 0.1f, Range range = Range::Shunt320mV, uint8_t samples = 1, uint32_t periodMs = 100)`
- `float busVolts() const`：总线电压（V）、采样电阻电压（mV）、电流（mA）、功率（mW）；还没读到时是 NaN
- `float shuntMillivolts() const`
- `float milliamps() const`
- `float milliwatts() const`
- `bool saturated() const`：最近一次读数达到量程上限（实际电流可能更大）
- `uint16_t configValue() const`：写进配置寄存器的值：32 V 总线量程、所选的采样电阻量程、两路平均次数、连续转换
- `static float shuntRegToMillivolts(uint16_t reg)`：寄存器换算：采样电阻电压寄存器（有符号，LSB 10 µV）→ mV；总线电压寄存器（高 13 位，LSB 4 mV）→ V
- `static float busRegToVolts(uint16_t reg)`

#### `enum class Range : uint8_t`

- `Shunt40mV`
- `Shunt80mV`
- `Shunt160mV`
- `Shunt320mV`

## wyvern_scd4x.h

Sensirion SCD40 / SCD41 二氧化碳传感器（光声原理，同时给出温度和湿度），I2C 地址固定 0x62。不阻塞。

```cpp
wyvern::Scd4x co2;  // 周期测量，约 5 秒一个读数
void setup() { Wire.begin(); co2.begin(Wire, millis()); }
void loop() {
  if (co2.update(Wire, millis())) {
    Serial.print(co2.ppm());
    Serial.println(" ppm");
  }
}
```

- 三种模式：Periodic（约 5 秒一次，默认）、LowPower（约 30 秒一次，省电）、SingleShot（只有 SCD41：每个周期测一次、测完空闲，周期由构造参数给，最短 5 秒）。
- 传感器按自己的节拍出数据。驱动先问数据好了没有再读，不会读到 NACK；周期比传感器的节拍略短，每次拿到数据后重新对齐，两边时钟有偏差也不会漏读或越等越久。
- 初始化分几步：停止测量（等 500 ms）、重新加载设置、读序列号校验、写配置、开始测量，由 update() 一步步推进，不卡 loop()。第一个读数在开始测量约 5 秒后。SCD41 若被别的程序设成了睡眠，第一次初始化会失败并发唤醒命令，下一个周期再初始化就好。
- setAmbientPressure(hPa)：传当前气压（比如 BME280 的读数）做压力补偿，测量中随时可以调用，读完下一个数据时写给传感器。没有气压计时用 setAltitude() 按海拔补偿。气压偏离 1013 hPa 越多，补偿越重要。
- setTemperatureOffset()：传感器自身和外壳发热会让温度读数偏高，出厂默认按 4 °C 补偿。这个值只影响温度和湿度读数，不影响 CO2。
- 自动自校准（ASC）出厂开启：它假定传感器累计运行的每一周里，至少有一次连续运行 4 小时以上、期间接触到室外新鲜空气（约 400 ppm）。长期放在不通风的地方（大棚、密闭箱）要用 setAutoCalibration(false) 关掉。
- 改温度补偿、海拔、ASC 会让驱动重新初始化一次（这些命令只能在传感器空闲时发），设置不写入传感器的 EEPROM，断电后由驱动重新写。
- scd4xDecode() 是纯逻辑，可以单独用来解码别的方式读来的 9 字节数据。

- `inline bool scd4xDecode(const uint8_t* b, uint16_t& ppm, float& celsius, float& humidity)`：read_measurement 的 9 字节：CO2、温度、湿度三个 16 位数（高字节在前），各跟 1 字节 CRC-8。三个 CRC 都对才返回 true

### `class Scd4x : public I2cSensor<Scd4x>`

SCD40 / SCD41，用法见文件开头

- `explicit Scd4x(Mode mode = Mode::Periodic, uint32_t periodMs = 60000)`：periodMs 只在 SingleShot 模式下用（最短 5000）；另外两种模式的节拍由传感器决定 begin() 只做初始化的第一步（停止测量），返回传感器是否应答，后面几步由 update() 推进。setPeriod()：单次测量模式最短 5 秒；另外两种模式可以比传感器的节拍长（每次读最新的一个数据），不能比默认值（4.5 秒、28.5 秒）短
- `uint16_t ppm() const`
- `float celsius() const`
- `float humidity() const`
- `uint64_t serialNumber() const`：48 位序列号，初始化时读出（CRC 校验过），没读到时是 0
- `Mode mode() const`
- `void setAmbientPressure(float hpa)`：当前气压（hPa，700～1200），读完下一个数据时写给传感器；NaN 或超出范围时忽略
- `void setAltitude(uint16_t meters)`：安装地点的海拔（米，0～3000）。设了 setAmbientPressure() 之后以气压为准
- `void setTemperatureOffset(float celsius)`：温度补偿（°C，0～20），出厂默认 4
- `void setAutoCalibration(bool on)`

#### `enum class Mode : uint8_t`

- `Periodic`
- `LowPower`
- `SingleShot`

## wyvern_ads1115.h

TI ADS1115 16 位模数转换器（4 路单端或 2 路差分，内置可编程增益），I2C。不阻塞。

```cpp
wyvern::Ads1115 adc(0x48, wyvern::Ads1115::Range::V4_096);
void setup() {
  Wire.begin();
  adc.useInput(wyvern::Ads1115::Input::Ain0);
  adc.useInput(wyvern::Ads1115::Input::Ain1);
  adc.begin(Wire, millis());
}
void loop() {
  if (adc.update(Wire, millis())) Serial.println(adc.volts(wyvern::Ads1115::Input::Ain0), 4);
}
```

- 每个周期把 useInput() 选中的输入按顺序各转换一次（单次转换模式，转换完自动掉电），全部转完的那一轮 update() 返回 true。默认只用 Ain0。
- 地址由 ADDR 脚决定：接 GND 0x48、VDD 0x49、SDA 0x4A、SCL 0x4B，一条总线最多 4 片。
- 量程（Range）是正负满量程电压，默认 ±2.048 V，数值越小分辨率越高（±0.256 V 档每个数 7.8 µV）。不管量程多大，输入引脚的电压都不能超出 GND - 0.3 V～VDD + 0.3 V：3.3 V 供电时选 ±4.096 V 档量 0～3.3 V，读数不会到满量程。单端输入只有正半边，可用 15 位。
- 采样率（Rate）越低噪声越小，默认 128 次每秒（一次约 8 ms）；内部振荡器有 ±10% 误差，等待时间按慢的算。
- 转换时间、量程都按 ADS1115。12 位的 ADS1015 寄存器相同但数据左对齐、采样率不同，这个驱动不支持。

### `class Ads1115 : public I2cSensor<Ads1115>`

ADS1115，用法见文件开头

- `explicit Ads1115(uint8_t address = 0x48, Range range = Range::V2_048, Rate rate = Rate::Sps128, uint32_t periodMs = 100)`
- `void useInput(Input in)`：把一个输入加进每个周期的转换列表（最多 8 种，按 Input 的顺序转换）
- `void clearInputs()`
- `int16_t raw(Input in) const`：最近一次的原始读数（-32768～32767），没用的输入是 0
- `float volts(Input in) const`：换算成伏特（按转换这个读数时的量程）
- `Range range() const`
- `Rate rate() const`
- `void setRange(Range r)`：改量程或采样率：这个周期照旧转换完，之后重新初始化，下个周期起生效
- `void setRate(Rate r)`
- `static float toVolts(int16_t raw, Range range)`
- `static uint16_t fullScaleMv(Range range)`
- `static uint16_t samplesPerSecond(Rate rate)`
- `uint16_t configValue(Input in) const`：配置寄存器的值：开始一次单次转换、选输入、量程、采样率（已生效的），比较器关闭

#### `enum class Input : uint8_t`

输入（多路选择器）：单端 AinN 对 GND，DiffXY 是 AINX - AINY

- `Diff01`
- `Diff03`
- `Diff13`
- `Diff23`
- `Ain0`
- `Ain1`
- `Ain2`
- `Ain3`

#### `enum class Range : uint8_t`

正负满量程电压

- `V6_144`
- `V4_096`
- `V2_048`
- `V1_024`
- `V0_512`
- `V0_256`

#### `enum class Rate : uint8_t`

每秒转换次数

- `Sps8`
- `Sps16`
- `Sps32`
- `Sps64`
- `Sps128`
- `Sps250`
- `Sps475`
- `Sps860`

## wyvern_analog.h

模拟输入：各平台 analogRead() 的默认满量程和参考电压，读数换算成毫伏，多次采样取平均。不同核心的默认值不一样（ESP32 是 12 位，大多数是 10 位；Uno 是 5V，其他多是 3.3V），草图里不用再按平台各写一份。

```cpp
int raw = analogRead(A0);
float ratio = raw / float(wyvern::kAnalogMax);         // 0..1
uint32_t mv = wyvern::readMilliVolts(A0, 16);           // 取 16 次平均，单位毫伏
```

- ESP32 的 readMilliVolts() 用核心带出厂校准的 analogReadMilliVolts()，比按满量程换算准，但量程取决于衰减设置（默认约 0~3.1V）。
- 调过 analogReadResolution() 或参考电压的，把实际的位数、参考电压传给 readMilliVolts()。
- 3.3V 供电的 AVR 板（Pro Mini 3.3V 等）参考电压是 3300，要自己传。
- ESP8266 的 A0 在芯片上量程是 0~1V；NodeMCU、Wemos D1 mini 板上有分压，按 3.3V 算。

- `const uint8_t kAnalogBits = 13`（需要 Arduino）：analogRead() 在核心默认设置下的位数和最大值
- `const uint8_t kAnalogBits = 12`（需要 Arduino）
- `const uint8_t kAnalogBits = 10`（需要 Arduino）：AVR、Uno R4、STM32、ESP8266、RP2040、mbed、SAMD 默认都是 10 位
- `const uint16_t kAnalogMax = static_cast<uint16_t>((1u << kAnalogBits) - 1u)`（需要 Arduino）
- `const uint16_t kAnalogRefMilliVolts = 5000`（需要 Arduino）：默认参考电压（毫伏）：5V 的 AVR 板和 Uno R4 是 5000，其他是 3300
- `const uint16_t kAnalogRefMilliVolts = 3300`（需要 Arduino）
- `inline uint32_t readMilliVolts(uint8_t pin, uint8_t samples = 1, uint16_t refMilliVolts = kAnalogRefMilliVolts, uint8_t bits = kAnalogBits)`（需要 Arduino）：读 samples 次取平均，换算成毫伏

## wyvern_button.h

按键：消抖后识别单击、双击、长按和长按连发。

ButtonLogic 是纯逻辑（喂“是否按下”和时间，吐事件），可在电脑上测试；Button 在它外面包了一层引脚读取，默认按键接 GND、用内部上拉（按下为低电平）。

```cpp
wyvern::Button btn(4);
void setup() { btn.begin(); }
void loop() {
  switch (btn.update(millis())) {
    case wyvern::ButtonLogic::Click: ...; break;
    case wyvern::ButtonLogic::LongPress: ...; break;
    default: break;
  }
}
```

### `class ButtonLogic`

- `explicit ButtonLogic(uint16_t debounceMs = 20, uint16_t doubleClickMs = 0, uint16_t longPressMs = 800, uint16_t repeatMs = 0)`：debounceMs：消抖时间；doubleClickMs：两次单击的最大间隔，0 = 不识别双击（单击无延迟）；longPressMs：长按门槛，0 = 不识别长按；repeatMs：长按后的连发间隔，0 = 不连发
- `Event update(bool down, uint32_t now)`：每次 loop() 调用。一次最多返回一个事件
- `bool pressed() const`
- `uint32_t heldMs(uint32_t now) const`：当前这次按住了多久（没按住为 0）
- `void reset(bool down, uint32_t now = 0)`：把 down 当作当前的稳定状态，清掉未报的单击。setup() 里用当前读数调用：开机时已经按着的键不报 Pressed，也不会在松开时算一次单击或在按满时算长按

#### `enum Event : uint8_t`

- `None`
- `Pressed`：刚按下（消抖后）
- `Released`：松开；识别双击时，单击要等双击窗口过去才报 Click
- `Click`：单击。doubleClickMs 为 0 时在松开那一刻报，代替 Released
- `DoubleClick`：第二次松开时报
- `LongPress`：按住达到 longPressMs，只报一次；之后松开只报 Released，不再算单击
- `Repeat`：长按后每隔 repeatMs 报一次（repeatMs 为 0 时不报），用来连续调数值

### `class Button : public ButtonLogic`（需要 Arduino）

- `explicit Button(uint8_t pin, bool activeLow = true, bool pullup = true, uint16_t debounceMs = 20, uint16_t doubleClickMs = 0, uint16_t longPressMs = 800, uint16_t repeatMs = 0)`：activeLow：按下时为低电平（按键接 GND，最常见）；pullup：用芯片内部上拉，外面不用接电阻
- `void begin()`
- `Event update(uint32_t now)`

## wyvern_keypad.h

矩阵键盘：4×4、3×4 薄膜键盘或自己焊的按键矩阵。逐行扫描、消抖，按下和松开都排进事件队列，不会漏键。

```cpp
const uint8_t kRows[] = {9, 8, 7, 6};
const uint8_t kCols[] = {5, 4, 3};
wyvern::Keypad<4, 3> keypad(kRows, kCols, "123456789*0#");  // 键位按行排列

void setup() { keypad.begin(); }
void loop() {
  keypad.update(millis());
  while (char k = keypad.getKey()) Serial.println(k);  // 只取按下
}
```

- 扫描时只有当前一行输出低电平，其余行是高阻输入，列用内部上拉；同一列同时按两个键也不会让两个输出脚短路。
- 消抖按整帧做：整个矩阵连续 debounceMs 没有变化才确认，适合手按的键盘；内存只要每行 4 个字节。
- 没有二极管的矩阵同时按下“成矩形”的三个键时，第四个角会被误读为按下（鬼键），这是电路决定的；需要组合键就给每个键串二极管。
- KeyMatrixLogic 只做消抖和事件，不碰引脚，可在电脑上测试，也能接 74HC165、I2C 扩展芯片读来的矩阵。

### `struct KeyEvent`

- `uint8_t row`
- `uint8_t col`
- `bool down`：true 按下，false 松开

### `template <uint8_t Rows, uint8_t Cols> class KeyMatrixLogic`

- `explicit KeyMatrixLogic(uint16_t debounceMs = 10)`
- `void setDebounce(uint16_t ms)`
- `bool update(const uint16_t* rows, uint32_t now)`：喂入一整帧扫描结果：rows[r] 的第 c 位为 1 表示 (r, c) 按下（超出列数的位忽略）。这次确认了新的按键变化时返回 true，事件已经排进队列
- `bool isPressed(uint8_t row, uint8_t col) const`：消抖后的状态
- `uint8_t pressedCount() const`
- `bool nextEvent(KeyEvent& e)`：按发生顺序取事件；没有时返回 false
- `uint8_t pending() const`
- `uint8_t takeDropped()`：队列满时丢掉的事件数（读后清零）
- `void clear()`：忘掉所有状态和事件（比如从睡眠醒来后）
- `static constexpr uint8_t rows()`
- `static constexpr uint8_t cols()`

### `template <uint8_t Rows, uint8_t Cols> class Keypad`（需要 Arduino）

- `Keypad(const uint8_t (&rowPins)[Rows], const uint8_t (&colPins)[Cols], const char* keymap = nullptr, uint16_t debounceMs = 10)`：keymap：Rows×Cols 个字符，按行排列；不需要字符时传 nullptr，用 nextEvent() 取行列号
- `void begin()`
- `bool update(uint32_t now)`：扫描一遍矩阵（每次 loop 调用）；确认了新的按键变化时返回 true
- `char getKey()`：下一个按下的键对应的字符（松开事件跳过）；没有时返回 0。构造时没给 keymap 也返回 0
- `bool nextEvent(KeyEvent& e)`
- `char keyAt(uint8_t row, uint8_t col) const`
- `bool isPressed(char key) const`：这个字符对应的键现在是否按着（需要 keymap）
- `KeyMatrixLogic<Rows, Cols>& logic()`
- `const KeyMatrixLogic<Rows, Cols>& logic() const`

## wyvern_quadrature.h

正交编码器：旋钮（EC11 等）、带 AB 相的电机编码器。

QuadratureDecoder 是纯逻辑：查表把 A、B 两相的电平变化换成 +1 / -1，抖动产生的非法跳变不计数。RotaryEncoder 在 A、B 两个引脚上都挂 CHANGE 中断（引脚不支持中断时由 update() 轮询），带定位手感的旋钮每“咔哒”一格通常是 4 个跳变，用 detents() 读格数。

```cpp
wyvern::RotaryEncoder knob(32, 33);
void setup() { knob.begin(); }
void loop() {
  knob.update();                       // 中断模式下什么也不做，可以一直调用
  int d = knob.readDetentDelta();      // 自上次读取以来转了几格，顺时针为正
}
```

### `class QuadratureDecoder`

- `int8_t update(bool a, bool b)`：喂入当前 A、B 电平，返回这一步的方向：+1、-1 或 0（没变化或非法跳变）
- `void reset(bool a, bool b)`
- `uint16_t errors() const`：两相同时跳变的次数：偶尔有是抖动，持续增长说明转太快或接线有问题

- `inline long countToDetents(long count, uint8_t stepsPerDetent)`：跳变数换成格数：向零取整，正反转对称

### `class RotaryEncoder`（需要 Arduino）

- `RotaryEncoder(uint8_t pinA, uint8_t pinB, uint8_t stepsPerDetent = 4)`：stepsPerDetent：每格跳变数，EC11 一般是 4；电机编码器按 1 用 count()。方向反了就把 A、B 引脚对调
- `bool begin(bool pullup = true)`：pullup：EC11 旋钮公共端接 GND 时用内部上拉（默认）；模块自带上拉电阻时可传 false。返回 true 表示两个引脚都用中断
- `void end()`：停用：解除中断、让出中断槽位，之后可以再 begin()
- `void update()`：轮询模式下每次 loop() 调用；中断模式下直接返回
- `long count() const`：累计跳变数（顺时针为正）
- `long detents() const`
- `int readDetentDelta()`：自上次调用以来转过的格数；不足一格的部分留到下次
- `void reset()`
- `bool interruptDriven() const`
- `uint16_t errors() const`
- `void handleInterrupt()`：中断入口（库内部使用）

## wyvern_stepper.h

步进电机：非阻塞，梯形加减速，走到目标位置正好停下。

StepPlanner 是纯逻辑：给它目标位置、最高速度、加速度，反复调用 poll(micros())，它告诉你此刻要不要走一步、往哪边走。可在电脑上测试，也可以接任何驱动方式。Stepper 在它外面包了两种常见接法：

- step/dir 驱动板（A4988、DRV8825、TMC2208 等）：Stepper::stepDir(STEP, DIR, EN)
- 四线单极（28BYJ-48 + ULN2003）：Stepper::fourWire(IN1, IN2, IN3, IN4)，默认半步，一圈约 4096 步

```cpp
wyvern::Stepper motor = wyvern::Stepper::fourWire(8, 9, 10, 11);
void setup() { motor.begin(); motor.setMaxSpeed(800); motor.setAcceleration(1500); motor.moveTo(4096); }
void loop() { motor.run(micros()); }  // loop 里不要有 delay，否则步子会被拖慢
```

速度规划：每走一步，速度平方增减 2a（匀加速运动 v² = v0² + 2as，s 以步为单位），剩余步数不超过刹车距离 v²/2a 时开始减速。加速度为 0 表示不加减速，直接以最高速度起停。

### `class StepPlanner`

- `void setMaxSpeed(float stepsPerSec)`：最高速度（步/秒），限制在 0.001~1000000；不大于 0 或 NaN 时取 1
- `void setAcceleration(float stepsPerSec2)`：加速度（步/秒²），0 = 不加减速
- `void moveTo(long target)`
- `void move(long delta)`
- `void stop()`：按当前加速度减速停下（不是急停）；没设加速度时立即停
- `void halt()`：急停：立刻停在当前位置，不减速（限位开关触发时用）。步进电机高速时急停可能丢步
- `void setPosition(long position)`：重新定义当前位置（例如回零后设为 0），速度清零
- `long position() const`
- `long target() const`
- `long distanceToGo() const`
- `float speed() const`：当前速度（步/秒），正数表示位置增大的方向
- `bool running() const`
- `int8_t poll(uint32_t nowUs)`：每次 loop() 调用，传 micros()。需要走一步时返回 +1 或 -1（已计入 position()），否则返回 0

### `class Stepper : public StepPlanner`（需要 Arduino）

- `static Stepper stepDir(uint8_t stepPin, uint8_t dirPin, uint8_t enablePin = 0xFF, bool invertDir = false)`：enablePin：A4988 / DRV8825 的 EN 脚（低电平使能），没接写 0xFF；invertDir：方向反了改成 true
- `static Stepper fourWire(uint8_t in1, uint8_t in2, uint8_t in3, uint8_t in4, bool halfStep = true)`：ULN2003 的 IN1~IN4 依次接这四个引脚；halfStep 为 false 时用双相整步（力矩大、步数减半）
- `void begin()`
- `bool run(uint32_t nowUs)`：走一步时返回 true。断电期间不走步、位置不变，重新上电后从静止加速继续走向目标
- `void enable(bool on)`：断电：step/dir 拉高 EN（驱动板释放电机）；四线把四个线圈都关掉。不动时断电省电、电机不发烫，但不保持位置
- `Mode mode() const`

#### `enum Mode : uint8_t`（需要 Arduino）

- `StepDir`
- `FourWireHalf`
- `FourWireFull`

## wyvern_settings.h

掉电保存的设置：把一个结构体（校准值、阈值、模式……）存进 EEPROM 或 Flash，带魔数、版本号、长度和 CRC32 校验。第一次上电、改了结构体、写到一半断电时都读不出有效数据，这时用默认值，不会读出乱码。

```cpp
struct Config { int16_t servoTrim; uint16_t obstacleCm; };
const Config kDefaults = {0, 25};
wyvern::Settings<Config> settings(1);  // 1 是 Config 的版本号：增删、改字段后加 1，旧数据就不会被误读
Config cfg;
void setup() { settings.begin(); settings.load(cfg, kDefaults); }
void onTrimChanged() { cfg.servoTrim = 5; settings.save(cfg); }  // 内容没变时不写，省 Flash 寿命
```

存储位置（编译时按平台选）：

- ESP32：Preferences（NVS），命名空间 "wyvern"，键名默认 "cfg"
- AVR、Arduino Uno R4（Renesas）：EEPROM 库，从 address 开始，只改写变化的字节（R4 上是 Flash 模拟的数据区）
- ESP8266、RP2040（Earle Philhower 核心）：EEPROM 库（Flash 模拟），save 时 commit
- STM32（STM32duino）：EEPROM 库的缓冲接口，整页读改写一次，而不是每个字节擦写一次
- 其他平台（Arduino mbed 等）：begin() 返回 false，load 一律给默认值

结构体只放定长的成员（整数、浮点、char 数组），不要放指针或 String。记录按本机内存布局原样保存，只在同一块板子上读回。

记录格式：魔数 "WYVS"（4 字节）、版本号（2 字节，小端）、长度（2 字节，小端）、数据、CRC32（4 字节，小端，覆盖前面全部字节，crc32 在 wyvern_crc.h）。纯逻辑部分（encodeSettings、decodeSettings）不依赖 Arduino，可在电脑上测试。

### `enum class SettingsStatus : uint8_t`

- `Ok`
- `Empty`：没有存过（全是 0xFF 或 0x00），第一次上电时正常
- `BadMagic`：这块地方存的是别的东西
- `BadVersion`：结构体版本号对不上（固件改了设置格式）
- `BadSize`：长度对不上
- `BadCrc`：数据损坏，比如写到一半断电
- `NoStorage`：这个平台没有可用的存储，或 begin() 没成功

- `inline const char* settingsStatusName(SettingsStatus s)`
- `const size_t kSettingsOverhead = 12`：头 8 字节 + CRC 4 字节
- `constexpr size_t settingsRecordSize(size_t payloadSize)`：一条记录占多少字节
- `inline size_t encodeSettings(uint16_t version, const void* payload, uint16_t size, uint8_t* out)`：把 payload 编成一条记录写进 out（至少 settingsRecordSize(size) 字节），返回记录长度
- `inline SettingsStatus decodeSettings(const uint8_t* rec, size_t recLen, uint16_t version, void* payload, uint16_t size)`：校验一条记录；通过时把数据拷进 payload，否则 payload 不动

### `template <class T> class Settings`（需要 Arduino）

- `static const size_t kRecordSize = settingsRecordSize(sizeof(T))`
- `explicit Settings(uint16_t version, uint16_t address = 0, const char* key = "cfg")`：version：T 的版本号；address：EEPROM 平台上的起始地址（多份设置时错开）；key：ESP32 上 NVS 的键名
- `bool begin(size_t eepromSize = 0)`：ESP8266、RP2040 要先申请模拟 EEPROM 的大小：多份设置时用 eepromSize 给出总字节数（默认刚好放下这一份）
- `SettingsStatus load(T& out, const T& defaults)`：读出设置；读不到有效记录时 out = defaults。返回值说明原因（Ok 以外都已经用了默认值）
- `bool save(const T& value)`：保存；和已存的内容完全相同时不写。成功（含无需写入）返回 true
- `bool erase()`：清掉已存的记录，下次 load 得到默认值
- `SettingsStatus status() const`：最近一次 load 的结果

## wyvern_relay.h

继电器、水泵、加热器这类开关量负载的保护和输出。

```cpp
wyvern::SwitchGuard pumpGuard(2000, 30000, 8000, 60000);  // 至少开 2 秒、关 30 秒，连续开满 8 秒强制停 1 分钟
wyvern::Relay pump(7, true);                              // 低电平触发的继电器模块
void setup() { pump.begin(); }
void loop() {
  uint32_t now = millis();
  if (tankEmpty()) pumpGuard.forceOff(now);              // 缺水：不等最短开启，马上关
  bool want = soilIsDry() && !tankEmpty();               // 控制逻辑（比如 Hysteresis）只管“想不想开”
  pump.set(pumpGuard.update(want, now));                 // 保护层决定实际开不开
}
```

SwitchGuard 是纯逻辑（不依赖 Arduino，电脑上测试），规则：

- 最短开启 minOnMs：开了之后至少保持这么久才响应“关”，避免继电器触点和电机频繁启停。
- 最短关闭 minOffMs：关了之后至少等这么久才能再开（压缩机回油、水泵散热、负载放电）。
- 最长连续开启 maxOnMs（0 表示不限）：开满就强制关，不管调用方还想不想开，也不管最短开启。这是传感器失灵时的兜底：湿度传感器脱落一直报“干”、温度探头掉出加热区一直报“冷”。强制关闭后至少休息 restMs（小于 minOffMs 时按 minOffMs），然后调用方还想开就再开，trips() 加一。调用方可以按 trips() 判断是不是一直在触发保护，报警或停机。
- forceOff()：急停、缺水、过温等情况立刻关，不受最短开启限制；之后照常遵守最短关闭。
- 刚启动时可以立刻打开。压缩机这类上电后也要先等一会的负载，在 setup() 里调用一次 holdOff(millis())。
- 时间由调用方传入，按无符号差值计算；update() 每轮调用，满足最短时间后锁存，millis() 回绕不影响。

Relay 只管引脚电平：activeLow 为 true 时低电平吸合（常见的光耦继电器模块就是这样）。begin() 先写“关”的电平再切成输出（AVR 等平台），切换的瞬间不会吸合一下。上电到 begin() 之间引脚是悬空的，要求上电绝对不动作的负载，在继电器输入端加上拉或下拉电阻。

### `class SwitchGuard`

- `SwitchGuard(uint32_t minOnMs, uint32_t minOffMs, uint32_t maxOnMs = 0, uint32_t restMs = 0)`
- `bool update(bool want, uint32_t now)`：每轮调用。want：控制逻辑此刻想不想开；返回实际应该输出的状态
- `void forceOff(uint32_t now)`：立刻关闭（急停、缺水、过温），不受最短开启限制，不算触发保护；之后照常遵守最短关闭。已经关着时什么也不改
- `void holdOff(uint32_t now)`：关闭，并从 now 起重新计最短关闭（已经关着也重新计；正在休息、剩余时间更长时保持休息）。上电后要先等一会的负载在 setup() 里调用；缺水期间每轮调用，加水后还要再等最短关闭
- `void reset()`：回到刚启动的状态：关着、可以立刻打开、触发次数清零
- `void setLimits(uint32_t minOnMs, uint32_t minOffMs, uint32_t maxOnMs = 0, uint32_t restMs = 0)`：运行中修改限制（比如从 ConfigTable 改了参数）；当前状态已经满足的最短时间不会重新计算
- `bool isOn() const`
- `bool tripped() const`：上一次关闭是因为开满了 maxOnMs（下次打开时清除）
- `uint32_t trips() const`：累计触发保护的次数
- `uint32_t stateMs(uint32_t now) const`：当前状态（开或关）持续了多久
- `uint32_t waitMs(uint32_t now) const`：还要等多久才允许切换状态（开着时是离最短开启满足，关着时是离最短关闭或休息结束）；0 表示现在就可以

### `class Relay`（需要 Arduino）

- `explicit Relay(uint8_t pin, bool activeLow = false)`
- `void begin()`：设为输出并输出“关”
- `void set(bool on)`：开或关（状态没变时不重复写引脚）
- `bool isOn() const`
- `uint8_t pin() const`

## wyvern_tone.h

蜂鸣器提示音：按键音、报警、开机曲，不用 delay()，主循环照常运行。

```cpp
static const wyvern::Note kOk[] = {{1047, 80}, {0, 40}, {1568, 120}};  // 两声上扬：频率 Hz、时长 ms，0 Hz 是停顿
wyvern::Buzzer buzzer(8);           // 无源蜂鸣器（要外部给频率）；有源蜂鸣器写 Buzzer(8, false)
void setup() { buzzer.begin(); }
void loop() {
  uint32_t now = millis();
  if (keyPressed()) buzzer.beep(2000, 30, now);
  if (unlocked()) buzzer.play(kOk, 3, now);
  buzzer.update(now);               // 每轮调用，到点切换下一个音
}
```

- 音符表要在播放期间一直有效（写成 static const 数组），播放器只保存指针。
- 新的 play() / beep() 立刻打断正在放的；repeat 为 0 时一直循环，直到 stop()。
- 无源蜂鸣器用核心的 tone() / noTone()。大部分核心同一时间只能在一个引脚上发 tone()；AVR 的 tone() 占用定时器 2，Uno 的 3、11 号脚就不能再用 analogWrite()。ESP32 核心 2.x 的 tone() 默认占 LEDC 通道 0，begin() 会从 PwmOut 的分配表里另找一个通道给它，互不冲突。
- 有源蜂鸣器（通电就响，自带振荡）只看频率是不是 0：非 0 时引脚输出“响”的电平。

TonePlayer 是纯逻辑（不依赖 Arduino，电脑上测试）：按时间推进音符，update() 返回“该输出的频率变了没有”。

### `struct Note`

一个音：hz 为 0 表示停顿

- `uint16_t hz`
- `uint16_t ms`

### `class TonePlayer`

- `void play(const Note* notes, uint8_t count, uint32_t now, uint8_t repeat = 1)`：从 now 开始播放 count 个音，放 repeat 遍（0 表示一直循环）
- `void stop()`
- `bool update(uint32_t now)`：每轮调用。返回 true 表示要输出的频率变了，新频率用 hz() 取（0 为静音）
- `uint16_t hz() const`：最近一次 update() 给出的频率
- `bool playing() const`

### `class Buzzer`（需要 Arduino）

- `explicit Buzzer(uint8_t pin, bool passive = true, bool activeLow = false)`：passive：无源蜂鸣器（用 tone() 给频率）；false 为有源蜂鸣器。activeLow 只对有源蜂鸣器有意义
- `void begin()`
- `void beep(uint16_t hz, uint16_t ms, uint32_t now)`：响一声：hz 频率，ms 时长
- `void play(const Note* notes, uint8_t count, uint32_t now, uint8_t repeat = 1)`：放一段音符（数组要一直有效），repeat 为 0 时一直循环
- `void stop()`
- `void update(uint32_t now)`：每轮调用
- `bool playing() const`
- `TonePlayer& player()`

## wyvern_modbus.h

Modbus RTU 主站：经 RS485 读写温湿度变送器、电能表、土壤传感器、继电器板这类从站设备。不阻塞：发起请求后主循环照常运行，poll() 每轮调用，回复收齐并校验完、或者超时，返回一次 true。

```cpp
wyvern::ModbusMaster<> bus(Serial1, 9600, 4);  // 串口、波特率（只用来算帧间隔）、RS485 模块的 DE/RE 脚
wyvern::Every every(2000);
void setup() { Serial1.begin(9600); bus.begin(); }
void loop() {
  if (every.due(millis()) && !bus.busy()) bus.readInput(1, 0x0001, 2);  // 从站 1，输入寄存器 1 起读 2 个
  if (bus.poll()) {
    if (bus.ok()) show(bus.reg(0), bus.reg(1));
    else Serial.println(wyvern::ModbusRtu::statusName(bus.status()));
  }
}
```

- 功能码：01 / 02 读线圈 / 离散输入，03 / 04 读保持 / 输入寄存器，05 写单个线圈，06 写单个寄存器，16（0x10）写多个寄存器。
- 同一时间只有一个请求，忙的时候发起新请求返回 false。从站地址 0 是广播：只能写，发完就算成功，从站不回复。
- 模板参数 MaxRegs 是一次最多读写的寄存器个数（默认 16），缓冲区 9 + 2 × MaxRegs 字节；读线圈 / 离散输入一次最多 16 × MaxRegs 个。
- 串口由草图自己 begin()（波特率、校验位、ESP32 的引脚各不相同）。构造时给的波特率只用来算 3.5 个字符的帧间隔和发送时长。
- 接了 DE 脚时，发送前拉高，flush() 等最后一个字节发完再拉低，这一段是阻塞的（9600 波特发 8 字节约 9 ms）；自动切换收发的 RS485 模块不接 DE 脚（传 -1），发送完全不阻塞。
- 寄存器按大端存（高字节先发）。32 位值占两个寄存器，高低字的先后各家设备不同，u32()、i32()、f32() 的 lowWordFirst 按设备手册选（比如 PZEM-004T 低字在前）。
- 回复开头的 0x00、0xFF 会跳过：有些 RS485 模块切换收发时会多出一个这样的字节，它们都不是合法的从站地址。

ModbusRtu 是纯逻辑（不依赖 Arduino，电脑上测试）：组帧、逐字节收回复、校验、超时。

### `class ModbusRtu`

- `static const uint8_t kIllegalFunction = 1`：常见异常码不支持这个功能码
- `static const uint8_t kIllegalAddress = 2`：寄存器地址不存在
- `static const uint8_t kIllegalValue = 3`：数值或个数不合法
- `static const uint8_t kDeviceFailure = 4`：从站内部故障
- `static const uint8_t kBroadcast = 0`
- `ModbusRtu(uint8_t* buf, uint8_t cap, uint16_t timeoutMs = 200)`：buf 至少 9 + 2 × 一次最多读写的寄存器个数；timeoutMs 从发送完毕算起
- `bool readCoils(uint8_t addr, uint16_t start, uint16_t count)`：发起请求：只组帧，由调用方发送后调用 sent()。参数不合法、缓冲区放不下或正忙时返回 false，什么都不改。
- `bool readDiscreteInputs(uint8_t addr, uint16_t start, uint16_t count)`
- `bool readHolding(uint8_t addr, uint16_t start, uint16_t count)`
- `bool readInput(uint8_t addr, uint16_t start, uint16_t count)`
- `bool writeCoil(uint8_t addr, uint16_t coil, bool on)`
- `bool writeRegister(uint8_t addr, uint16_t reg, uint16_t value)`
- `bool writeRegisters(uint8_t addr, uint16_t start, const uint16_t* values, uint16_t count)`
- `const uint8_t* frame() const`：要发送的帧（Pending 时有效）
- `uint8_t frameLength() const`
- `void sent(uint32_t now, uint16_t extraMs = 0)`：帧已发出。extraMs：调用时还没发完的部分要多久（不等 flush() 时传发送时长），算进超时
- `void feed(uint8_t b)`：收到的一个字节。不在等回复时忽略
- `bool update(uint32_t now)`：每轮调用：检查超时。请求结束（成功或失败）后返回一次 true
- `void cancel()`：放弃当前请求（比如换了串口参数），回到 Idle
- `Status status() const`
- `bool busy() const`
- `bool ok() const`
- `uint8_t exceptionCode() const`
- `uint8_t address() const`
- `uint16_t timeoutMs() const`
- `uint8_t function() const`
- `uint16_t count() const`：读请求成功时读到的个数（寄存器或位）；写请求、未成功时为 0
- `uint16_t reg(uint16_t i) const`：第 i 个寄存器（功能码 03 / 04 成功后有效，越界或没有数据时返回 0）
- `int16_t i16(uint16_t i) const`
- `uint32_t u32(uint16_t i, bool lowWordFirst = false) const`：第 i、i + 1 两个寄存器拼成的 32 位值；lowWordFirst 为 true 时第 i 个是低 16 位
- `int32_t i32(uint16_t i, bool lowWordFirst = false) const`
- `float f32(uint16_t i, bool lowWordFirst = false) const`：IEEE 754 单精度浮点（电能表常用）
- `bool bitAt(uint16_t i) const`：第 i 个线圈 / 离散输入（功能码 01 / 02 成功后有效）。不叫 bit()：AVR 的 Arduino.h 把 bit 定义成了宏
- `static const char* statusName(Status s)`：状态的英文短名，打日志用

#### `enum Status : uint8_t`

- `Idle`：还没有请求
- `Pending`：请求已组好，等发送
- `Waiting`：已发出，等回复
- `Ok`：成功；读到的数据用 reg() / bitAt() 取
- `Timeout`：超时没收齐（从站没接、地址不对、波特率或校验位不对）
- `CrcError`：收齐了但 CRC 不对（干扰、接线、终端电阻）
- `BadReply`：回复的地址、功能码、长度或回显和请求对不上
- `Exception`：从站回了异常码，用 exceptionCode() 取

### `template <uint8_t MaxRegs = 16> class ModbusMaster : public ModbusRtu`（需要 Arduino）

- `ModbusMaster(Stream& io, uint32_t baud, int dePin = -1, uint16_t timeoutMs = 200)`：io：已经 begin() 过的串口（HardwareSerial、SoftwareSerial 等任何 Stream）；dePin 为 -1 表示不控制收发方向
- `void begin()`
- `bool poll()`：每轮调用：到时间就发送、收字节、查超时。请求结束（成功或失败）后返回一次 true
- `int dePin() const`

## wyvern_pwm.h

跨平台 PWM 输出：同一套代码在 ESP32、STM32、ESP8266、RP2040、AVR 上都能设频率和分辨率。

- ESP32（Arduino 核心 3.x）：ledcAttach()，通道由核心自动分配
- ESP32（Arduino 核心 2.x）：ledcSetup() / ledcAttachPin()，通道由本库分配（0、2、4……），也可手动指定
- STM32（STM32duino）：analogWriteFrequency() / analogWriteResolution()（全局设置）
- ESP8266、RP2040（Earle Philhower 核心）：analogWriteFreq() / analogWriteRange()（全局设置）
- Arduino mbed 核心（Pico、Nano RP2040 Connect、Nano 33 BLE、Portenta）：每个引脚一个 mbed::PwmOut，频率和分辨率按引脚设置
- 其他（AVR、SAMD……）：analogWrite()，频率由核心决定，固定 8 位

2.x 核心下如果还用了其他占用 LEDC 通道的库（如 ESP32Servo），用 begin() 的 channel 参数错开。

### `class PwmOut`

- `bool begin(uint8_t pin, uint32_t freqHz = 20000, uint8_t bits = 8, int8_t channel = -1)`：freqHz：电机用 20000（超出人耳范围）；LED 用 1000 左右即可。bits：分辨率，1..16。channel：仅 ESP32 2.x 核心使用，-1 表示自动分配。返回 false 表示硬件资源不够。
- `void write(uint32_t duty)`：duty：0..maxDuty()
- `void write8(uint8_t duty)`：按 0..255 写入，内部换算到实际分辨率
- `uint32_t maxDuty() const`
- `uint32_t duty() const`
- `uint8_t pin() const`
- `bool ok() const`

## wyvern_hbridge.h

直流电机 H 桥驱动，两种常见接法：

- PWM + 方向（pwmDir）：TB6612FNG、L298N、BTS7960 半桥组合等。PWM 脚调速，IN1/IN2 决定方向，两路 IN 同为高电平 = 短路刹车。
- 双输入（inIn）：DRV8833、L9110S、MX1508、TB67H450、DRV8871 等。两个输入脚都接 PWM，一个调速、一个拉低决定方向，两路同为高 = 刹车。

set(duty) 的 duty 为 -255..255，正数前进，0 为刹车（停得比滑行准）；coast() 为松开滑行。电机装反时把 invert 设为 true，不用重新接线。

### `class HBridgeMotor`

- `static HBridgeMotor pwmDir(uint8_t pwmPin, uint8_t in1, uint8_t in2, bool invert = false)`
- `static HBridgeMotor inIn(uint8_t in1, uint8_t in2, bool invert = false)`
- `bool begin(uint32_t freqHz = 20000)`：freqHz 默认 20 kHz：超出人耳范围，电机不啸叫。AVR 等不支持设频率的平台忽略此参数。
- `void set(int duty)`
- `void brake()`
- `void coast()`：松开：两路都断开，电机靠惯性滑行
- `int duty() const`：最近一次 set() 的值（未取反前）
- `Mode mode() const`

#### `enum Mode : uint8_t`

- `PwmDir`
- `InIn`

## wyvern_hcsr04.h

HC-SR04 / HC-SR04P / US-100（脉宽模式）超声波测距，非阻塞。

常见写法 pulseIn() 会让 loop() 卡住最长约 25ms（前方空旷、等不到回波时），期间网页、WebSocket、控制周期都停摆。这里用 Echo 引脚的电平变化中断记录脉宽，update() 只做检查，几微秒就返回。Echo 引脚不支持中断时（如 Uno 的 2、3 以外的脚）自动退回 pulseIn()，超时按量程计算，不会比必要的更久。

```cpp
wyvern::HcSr04 sonar(PIN_TRIG, PIN_ECHO);
void setup() { sonar.begin(); }
void loop()  { if (sonar.update(millis())) Serial.println(sonar.cm()); }
```

声速随气温变化（0°C 比 20°C 慢约 3.5%），有温度传感器时用 setTemperature() 校正。

5V 版模块的 Echo 是 5V 电平，接 ESP32、STM32、RP2040 这类 3.3V 芯片要先分压（1kΩ + 2kΩ）。

### `class HcSr04`

- `static const uint16_t kUsPerCm = 58`：声速往返：约 58 微秒/厘米（约 20°C），没设温度时用它
- `HcSr04(uint8_t trigPin, uint8_t echoPin, uint16_t maxCm = 400, uint16_t periodMs = 60)`：maxCm：量程上限，超出视为没测到；periodMs：两次测距的最小间隔，太短会收到上一次的回波
- `void setTemperature(float celsius)`：按气温（°C，限制在 -40~85）校正声速：v = 331.3 + 0.606 × T 米/秒。之后的读数按新声速换算
- `float usPerCm() const`：当前换算系数：回波每厘米距离对应的微秒数（往返）
- `bool begin()`：返回 true 表示用中断方式，false 表示退回 pulseIn
- `void end()`：停用：解除中断、让出中断槽位，之后可以再 begin()
- `bool update(uint32_t nowMs)`：每次 loop() 都调用。到时间就发一次测距脉冲；有新读数（含“没测到”）时返回 true。
- `float measureNow()`：立即测一次并等结果（阻塞最长约 maxCm × 58µs），舵机扫描这类“转到位就测”的场合用
- `float cm() const`：最近一次距离（厘米）；-1 表示没测到（超出量程、没接、回波丢失）
- `bool hasReading() const`
- `uint32_t readingAtMs() const`：最近一次读数的时刻（millis）；还没测过时为 0
- `bool interruptDriven() const`
- `void handleInterrupt()`：内部使用：由 Echo 引脚的电平变化中断调用

## wyvern_pulse_counter.h

脉冲计数：测速码盘（HC-020K、光电对管）、霍尔传感器、流量计、雨量计等。中断里只计数（可选按最小间隔消抖），换算放在主循环。

```cpp
wyvern::PulseCounter left(PIN_ENC_LEFT, 300);   // 300µs 内的重复边沿视为抖动
void setup() { left.begin(); }
void loop()  { long n = left.count(); ... }
```

### `class PulseCounter`

- `PulseCounter(uint8_t pin, uint16_t debounceUs = 0, int edge = CHANGE)`：edge：CHANGE（上下沿都计，分辨率翻倍）、RISING 或 FALLING
- `bool begin(uint8_t inputMode = INPUT)`：inputMode：INPUT 或 INPUT_PULLUP（开漏输出的模块用上拉）。引脚不支持中断或槽位用完时返回 false
- `void end()`
- `long count() const`：累计脉冲数（只增不减，不分方向）。关中断读取，AVR 上也不会读到半个值。
- `uint32_t lastPulseUs() const`：最近一次计数的时刻（micros）
- `void reset()`
- `bool ok() const`
- `void handleInterrupt()`：内部使用：由中断调用

## wyvern_servo.h

舵机输出（50Hz 脉宽）。基于 PwmOut，适用于能设 PWM 频率的平台：ESP32、STM32、ESP8266、RP2040（两种核心）、其他 Arduino mbed 板。AVR 等频率固定的平台 begin() 返回 false，请改用官方 Servo 库。

```cpp
wyvern::ServoOut pan;
pan.begin(PIN_SERVO);
pan.writeMicros(1500);          // 中位
pan.writeAngle(90);             // 0..180 度，按 minUs..maxUs 线性换算
```

### `class ServoOut`

- `static const uint32_t kFreqHz = 50`
- `static const uint32_t kPeriodUs = 1000000ul / kFreqHz`
- `bool begin(uint8_t pin, uint16_t minUs = 1000, uint16_t maxUs = 2000, int8_t channel = -1)`：minUs / maxUs：0° 和 180° 对应的脉宽，大多数舵机在 500..2500 之间，先用保守的 1000..2000 试
- `void writeMicros(uint16_t us)`
- `void writeAngle(int deg)`
- `void detach()`：停止输出脉冲：舵机不再出力（省电、不抖），位置不保持
- `uint16_t pulseUs() const`
- `bool ok() const`

## wyvern_watchdog.h

硬件看门狗：程序卡死（死循环、等不到外设、跑飞）时自动复位。各平台接口统一成 begin / feed。

```cpp
wyvern::Watchdog wdt;
void setup() {
  if (wyvern::Watchdog::causedLastReset()) Serial.println("[wdt] 上次是看门狗复位");
  wdt.begin(4000);  // 4 秒内没喂狗就复位
}
void loop() {
  wdt.feed();
  ...
}
```

- 超时取平台支持的、不小于 timeoutMs 的最近一档；超过平台上限时取上限。实际值用 timeoutMs() 查。
- 只在 loop() 里喂狗。在定时器中断或别的任务里喂，主循环卡死了看门狗也不会动作。
- 中间有长时间阻塞的操作（连 WiFi、OTA 写 flash）时，在里面也喂，或者把超时设得比它长。
- 各平台的差别：
  - AVR：avr/wdt.h，15 ms 到 8 s 共十档（标称值，内部振荡器误差较大），可以关闭。老版 Nano 的引导程序不处理看门狗复位，会反复重启，要换成 Optiboot（Uno 自带）。引导程序会清掉复位原因，causedLastReset() 总是 false。
  - ESP32：任务看门狗（TWDT），订阅调用 begin() 的任务。核心 2.x 按秒取整，3.x 按毫秒。超时是全局设置，对已订阅的空闲任务也生效。end() 只退订当前任务。
  - ESP8266：核心一直开着软件看门狗，约 3.2 秒，不能改；begin() 只是确认它开着。
  - STM32：IWatchdog 独立看门狗，最长约 26 到 32 秒（取决于 LSI 频率），开启后不能关闭。
  - RP2040（arduino-pico 核心）：最长约 8.3 秒（RP2350 约 16.7 秒），开启后不能关闭。
  - Arduino mbed 核心（Pico、Nano 33 BLE 等）：mbed::Watchdog，上限由芯片决定，能否关闭也由芯片决定。
  - Arduino Uno R4：WDT 库，最长约 5.6 秒，开启后不能关闭，也不能再改超时；causedLastReset() 总是 false。
  - 其他平台：begin() 返回 false。

### `class Watchdog`（需要 Arduino）

- `bool begin(uint32_t timeoutMs)`：开启看门狗（已开启时按新超时重设，Uno R4 除外）。成功返回 true；平台不支持或 timeoutMs 为 0 返回 false
- `void feed()`：喂狗；begin() 成功之前什么也不做
- `bool end()`：关闭看门狗；平台不能关闭时返回 false，看门狗继续运行
- `uint32_t timeoutMs() const`：实际生效的超时（毫秒）；没开启时为 0
- `bool running() const`
- `static bool supported()`：这个平台有没有看门狗实现
- `static bool causedLastReset()`：上次复位是不是看门狗引起的（ESP32、ESP8266、STM32、RP2040、mbed 核心里支持的芯片；其他平台返回 false）

## wyvern_ota.h

不在 Wyvern.h 里，用到时单独 `#include <wyvern_ota.h>`。

ESP32 无线升级（OTA）：同一网络里用 PlatformIO（upload_protocol = espota）或 Arduino IDE 的“网络端口”上传固件，不用每次插 USB 线。在 ArduinoOTA 之上加了口令退避、空闲才开端口和延迟确认（回滚）。

```cpp
#include <wyvern_ota.h>   // 不在 Wyvern.h 里，要单独包含，而且整个程序只能有一个源文件包含它（见下）
void setup() {
  ... 连上 WiFi，MDNS.begin(name) ...
  wyvern::ota::begin(name, OTA_PASSWORD, stopMotors, resumeAfterFailedUpdate);
}
void loop() {
  wyvern::ota::handle(robotIsIdle());   // 每轮都调用，没设口令也要
}
```

安全（以 smart-car 为例的威胁分析见 projects/smart-car/docs/threat-model.md）：

- 只有设置了 OTA_PASSWORD 才开启。ArduinoOTA 用口令做挑战应答，口令本身不在网络上传：Arduino 核心 3.3.1 起是 PBKDF2-HMAC-SHA256（1 万轮），更早的核心是 MD5。
- 口令连续错 kMaxAuthFails 次就关闭 OTA 端口，第一次 1 分钟，之后每次翻倍，最长 1 小时。既挡住猜口令，也避免有人反复发错口令，让每次 PBKDF2 计算把主循环卡住。
- handle(idle) 只在调用方说“空闲”且持续 kIdleOpenMs 之后才打开端口（比如小车没在动、没有未过期的指令）。设备在干活的时候端口是关的，网络上的人没法通过 OTA 打断控制循环。
- 开始写入前调用 onStart：调用方在这里停车、关掉电机驱动。升级过程中 loop 被占住，不处理任何指令。
- 成功后芯片自动重启；失败（断网、口令错、校验不过）时调用 onAbort，旧固件继续运行。
- loop 任务挂在任务看门狗上时，写入过程中按进度喂狗，避免中途重启。
- 固件本身没有签名，知道口令的人可以刷任何固件；口令要足够长且随机（建议 16 位以上）。

回滚：Arduino 核心默认在 setup() 之前就把刚升级的固件标记为可用，新固件只要能启动就不会回滚。这里改成稳定运行 kConfirmMs 后才确认：新固件在这之前崩溃、看门狗重启或断电，下次上电自动回到旧固件。所以真板上 loop 必须每轮调用 handle()（没设口令时也要调用，它负责确认）。做法是覆盖核心的弱符号 verifyRollbackLater()，这个定义在本头文件里，所以只能被一个源文件包含（通常是草图的 .ino）。

分区表要有两个应用分区（如 min_spiffs.csv），改分区后先用 USB 烧一次。

上半部分 AuthBackoff、Gate 是纯逻辑（不依赖 Arduino，电脑上测试），下半部分只在 ESP32 的 Arduino 核心下编译。

以下在命名空间 `wyvern::ota::` 里：

- `constexpr uint8_t kMaxAuthFails = 5`：连续输错这么多次口令就关闭端口
- `constexpr uint32_t kBaseLockMs = 60000`：第一次关 1 分钟，之后每次翻倍
- `constexpr uint32_t kMaxLockMs = 3600000`：最长 1 小时
- `constexpr uint32_t kIdleOpenMs = 3000`：空闲持续这么久才打开端口
- `constexpr uint32_t kConfirmMs = 30000`：升级后的新固件稳定运行这么久才确认，之前重启就回滚

### `class AuthBackoff`

口令错误退避。时间用 millis()，按无符号差值计算；tick() 每轮调用，过期的锁及时清掉，免得 49.7 天后 millis() 回绕时差值又落进锁定期。

- `bool locked(uint32_t now) const`
- `uint32_t lockMs() const`
- `void tick(uint32_t now)`
- `bool fail(uint32_t now)`：记一次口令错误；返回 true 表示这次开始锁定
- `void success()`：口令正确：全部清零

### `class Gate`

端口开关：空闲持续 kIdleOpenMs 且没被锁定才打开；一不空闲或被锁定立刻关闭。

- `bool update(bool idle, bool locked, uint32_t now)`

- `using Hook = void (*)()`（需要 Arduino）：onStart / onAbort 回调
- `constexpr uint16_t kPort = 3232`（需要 Arduino）：espota 默认端口
- `inline bool begin(const char* hostname, const char* password, Hook onStart, Hook onAbort)`（需要 Arduino）：在 WiFi 和 mDNS 都启动之后调用。password 为空时不开启，返回 false。端口要等第一次 handle(idle=true) 持续 kIdleOpenMs 之后才真正打开。
- `inline void handle(bool idle = true)`（需要 Arduino）：每次 loop 调用一次（没设口令时也要调用，负责确认新固件）。idle：调用方此刻是否允许升级（小车：没在动、没有未过期的指令）。端口打开时如果有升级请求，会在这里阻塞到升级结束。关闭端口用 ArduinoOTA.end()：UDP 套接字关掉，期间的请求直接被协议栈丢弃，不会排队到之后处理。
- `inline bool enabled()`（需要 Arduino）：begin() 成功开启了无线升级吗
