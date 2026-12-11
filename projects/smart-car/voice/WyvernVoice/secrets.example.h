#pragma once
// 复制为 secrets.h 后填写。secrets.h 已在 .gitignore 里，不会提交。
// 都留空 = 直接接入小车热点 Wyvern-Car，最省事。

#define HOME_WIFI_SSID ""
#define HOME_WIFI_PASS ""
#define CAR_URL        ""   // 例如 http://192.168.1.50；留空自动选择
#define API_TOKEN      ""   // 小车设置了 API_TOKEN 时填同一个
// 小车 secrets.h 里改过热点密码（AP_PASSWORD）时，这里填成一样，才连得上小车热点：
// #define CAR_AP_PASSWORD "和小车的 AP_PASSWORD 相同"
