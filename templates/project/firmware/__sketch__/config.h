#pragma once
// {{title}}：所有可调参数集中在这里。改引脚、周期、开关时只改这个文件。
// 开发板：{{board_label}}（{{mcu}}，逻辑电平 {{logic_voltage}}）

#define PROJECT_NAME "{{name}}"
#define FW_VERSION   "0.1.0"

// ---------- 运行模式 ----------
// 0 = 真板；1 = Velxio 仿真。platformio.ini 的 sim 环境会自动设为 1，不用手改。
#ifndef WYVERN_SIM
#define WYVERN_SIM 0
#endif
{{#wifi}}

// ---------- 本地密钥（不进仓库） ----------
// 复制 secrets.example.h 为 secrets.h 后填写；没有 secrets.h 也能编译，只是不联网。
#if __has_include("secrets.h")
#include "secrets.h"
#endif
#ifndef WIFI_SSID
#define WIFI_SSID ""                 // 留空 = 不联网
#endif
#ifndef WIFI_PASS
#define WIFI_PASS ""
#endif

// ---------- 网络 ----------
#define NET_HOSTNAME       "{{name}}"  // 路由器里显示的设备名
#define SIM_WIFI_SSID      "Velxio-GUEST"  // Velxio 内置的开放网络
#define WIFI_RETRY_MIN_MS  10000          // 两次连接尝试的最短间隔；一次连接要几秒，太短会打断它
#define WIFI_RETRY_MAX_MS  60000          // 重连等待时间翻倍增长的上限
{{/wifi}}

// ---------- 引脚 ----------
#define PIN_STATUS_LED {{led_pin}}  // {{led_note}}
#define LED_ACTIVE_LOW {{led_active_low}}

// ---------- 串口 ----------
#define SERIAL_BAUD      115200
#define SERIAL_LINE_MAX  64      // 一行命令的最大长度，超出的整行丢弃
#define STATUS_PERIOD_MS 0       // 自动打印状态的间隔，0 = 只在输入 status 时打印

// ---------- 心跳灯 ----------
// 正常运行时每秒短闪一次；LED 常灭说明程序卡住或没上电。
#define HEARTBEAT_PERIOD_MS 1000
#define HEARTBEAT_ON_MS     60
