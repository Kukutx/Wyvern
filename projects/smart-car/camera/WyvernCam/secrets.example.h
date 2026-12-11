#pragma once
// 复制为 secrets.h 后填写。secrets.h 已在 .gitignore 里，不会提交。
// 小车和摄像头接入同一个网络，AI 网关（电脑）也在这个网络里。

#define HOME_WIFI_SSID "你家的 WiFi 名"
#define HOME_WIFI_PASS "WiFi 密码"
#define OTA_PASSWORD   ""   // 可选：无线升级口令，至少 8 位；留空不开启
#define CAM_TOKEN      ""   // 接入家庭 WiFi 时必填（至少 12 位，否则编译不过）；建议与小车的 API_TOKEN 相同，网关默认用同一个口令
// 小车 secrets.h 里改过热点密码（AP_PASSWORD）时，这里填成一样，摄像头才连得上小车热点：
// #define CAR_AP_PASSWORD "和小车的 AP_PASSWORD 相同"
