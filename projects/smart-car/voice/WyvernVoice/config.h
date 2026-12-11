#pragma once
// 离线语音遥控器配置。WiFi 和口令放 secrets.h（复制 secrets.example.h 改名），不进仓库。

#if __has_include("secrets.h")
#include "secrets.h"
#endif

// ---------- 网络 ----------
// 不填家里 WiFi 就接入小车自己的热点，小车地址固定为 192.168.4.1
#ifndef HOME_WIFI_SSID
#define HOME_WIFI_SSID ""
#endif
#ifndef HOME_WIFI_PASS
#define HOME_WIFI_PASS ""
#endif
#ifndef CAR_URL
#define CAR_URL ""                 // 留空：热点模式用 http://192.168.4.1，家庭网络用 http://wyvern-car.local
#endif
#ifndef API_TOKEN
#define API_TOKEN ""               // 与小车 secrets.h 的 API_TOKEN 相同
#endif

// 与小车固件的 AP_SSID / AP_PASSWORD 保持一致；小车改了热点密码，这里也要在 secrets.h 里改成一样
#ifndef CAR_AP_SSID
#define CAR_AP_SSID     "Wyvern-Car"
#endif
#ifndef CAR_AP_PASSWORD
#define CAR_AP_PASSWORD "wyvern123"
#endif
#define CAR_AP_URL      "http://192.168.4.1"
#define CAR_MDNS_URL    "http://wyvern-car.local"
#define CLIENT_HEADER   "X-Wyvern"     // 与小车固件 config.h 一致

// ---------- 麦克风：INMP441（I2S，L/R 脚接 GND = 左声道） ----------
#define MIC_PIN_BCK  4    // SCK
#define MIC_PIN_WS   5    // WS
#define MIC_PIN_DIN  6    // SD

// ---------- 动作参数 ----------
#define DRIVE_MS        1500   // 没有码盘时，“前进/后退”一次走多久（小车会在这之后自己停）
#define TURN_MS         700    // 没有码盘时，“左转/右转”一次转多久（约 90°，按自己的车调）
#define MOVE_CM         50     // 有码盘时，“前进/后退”一次走多远
#define TURN_DEG        90
#define SPEED_DEFAULT   60
#define SPEED_STEP      15
#define LINE_MS         30000  // “follow the line” 一次最长循迹时间
#define LEASE_POLL_MS   400    // 闭环动作和循迹需要定时读状态续期（小车固件 GOAL_LEASE_MS = 1500）

#define FW_VERSION "0.1.0"
