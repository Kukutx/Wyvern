#pragma once
// 复制本文件为 secrets.h（已被 .gitignore 排除），填入你自己的值。
// 不需要家庭网络时可以不建 secrets.h，小车只开热点。

// 小车热点的密码（8~63 位）。默认值 wyvern123 写在公开仓库里，附近任何人都能连上，建议改掉。
// #define AP_PASSWORD "换成你自己的热点密码"

#define HOME_WIFI_SSID "你的WiFi名"
#define HOME_WIFI_PASS "你的WiFi密码"

// 家庭网络控制口令：12~64 个字母、数字、- 或 _，不符合时编译报错。
// 留空时家庭网络上只能读状态，AI 网关不能开车；热点上的手机不受影响。
// 设置后 AI 网关配置相同的口令（环境变量 WYVERN_CAR_TOKEN）。
// 生成一个随机口令：python -c "import secrets; print(secrets.token_urlsafe(18))"
#define API_TOKEN ""

// 可选：无线升级口令（至少 8 位）。设置后同一网络里可以不插线更新固件，见 README“无线升级”。
// 上传时 PlatformIO 从环境变量 WYVERN_OTA_PASSWORD 读同一个口令。
#define OTA_PASSWORD ""
