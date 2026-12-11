#pragma once
// PWM 风扇温控：所有可调参数集中在这里。改引脚、曲线、保护参数时只改这个文件。
// 开发板：STM32F411CE Black Pill（STM32F411CEU6（Cortex-M4），逻辑电平 3.3V（多数引脚耐 5V，模拟输入脚不耐））

#define PROJECT_NAME "fan-controller"
#define FW_VERSION   "0.1.0"

// ---------- 运行模式 ----------
// 0 = 真板；1 = 仿真（这块板子目前没有仿真工程，保留开关和其他项目一致）。
#ifndef WYVERN_SIM
#define WYVERN_SIM 0
#endif

// ---------- 引脚 ----------
#define PIN_STATUS_LED PC13  // 板载蓝色 LED（PC13，低电平点亮）
#define LED_ACTIVE_LOW 1
#define PIN_FAN_PWM    PA8   // 风扇 PWM 线（4 针风扇的第 4 针）。PA8 是 TIM1_CH1，耐 5V
#define PIN_FAN_TACH   PB0   // 风扇测速线（第 3 针），外接 10k 上拉到 3.3V
#define PIN_NTC        PA1   // NTC 分压点（模拟输入，不耐 5V）。PA0 接着板载 KEY 键，不用

// ---------- PWM ----------
// Intel 4 针风扇规范：25 kHz，风扇内部把 PWM 线上拉，主板用开漏输出往下拉。
// 开漏时高电平由风扇自己的上拉决定（3.3V 或 5V），引脚不会和 5V 上拉顶着。
#define PWM_FREQ_HZ    25000
#define PWM_OPEN_DRAIN 1

// ---------- 测速 ----------
#define TACH_PULSES_PER_REV 2     // 普通 PC 风扇每转 2 个脉冲
#define TACH_MIN_GAP_US     1000  // 间隔短于 1 ms 的脉冲当成干扰（对应 2 脉冲/转时 30000 RPM，远超风扇转速）

// ---------- 温度 ----------
// 分压：3.3V ── NTC_SERIES_OHM ── PIN_NTC ── NTC ── GND
#define NTC_SERIES_OHM 10000.0f
#define NTC_R25_OHM    10000.0f  // 常见的 10k NTC
#define NTC_BETA       3950.0f   // B 值，看 NTC 的规格书（常见 3435、3950）
#define ADC_BITS       12        // STM32F411 的 ADC 是 12 位
#define NTC_SAMPLES    16        // 每次取 16 次读数求平均，压低噪声

// ---------- 控制 ----------
#define SAMPLE_PERIOD_MS 1000  // 每秒测一次温度和转速、更新一次占空比

// 出厂温度曲线：{温度 °C, 占空比 %}，2 到 6 个点，温度递增、占空比不减。
// 串口 curve 命令可以改，save 后存进闪存，优先于这里的值。
#define FAN_CURVE_DEFAULT {{25, 20}, {35, 40}, {45, 70}, {55, 100}}

#define FAN_MIN_DUTY      20     // 风扇能稳定转的最低占空比，自动模式下不低于它；minduty 命令可改
#define FAN_ALLOW_STOP    0      // 1 = 低温时停转（风扇要支持 0% 停转）
#define FAN_STOP_BELOW_C  25.0f  // 允许停转时：低于它停
#define FAN_START_ABOVE_C 28.0f  // 允许停转时：停转后高于它再启动
#define FAN_KICK_MS       1500   // 从停转启动时先全速转 1.5 秒
#define FAN_FALL_STEP_MS  500    // 降速时每 0.5 秒最多降 1%（升速立即生效）

// ---------- 保护 ----------
#define STALL_RPM     200   // 低于它算没转；没接测速线时设为 0，关掉堵转检测
#define STALL_SPINUP_MS 3000  // 启动后 3 秒内不判堵转
#define STALL_MS      5000  // 转速持续过低 5 秒判为堵转：自动模式下全速运行并快闪 LED

// ---------- 串口 ----------
#define SERIAL_BAUD     115200
#define SERIAL_LINE_MAX 80  // 一行命令的最大长度，超出的整行丢弃

// ---------- 心跳灯 ----------
// 正常运行时每秒短闪一次；有故障（传感器、堵转）时快闪；常灭说明程序卡住或没上电。
#define HEARTBEAT_PERIOD_MS 1000
#define HEARTBEAT_ON_MS     60
