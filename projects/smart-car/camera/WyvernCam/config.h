#pragma once
// 车载摄像头配置。WiFi 和口令放 secrets.h（复制 secrets.example.h 改名），不进仓库。

#if __has_include("secrets.h")
#include "secrets.h"
#endif

// ---------- 网络 ----------
// 填了家里 WiFi 就接入家里（AI 网关所在的网络）；不填则接入小车自己的热点。
#ifndef HOME_WIFI_SSID
#define HOME_WIFI_SSID ""
#endif
#ifndef HOME_WIFI_PASS
#define HOME_WIFI_PASS ""
#endif
#ifndef CAM_TOKEN
#define CAM_TOKEN ""          // 留空 = 不校验；设置后需带 X-Token 头或 ?token=（浏览器 <img> 只能用后者）
#endif
// 接入家庭 WiFi 时必须设口令：画面没有“只读”可言，不设的话同一网络里谁都能看家里的视频。
// 只连小车热点时可以留空（热点本身有 WPA2 密码）。口令规则和小车 API_TOKEN 一样至少 12 位。
static_assert(sizeof(HOME_WIFI_SSID) == 1 || sizeof(CAM_TOKEN) > 1,
              "接入家庭 WiFi 时必须在 secrets.h 里设置 CAM_TOKEN（否则同一网络里谁都能看摄像头画面）");
static_assert(sizeof(CAM_TOKEN) == 1 || sizeof(CAM_TOKEN) > 12, "CAM_TOKEN 至少 12 位");

// 与小车固件的 AP_SSID / AP_PASSWORD 保持一致；小车改了热点密码，这里也要在 secrets.h 里改成一样
#ifndef CAR_AP_SSID
#define CAR_AP_SSID     "Wyvern-Car"
#endif
#ifndef CAR_AP_PASSWORD
#define CAR_AP_PASSWORD "wyvern123"
#endif
#define MDNS_NAME       "wyvern-cam"   // http://wyvern-cam.local
#define HTTP_PORT       80             // /capture /status /control
#define STREAM_PORT     81             // /stream（独立端口，看视频流时不影响拍照）

// ---------- 画面 ----------
// 给 AI 看用 QVGA（320x240）就够，图片小、模型读得快；手机看视频可在 /control 调到 VGA
#define CAM_FRAME_SIZE  FRAMESIZE_QVGA
#define CAM_JPEG_QUALITY 12           // 10..63，越小越清晰、文件越大
#define CAM_VFLIP       0             // 装反了改成 1
#define CAM_HMIRROR     0
#define STREAM_MAX_FPS  15

// ---------- 无线升级（OTA） ----------
// 在 secrets.h 里设置 OTA_PASSWORD（至少 8 位）才会开启。需要带 OTA 的分区表：
// PlatformIO 已在 platformio.ini 里设好；Arduino IDE 选 Partition Scheme = Minimal SPIFFS (1.9MB APP with OTA)。
#ifndef OTA_PASSWORD
#define OTA_PASSWORD ""
#endif
static_assert(sizeof(OTA_PASSWORD) == 1 || sizeof(OTA_PASSWORD) > 8, "OTA_PASSWORD 至少 8 位（留空 = 不开启无线升级）");

// ---------- AI-Thinker ESP32-CAM 引脚（固定，不要改） ----------
#define PWDN_GPIO_NUM   32
#define RESET_GPIO_NUM  -1
#define XCLK_GPIO_NUM   0
#define SIOD_GPIO_NUM   26
#define SIOC_GPIO_NUM   27
#define Y9_GPIO_NUM     35
#define Y8_GPIO_NUM     34
#define Y7_GPIO_NUM     39
#define Y6_GPIO_NUM     36
#define Y5_GPIO_NUM     21
#define Y4_GPIO_NUM     19
#define Y3_GPIO_NUM     18
#define Y2_GPIO_NUM     5
#define VSYNC_GPIO_NUM  25
#define HREF_GPIO_NUM   23
#define PCLK_GPIO_NUM   22
#define FLASH_LED_PIN   4             // 板载补光灯，很亮
#define STATUS_LED_PIN  33            // 背面红灯，低电平亮

#define FW_VERSION "0.2.0"
