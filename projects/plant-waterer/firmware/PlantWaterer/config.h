#pragma once
// plant-waterer：所有引脚和出厂默认值。阈值、浇水时长等运行参数也可以在串口里用 set 命令改，
// 改过的值存在 EEPROM 里，断电不丢；这里的默认值只在第一次上电或执行 defaults 后生效。
// 开发板：Arduino Uno R3（ATmega328P，逻辑电平 5V）

#define PROJECT_NAME "plant-waterer"
#define FW_VERSION   "0.1.0"

// ---------- 运行模式 ----------
// 0 = 真板；1 = Velxio 仿真。platformio.ini 的 sim 环境会自动设为 1，不用手改。
// 仿真里用电位器代替土壤湿度传感器，时间参数缩短，方便观察。
#ifndef WYVERN_SIM
#define WYVERN_SIM 0
#endif

// ---------- 引脚 ----------
#define PIN_SOIL        A0  // 电容式土壤湿度传感器 AOUT
#define PIN_PUMP        7   // 继电器模块 IN，或 MOSFET 栅极
#define PUMP_ACTIVE_LOW 0   // 低电平触发的继电器模块改成 1
#define PIN_BUTTON      2   // 按键另一端接 GND，用内部上拉
#define PIN_TANK        3   // 水箱浮球开关，另一端接 GND；断开 = 缺水
#define USE_TANK_SWITCH 0   // 装了浮球开关改成 1
#define PIN_STATUS_LED  13  // 板载 L 灯：水泵工作时常亮，出故障时快闪

// LCD1602 I2C 转接板（PCF8574）。地址常见 0x27，少数是 0x3F。SDA 接 A4，SCL 接 A5。
#define USE_LCD     1
#define LCD_ADDRESS 0x27

// ---------- 湿度传感器 ----------
// 原始读数到湿度百分比的换算：DRY = 传感器在空气里的读数，WET = 插在水里的读数。
// 每个传感器都不一样，装好后在串口里用 cal dry / cal wet 校准。
#if WYVERN_SIM
#define DEFAULT_RAW_DRY 0     // 仿真：电位器转到底 = 最干
#define DEFAULT_RAW_WET 1023  //       转到头 = 最湿
#else
#define DEFAULT_RAW_DRY 520   // 常见 v1.2 电容式模块接 5V 时的典型值
#define DEFAULT_RAW_WET 260
#endif
#define SOIL_SAMPLE_MS   100  // 读传感器的间隔
#define SOIL_FAIL_LIMIT  10   // 连续这么多次读数不合理（约 1 秒）判为传感器故障

// ---------- 浇水策略（出厂默认值） ----------
#define DEFAULT_START_PCT   35  // 湿度低于这个值开始一轮浇水
#define DEFAULT_TARGET_PCT  55  // 浇到这个值停
#if WYVERN_SIM
#define DEFAULT_PULSE_S     2   // 每次开泵秒数
#define DEFAULT_SOAK_S      5   // 每次开泵后等水渗开的秒数，再看湿度
#define DEFAULT_MAX_PULSES  3   // 一轮最多开几次泵
#define DEFAULT_COOLDOWN_MIN 1  // 一轮结束后至少隔多久才开始下一轮
#else
#define DEFAULT_PULSE_S     5
#define DEFAULT_SOAK_S      60
#define DEFAULT_MAX_PULSES  5
#define DEFAULT_COOLDOWN_MIN 30
#endif
#define DEFAULT_DAILY_MAX_S 120 // 每 24 小时自动浇水累计开泵上限（秒），防止管子脱落时一直抽水
// 一轮浇完湿度至少要升高这么多，否则判为“浇了没用”并锁住水泵（水泵坏、管子脱落、传感器拔出土）
#define MIN_RISE_PCT        5

// ---------- 按键与显示 ----------
#define BUTTON_DEBOUNCE_MS 30
#define BUTTON_LONG_MS     2000  // 长按：清除故障锁定
#define LCD_REFRESH_MS     250

// ---------- 串口 ----------
#define SERIAL_BAUD     115200
#define SERIAL_LINE_MAX 32  // 一行命令的最大长度，超出的整行丢弃
