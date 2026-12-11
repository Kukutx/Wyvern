#pragma once
// 复制为 secrets.h 后填写。secrets.h 已被 .gitignore 排除，不会提交。
// 这个文件是可选的：不填 Wi-Fi 时设备会打开热点 Wyvern-Env（口令见 config.h），手机连上后在弹出的
// 设置页（http://192.168.4.1/setup）里选 Wi-Fi、填 MQTT。网页里保存的设置优先于这里的值。

#define WIFI_SSID "your-wifi"
#define WIFI_PASS "your-password"

// MQTT 服务器（如 Home Assistant 的 Mosquitto 加载项）。不用就保持空字符串。
#define MQTT_HOST ""
#define MQTT_PORT 1883
#define MQTT_USER ""
#define MQTT_PASS ""

// 无线升级口令。留空则不开启无线升级。
#define OTA_PASSWORD ""
