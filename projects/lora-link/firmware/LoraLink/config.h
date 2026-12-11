#pragma once
// lora-link：所有可调参数集中在这里。改引脚、频率、周期时只改这个文件。
// 开发板：ESP32 DevKit V1（ESP32（ESP-WROOM-32），逻辑电平 3.3V）

#define PROJECT_NAME "lora-link"
#define FW_VERSION   "0.1.0"

// ---------- 运行模式 ----------
// 0 = 真板；1 = Velxio 仿真。仿真里没有 LoRa 模块，发出的包直接回送给本机的网关逻辑，
// 签名、防重放、占空比都照常走一遍。platformio.ini 的 sim 环境会自动设为 1。
#ifndef WYVERN_SIM
#define WYVERN_SIM 0
#endif

// ---------- 本地密钥（不进仓库） ----------
// 复制 secrets.example.h 为 secrets.h 后填写。没有 secrets.h 时用公开的默认密钥，
// 能通信，但任何人都能伪造你的报文，开机时会提醒。
#if __has_include("secrets.h")
#include "secrets.h"
#endif
#ifndef LORA_KEY
#define LORA_KEY "00000000000000000000000000000000"
#define LORA_KEY_IS_DEFAULT 1
#else
#define LORA_KEY_IS_DEFAULT 0
#endif

// ---------- 角色 ----------
// 同一份固件，串口 role node / role gateway 切换，存在闪存里。这里是第一次开机时的默认值。
#define ROLE_NODE    1
#define ROLE_GATEWAY 2
#define DEFAULT_ROLE    ROLE_NODE
#define DEFAULT_NODE_ID 1
#define NETWORK_ID      1     // 网络号：同一频率上的几套设备各用各的，网关只收本网络的包
#define MAX_NODES       16    // 网关最多记住多少个节点的序号

// ---------- LoRa 模块 ----------
#define LORA_CHIP_SX1276 1  // RFM95W、Ra-02 等（SX1276/SX1278）
#define LORA_CHIP_SX1262 2  // E22、Core1262 等（SX1262）
#ifndef LORA_CHIP
#define LORA_CHIP LORA_CHIP_SX1276
#endif

// SPI 接 ESP32 的 VSPI
#define PIN_LORA_SCK  18
#define PIN_LORA_MISO 19
#define PIN_LORA_MOSI 23
#define PIN_LORA_NSS  5
#define PIN_LORA_RST  14
#define PIN_LORA_IRQ  26  // SX1276 接 DIO0，SX1262 接 DIO1
#define PIN_LORA_BUSY 27  // 只有 SX1262 用（BUSY）；SX1276 不接

// SX1262 模块的差异，以模块手册为准：
#define LORA_SX1262_TCXO_V    Voltage1V8  // 用 TCXO 的模块填手册给的电压；用普通晶振的填 VoltageNone
#define LORA_SX1262_DIO2_RFSW 1           // 模块用 DIO2 控制天线收发切换时为 1

// ---------- 无线参数（收发两端必须一致） ----------
// 默认是欧盟 868 MHz 的 g1 子频段：868.0–868.6 MHz，最大 25 mW（14 dBm），占空比 1%。
// 其他地区的频段、功率、发射时间限制不同，先查当地规定再改，模块也要买对应频段的。
#define LORA_FREQ_KHZ   868100
#define LORA_BW_KHZ     125
#define LORA_SF         9      // 扩频因子 7–12：越大传得越远，但每包空中时间越长
#define LORA_CR         7      // 编码率 4/7
#define LORA_POWER_DBM  14
#define LORA_PREAMBLE   8
#define LORA_SYNC_WORD  0x12   // 私有网络；0x34 是 LoRaWAN，避开
#define LORA_DUTY_PERCENT 1    // 占空比上限；0 = 不限

// ---------- 节点 ----------
#define SEND_PERIOD_S   60     // 每隔多久发一包
#define TX_TIMEOUT_MS   5000   // 发送超过这么久没完成就放弃这一包

// ---------- 传感器（节点用，可选） ----------
#define SENSOR_ENABLED 1       // 0 = 不接传感器，只发运行时间
#define PIN_I2C_SDA    21
#define PIN_I2C_SCL    22
#define BME280_ADDR    0x76    // 模块 SDO 接高电平时是 0x77

// ---------- 引脚 ----------
#define PIN_STATUS_LED 2  // 板载蓝色 LED（GPIO2）：每秒闪一下，收发时亮
#define LED_ACTIVE_LOW 0

// ---------- 串口 ----------
#define SERIAL_BAUD      115200
#define SERIAL_LINE_MAX  64      // 一行命令的最大长度，超出的整行丢弃

// ---------- 心跳灯 ----------
#define HEARTBEAT_PERIOD_MS 1000
#define HEARTBEAT_ON_MS     60

// ---------- 仿真 ----------
#if WYVERN_SIM
#undef SEND_PERIOD_S
#define SEND_PERIOD_S 5        // 仿真里时间按秒算，缩短周期
#undef SENSOR_ENABLED
#define SENSOR_ENABLED 0       // Velxio 没有 BME280
#define SIM_AIRTIME_MS 200     // 回送时假定的空中时间，用来演示占空比
#endif
