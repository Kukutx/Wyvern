#pragma once
// ble-beacon 的可调参数集中在这里。改引脚、周期、阈值时只改这个文件。
// 开发板：ESP32-C3-DevKitM-1（逻辑电平 3.3V）。用 ESP32-C3 SuperMini 时见 README 的“换开发板”。

#define PROJECT_NAME "ble-beacon"
#define FW_VERSION   "0.1.0"

// ---------- 运行模式 ----------
// 0 = 真板；1 = Velxio 仿真（不睡眠、不开蓝牙，把广播包打印到串口）。sim 环境自动设为 1。
#ifndef WYVERN_SIM
#define WYVERN_SIM 0
#endif

// ---------- 传感器 ----------
#define SENSOR_KIND_BME280 1  // 温度、湿度（还有气压，本项目不发）；睡眠电流约 0.1µA
#define SENSOR_KIND_DHT22  2  // 便宜，但每次上电要等 2 秒才能读，更费电；Velxio 里只有它
#ifndef SENSOR_KIND
#define SENSOR_KIND SENSOR_KIND_BME280
#endif
#define BME280_ADDR 0x76      // SDO 接 VCC 的模块是 0x77

// ---------- 引脚 ----------
// GPIO2、8、9 上电时被读取，不要接外设；ADC 只能用 GPIO0–4。
#define PIN_I2C_SDA     6
#define PIN_I2C_SCL     7
#define PIN_DHT         10
#define PIN_BATTERY     3     // 分压后的电池电压（ADC1）
#define PIN_STATUS_LED  4     // 外接 LED，只在上电后的调试窗口里发送时闪一下；不接也行
#define LED_ACTIVE_LOW  0

// ---------- 电池 ----------
// 电池正极 → R1 → PIN_BATTERY → R2 → GND。两个 220kΩ 时分压一半，常驻耗电约 8µA。
// 不接电池（USB 供电调试）时把 BATTERY_ENABLED 设为 0，不发电量。
#define BATTERY_ENABLED 1
#define BATTERY_R1      220000UL
#define BATTERY_R2      220000UL

// ---------- 发送策略 ----------
#define WAKE_PERIOD_S      60    // 每隔多久醒来测一次
#define HEARTBEAT_WAKES    10    // 读数没变化时，最多隔这么多次唤醒也发一次（默认 10 分钟）
#define MIN_DELTA_C        0.2f  // 温度变化达到这个值就发
#define MIN_DELTA_PCT      2.0f  // 湿度变化达到这个值就发
#define MIN_DELTA_BATTERY  3     // 电量变化达到这个百分点就发

// ---------- 蓝牙广播 ----------
#define BLE_NAME            "Wyvern"  // 广播里的名字，放不下时自动截短
#define ADV_DURATION_MS     1000      // 每次发送持续广播多久；太短接收端可能错过
#define ADV_INTERVAL_MIN_MS 50
#define ADV_INTERVAL_MAX_MS 100

// ---------- 调试窗口 ----------
// 断电后重新上电或按复位键时，先保持清醒这么久：串口可以输入命令，每 DEBUG_SEND_PERIOD_MS 发一次，
// 方便在 Home Assistant 里添加设备。之后进入深度睡眠，串口就没有输出了。
#define DEBUG_WINDOW_MS      30000
#define DEBUG_SEND_PERIOD_MS 5000

// ---------- 串口 ----------
#define SERIAL_BAUD     115200
#define SERIAL_LINE_MAX 64

static_assert(WAKE_PERIOD_S >= 10, "WAKE_PERIOD_S 至少 10 秒");
static_assert(HEARTBEAT_WAKES >= 1, "HEARTBEAT_WAKES 至少为 1");
static_assert(DEBUG_SEND_PERIOD_MS > ADV_DURATION_MS, "调试窗口的发送间隔要比一次广播长");
