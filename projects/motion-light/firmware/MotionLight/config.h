#pragma once
// 感应夜灯：所有可调参数集中在这里。改引脚、阈值、时间时只改这个文件。
// 开发板：Arduino Nano（ATmega328P，逻辑电平 5V）

#define PROJECT_NAME "motion-light"
#define FW_VERSION   "0.1.0"

// ---------- 运行模式 ----------
// 0 = 真板；1 = Velxio 仿真。platformio.ini 的 sim 环境会自动设为 1，不用手改。
#ifndef WYVERN_SIM
#define WYVERN_SIM 0
#endif

// ---------- 引脚 ----------
#define PIN_STATUS_LED 13  // 板载 L 灯（D13）：心跳
#define LED_ACTIVE_LOW 0
#define PIN_PIR        2   // HC-SR501 的 OUT：有人时输出高电平（约 3.3V，Nano 认作高电平）
#define PIN_LDR        A0  // 光敏电阻分压点：光敏电阻接 5V，10kΩ 接 GND，越亮读数越大
#define PIN_LAMP       9   // MOSFET 栅极，PWM 调光。必须是 PWM 引脚（Nano：3、5、6、9、10、11）

// ---------- 光线 ----------
// 阈值按自己装的位置标定：串口输入 watch on，傍晚看 light 读数，取想开灯时的值。
#define LIGHT_SAMPLES      8    // 每次读 8 次取平均
#define LIGHT_DARK_BELOW   300  // 读数低于它算天黑
#define LIGHT_BRIGHT_ABOVE 450  // 高于它算天亮。两者之间是回差，防止傍晚在阈值附近来回切换
#if WYVERN_SIM
#define LIGHT_CONFIRM_MS 500    // 仿真：缩短时间，场景几秒内跑完
#define LIGHT_SETTLE_MS  500
#else
#define LIGHT_CONFIRM_MS 5000   // 越过阈值持续这么久才改判断，挡住路过的车灯和影子
#define LIGHT_SETTLE_MS  3000   // 灯灭后等这么久再判断明暗：灯亮时光敏电阻会被自己照到
#endif

// ---------- 灯 ----------
#if WYVERN_SIM
#define LAMP_HOLD_MS 3000UL
#define LAMP_FADE_MS 0          // 仿真场景用 expect-pin 检查高低电平，渐变时引脚上是 PWM 波形
#else
#define LAMP_HOLD_MS 60000UL    // 最后一次检测到有人之后再亮多久
#define LAMP_FADE_MS 800        // 渐亮、渐灭的时间，0 = 直接开关
#endif
#define LAMP_MAX_DUTY 255       // 最高亮度 1..255，灯太刺眼时调低

// ---------- 人体传感器 ----------
#if WYVERN_SIM
#define PIR_WARMUP_MS 0UL
#else
#define PIR_WARMUP_MS 60000UL   // HC-SR501 上电后要约 1 分钟才稳定，这段时间的输出不认
#endif

// ---------- 串口 ----------
#define SERIAL_BAUD      115200
#define SERIAL_LINE_MAX  64      // 一行命令的最大长度，超出的整行丢弃
#define STATUS_PERIOD_MS 0       // 自动打印状态的间隔，0 = 只在输入 status 时打印
#define WATCH_PERIOD_MS  1000    // watch on 时打印状态的间隔

// ---------- 主循环 ----------
#define CONTROL_PERIOD_MS 20     // 读传感器、更新灯的间隔；也决定渐变的平滑程度

// ---------- 心跳灯 ----------
// 正常运行时每秒短闪一次；LED 常灭说明程序卡住或没上电。
#define HEARTBEAT_PERIOD_MS 1000
#define HEARTBEAT_ON_MS     60
