#pragma once
// 复制本文件为 secrets.h（已被 .gitignore 排除），填入你自己的值。
// 不需要家庭网络时可以不建 secrets.h，小车只开热点。

#define HOME_WIFI_SSID "你的WiFi名"
#define HOME_WIFI_PASS "你的WiFi密码"

// 可选：给 /api/* 加一个口令，防止同一网络里的其他设备误控小车。
// 设置后 AI 网关也要配置相同的口令（WYVERN_CAR_TOKEN）。
#define API_TOKEN ""
