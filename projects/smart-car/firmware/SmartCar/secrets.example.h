#pragma once
// 复制本文件为 secrets.h（已被 .gitignore 排除），填入你自己的值。
// 不需要家庭网络时可以不建 secrets.h，小车只开热点。

#define HOME_WIFI_SSID "你的WiFi名"
#define HOME_WIFI_PASS "你的WiFi密码"

// 可选：给 /api/* 加一个口令，防止同一网络里的其他设备误控小车。
// 设置后 AI 网关也要配置相同的口令（WYVERN_CAR_TOKEN）。
#define API_TOKEN ""

// 可选：无线升级口令（至少 8 位）。设置后同一网络里可以不插线更新固件，见 README“无线升级”。
// 上传时 PlatformIO 从环境变量 WYVERN_OTA_PASSWORD 读同一个口令。
#define OTA_PASSWORD ""
