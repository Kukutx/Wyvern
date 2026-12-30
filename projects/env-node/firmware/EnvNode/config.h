#pragma once
// env-node 的全部可调参数。改引脚、传感器、周期都在这里。
// Wi-Fi 和 MQTT 的账号口令放 secrets.h（从 secrets.example.h 复制，已被 .gitignore 排除）。

#define PROJECT_NAME "env-node"
#define FW_VERSION "0.2.0"

// 仿真构建（PlatformIO 的 sim 环境）会定义 WYVERN_SIM=1
#ifndef WYVERN_SIM
#define WYVERN_SIM 0
#endif

// ---- 传感器 ----
#define SENSOR_KIND_BME280 1  // 温度、湿度、气压，I2C
#define SENSOR_KIND_DHT22 2   // 温度、湿度，单总线
#ifndef SENSOR_KIND
#define SENSOR_KIND SENSOR_KIND_BME280
#endif

#define PIN_I2C_SDA 21
#define PIN_I2C_SCL 22
#define PIN_DHT 4
#define PIN_STATUS_LED 2  // DevKit 板载蓝色 LED，高电平亮
// 收到“找板子”指令（MQTT 或串口 identify）后，状态灯长亮短灭这么久
#define IDENTIFY_MS 30000UL

// 采样周期。DHT22 两次读取至少间隔 2 秒。
#define SAMPLE_PERIOD_MS 5000
// 校准偏移：和可信的温湿度计对比后填写。板子发热时温度通常偏高 1~2°C。
#define TEMP_OFFSET_C 0.0f
#define HUM_OFFSET_PCT 0.0f
// 连续读失败这么多次判为传感器故障，之后每 30 秒尝试重新初始化
#define SENSOR_FAIL_LIMIT 3
#define SENSOR_REINIT_MS 30000

// ---- 历史 ----
// 每个时间桶内的读数取平均后存一个点。60 秒 x 1440 = 24 小时，约占 8.4KB 内存。
#define HISTORY_BUCKET_S 60
#define HISTORY_SIZE 1440

// ---- 网络 ----
#if __has_include("secrets.h")
#include "secrets.h"
#endif
#ifndef WIFI_SSID
#define WIFI_SSID ""
#endif
#ifndef WIFI_PASS
#define WIFI_PASS ""
#endif
#ifndef MQTT_HOST
#define MQTT_HOST ""  // 留空即不用 MQTT
#endif
#ifndef MQTT_PORT
#define MQTT_PORT 1883
#endif
#ifndef MQTT_USER
#define MQTT_USER ""
#endif
#ifndef MQTT_PASS
#define MQTT_PASS ""
#endif
#ifndef OTA_PASSWORD
#define OTA_PASSWORD ""  // 留空即不开无线升级
#endif

// 节点名：显示在网页、Home Assistant 和 mDNS（<节点 ID>.local），最终 ID 会接上 MAC 后 6 位
#define NODE_NAME "env-node"

// Velxio 仿真里的开放网络
#define SIM_WIFI_SSID "Velxio-GUEST"

// 连不上路由器时开的热点，用来在手机上直接看数据。口令至少 8 位。
#define AP_SSID "Wyvern-Env"
#define AP_PASSWORD "wyvern123"
// 开机后这么久还没连上路由器就打开热点（路由器恢复后热点自动关闭）
#define AP_FALLBACK_MS 120000UL

// 两次连接尝试的间隔，从最短值开始翻倍。一次连接要几秒，间隔太短会打断它；
// 热点开着时每次重试会让热点短暂掉线，所以上限放宽到 2 分钟。
#define WIFI_RETRY_MIN_MS 10000UL
#define WIFI_RETRY_MAX_MS 120000UL
// 有手机连着热点时（正在设置或在看数据），最多隔这么久才试一次连路由器
#define WIFI_RETRY_AP_BUSY_MS 600000UL

#define HTTP_PORT 80

#define MQTT_TOPIC_PREFIX "wyvern"
#define HA_DISCOVERY_PREFIX "homeassistant"
#define MQTT_PUBLISH_MS 60000UL
#define MQTT_RETRY_MIN_MS 5000UL
#define MQTT_RETRY_MAX_MS 300000UL

// ---- 串口 ----
#define SERIAL_BAUD 115200

static_assert(SAMPLE_PERIOD_MS >= 2000, "SAMPLE_PERIOD_MS 至少 2000（DHT22 的限制）");
static_assert(HISTORY_BUCKET_S * 1000UL >= SAMPLE_PERIOD_MS, "时间桶不能短于采样周期");
static_assert(sizeof(AP_PASSWORD) - 1 >= 8, "AP_PASSWORD 至少 8 位");
static_assert(SENSOR_KIND == SENSOR_KIND_BME280 || SENSOR_KIND == SENSOR_KIND_DHT22,
              "SENSOR_KIND 只能是 SENSOR_KIND_BME280 或 SENSOR_KIND_DHT22");
