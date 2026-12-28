// Wyvern 车载摄像头（AI-Thinker ESP32-CAM）
//
//   GET /capture            一张 JPEG（AI 网关的 look 工具用它）
//   GET :81/stream          MJPEG 视频流（手机网页里看实时画面）
//   GET /status             JSON：分辨率、画质、信号强度等
//   GET /control?res=vga&quality=12&flash=1&vflip=0&hmirror=0   调整参数，返回同 /status
//   GET /                   简单的预览页
//
// 设置了 CAM_TOKEN 时，所有接口需带 X-Token 请求头或 ?token= 参数。
// 网络：填了 secrets.h 里的家庭 WiFi 就接入家里，否则接入小车自己的热点 Wyvern-Car。

#include <Arduino.h>
#include <ESPmDNS.h>
#include <WiFi.h>
#include <wyvern_ota.h>  // 共享库 libraries/Wyvern；只能在这一个源文件里包含

#include "config.h"
#include "esp_camera.h"
#include "esp_http_server.h"
#include "esp_timer.h"

static httpd_handle_t mainServer = nullptr;
static httpd_handle_t streamServer = nullptr;
static bool mdnsStarted = false;
static bool flashOn = false;

// ---------- 鉴权 ----------
static bool sameToken(const char* a, const char* b) {
  // 逐字节比较全部长度，避免按耗时猜口令
  size_t la = strlen(a), lb = strlen(b);
  uint8_t diff = la != lb;
  for (size_t i = 0; i < la && i < lb; i++) diff |= (uint8_t)(a[i] ^ b[i]);
  return diff == 0;
}

static bool queryValue(httpd_req_t* req, const char* key, char* out, size_t len) {
  size_t qlen = httpd_req_get_url_query_len(req);
  if (qlen == 0 || qlen >= 200) return false;
  char q[200];
  if (httpd_req_get_url_query_str(req, q, sizeof(q)) != ESP_OK) return false;
  return httpd_query_key_value(q, key, out, len) == ESP_OK;
}

static bool authorized(httpd_req_t* req) {
  if (strlen(CAM_TOKEN) == 0) return true;
  char buf[65];
  if (httpd_req_get_hdr_value_str(req, "X-Token", buf, sizeof(buf)) == ESP_OK && sameToken(buf, CAM_TOKEN)) return true;
  return queryValue(req, "token", buf, sizeof(buf)) && sameToken(buf, CAM_TOKEN);
}

static esp_err_t deny(httpd_req_t* req) {
  httpd_resp_set_status(req, "401 Unauthorized");
  httpd_resp_set_type(req, "application/json");
  return httpd_resp_sendstr(req, "{\"error\":\"token required\"}");
}

// ---------- 分辨率名称 ----------
struct SizeName {
  const char* name;
  framesize_t size;
};
static const SizeName kSizes[] = {
    {"qqvga", FRAMESIZE_QQVGA}, {"qvga", FRAMESIZE_QVGA}, {"vga", FRAMESIZE_VGA},
    {"svga", FRAMESIZE_SVGA},   {"xga", FRAMESIZE_XGA},
};

static const char* sizeName(framesize_t s) {
  for (const auto& e : kSizes)
    if (e.size == s) return e.name;
  return "other";
}

// ---------- 接口 ----------
static esp_err_t sendStatus(httpd_req_t* req) {
  sensor_t* s = esp_camera_sensor_get();
  // esp_timer 是 64 位微秒计数，不像 millis() 那样 49.7 天归零
  unsigned long uptimeS = (unsigned long)(esp_timer_get_time() / 1000000);
  char json[256];
  snprintf(json, sizeof(json),
           "{\"fw\":\"%s\",\"res\":\"%s\",\"quality\":%d,\"vflip\":%d,\"hmirror\":%d,\"flash\":%d,"
           "\"ip\":\"%s\",\"rssi\":%d,\"psram\":%d,\"uptime_s\":%lu}",
           FW_VERSION, s ? sizeName((framesize_t)s->status.framesize) : "?", s ? s->status.quality : 0,
           s ? s->status.vflip : 0, s ? s->status.hmirror : 0, flashOn ? 1 : 0, WiFi.localIP().toString().c_str(),
           WiFi.RSSI(), psramFound() ? 1 : 0, uptimeS);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  return httpd_resp_sendstr(req, json);
}

static esp_err_t statusHandler(httpd_req_t* req) {
  if (!authorized(req)) return deny(req);
  return sendStatus(req);
}

static esp_err_t controlHandler(httpd_req_t* req) {
  if (!authorized(req)) return deny(req);
  sensor_t* s = esp_camera_sensor_get();
  char v[16];
  if (s && queryValue(req, "res", v, sizeof(v))) {
    for (const auto& e : kSizes)
      if (strcmp(v, e.name) == 0) s->set_framesize(s, e.size);
  }
  if (s && queryValue(req, "quality", v, sizeof(v))) s->set_quality(s, constrain(atoi(v), 10, 63));
  if (s && queryValue(req, "vflip", v, sizeof(v))) s->set_vflip(s, atoi(v) ? 1 : 0);
  if (s && queryValue(req, "hmirror", v, sizeof(v))) s->set_hmirror(s, atoi(v) ? 1 : 0);
  if (queryValue(req, "flash", v, sizeof(v))) {
    flashOn = atoi(v) != 0;
    digitalWrite(FLASH_LED_PIN, flashOn ? HIGH : LOW);
  }
  return sendStatus(req);
}

static esp_err_t captureHandler(httpd_req_t* req) {
  if (!authorized(req)) return deny(req);
  camera_fb_t* fb = esp_camera_fb_get();
  if (!fb) {
    httpd_resp_send_500(req);
    return ESP_FAIL;
  }
  httpd_resp_set_type(req, "image/jpeg");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  httpd_resp_set_hdr(req, "Content-Disposition", "inline; filename=capture.jpg");
  esp_err_t res = httpd_resp_send(req, (const char*)fb->buf, fb->len);
  esp_camera_fb_return(fb);
  return res;
}

#define PART_BOUNDARY "wyvernframe"
static const char* kStreamType = "multipart/x-mixed-replace;boundary=" PART_BOUNDARY;
static const char* kStreamBoundary = "\r\n--" PART_BOUNDARY "\r\n";
static const char* kStreamPart = "Content-Type: image/jpeg\r\nContent-Length: %u\r\n\r\n";

static esp_err_t streamHandler(httpd_req_t* req) {
  if (!authorized(req)) return deny(req);
  httpd_resp_set_type(req, kStreamType);
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  const uint32_t interval = 1000 / STREAM_MAX_FPS;
  char part[64];
  while (true) {
    uint32_t t0 = millis();
    camera_fb_t* fb = esp_camera_fb_get();
    if (!fb) return ESP_FAIL;
    size_t hlen = snprintf(part, sizeof(part), kStreamPart, (unsigned)fb->len);
    esp_err_t res = httpd_resp_send_chunk(req, kStreamBoundary, strlen(kStreamBoundary));
    if (res == ESP_OK) res = httpd_resp_send_chunk(req, part, hlen);
    if (res == ESP_OK) res = httpd_resp_send_chunk(req, (const char*)fb->buf, fb->len);
    esp_camera_fb_return(fb);
    if (res != ESP_OK) return res;  // 浏览器关掉了页面
    uint32_t dt = millis() - t0;
    if (dt < interval) delay(interval - dt);
  }
}

static const char kIndex[] = R"HTML(<!DOCTYPE html>
<html lang="zh-CN"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Wyvern 摄像头</title>
<style>body{margin:0;background:#111;color:#ddd;font-family:sans-serif;text-align:center}
img{width:100%;max-width:640px;image-rendering:auto}a{color:#3fb6a8;margin:0 8px}</style></head>
<body><img id="v" alt="视频流"><p><a href="#" data-r="qvga">QVGA</a><a href="#" data-r="vga">VGA</a>
<a href="#" id="f">补光灯</a><a id="c" target="_blank">拍照</a></p>
<script>
const t=new URLSearchParams(location.search).get('token');const q=t?'?token='+encodeURIComponent(t):'';
const j=q?'&':'?';$=s=>document.querySelector(s);
$('#v').src=location.protocol+'//'+location.hostname+':81/stream'+q;$('#c').href='capture'+q;
let flash=0;document.querySelectorAll('[data-r]').forEach(a=>a.onclick=e=>{e.preventDefault();fetch('control'+q+j+'res='+a.dataset.r)});
$('#f').onclick=e=>{e.preventDefault();flash^=1;fetch('control'+q+j+'flash='+flash)};
</script></body></html>)HTML";

static esp_err_t indexHandler(httpd_req_t* req) {
  httpd_resp_set_type(req, "text/html; charset=utf-8");
  // 不许被别的网站嵌入（防点击劫持），不带 Referer（地址里可能有 ?token=）
  httpd_resp_set_hdr(req, "X-Frame-Options", "DENY");
  httpd_resp_set_hdr(req, "Content-Security-Policy", "frame-ancestors 'none'");
  httpd_resp_set_hdr(req, "Referrer-Policy", "no-referrer");
  return httpd_resp_send(req, kIndex, sizeof(kIndex) - 1);
}

static void registerUri(httpd_handle_t server, const char* uri, esp_err_t (*handler)(httpd_req_t*)) {
  httpd_uri_t u = {};
  u.uri = uri;
  u.method = HTTP_GET;
  u.handler = handler;
  httpd_register_uri_handler(server, &u);
}

static void startServers() {
  httpd_config_t config = HTTPD_DEFAULT_CONFIG();
  config.server_port = HTTP_PORT;
  config.max_uri_handlers = 8;
  if (httpd_start(&mainServer, &config) == ESP_OK) {
    registerUri(mainServer, "/", indexHandler);
    registerUri(mainServer, "/capture", captureHandler);
    registerUri(mainServer, "/status", statusHandler);
    registerUri(mainServer, "/control", controlHandler);
  }
  config.server_port = STREAM_PORT;
  config.ctrl_port += 1;  // 两个服务各用一个控制端口
  if (httpd_start(&streamServer, &config) == ESP_OK) {
    registerUri(streamServer, "/stream", streamHandler);
  }
}

// ---------- 摄像头 ----------
static bool initCamera() {
  camera_config_t config = {};
  config.ledc_channel = LEDC_CHANNEL_0;
  config.ledc_timer = LEDC_TIMER_0;
  config.pin_d0 = Y2_GPIO_NUM;
  config.pin_d1 = Y3_GPIO_NUM;
  config.pin_d2 = Y4_GPIO_NUM;
  config.pin_d3 = Y5_GPIO_NUM;
  config.pin_d4 = Y6_GPIO_NUM;
  config.pin_d5 = Y7_GPIO_NUM;
  config.pin_d6 = Y8_GPIO_NUM;
  config.pin_d7 = Y9_GPIO_NUM;
  config.pin_xclk = XCLK_GPIO_NUM;
  config.pin_pclk = PCLK_GPIO_NUM;
  config.pin_vsync = VSYNC_GPIO_NUM;
  config.pin_href = HREF_GPIO_NUM;
  config.pin_sccb_sda = SIOD_GPIO_NUM;
  config.pin_sccb_scl = SIOC_GPIO_NUM;
  config.pin_pwdn = PWDN_GPIO_NUM;
  config.pin_reset = RESET_GPIO_NUM;
  config.xclk_freq_hz = 20000000;
  config.pixel_format = PIXFORMAT_JPEG;
  config.frame_size = CAM_FRAME_SIZE;
  config.jpeg_quality = CAM_JPEG_QUALITY;
  if (psramFound()) {
    // 两个缓冲区、总取最新一帧：AI 拍照拿到的一定是当下的画面，不是几百毫秒前的
    config.fb_count = 2;
    config.fb_location = CAMERA_FB_IN_PSRAM;
    config.grab_mode = CAMERA_GRAB_LATEST;
  } else {
    config.fb_count = 1;
    config.fb_location = CAMERA_FB_IN_DRAM;
    config.grab_mode = CAMERA_GRAB_WHEN_EMPTY;
  }
  esp_err_t err = esp_camera_init(&config);
  if (err != ESP_OK) {
    Serial.printf("[cam] 初始化失败 0x%x：检查排线是否插好、供电是否足够（5V 2A）\n", err);
    return false;
  }
  sensor_t* s = esp_camera_sensor_get();
  s->set_vflip(s, CAM_VFLIP);
  s->set_hmirror(s, CAM_HMIRROR);
  return true;
}

// ---------- WiFi ----------
static void startWifi() {
  bool home = strlen(HOME_WIFI_SSID) > 0;
  const char* ssid = home ? HOME_WIFI_SSID : CAR_AP_SSID;
  const char* pass = home ? HOME_WIFI_PASS : CAR_AP_PASSWORD;
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);  // 关闭省电，视频流更稳
  WiFi.setAutoReconnect(true);
  WiFi.begin(ssid, pass);
  Serial.printf("[wifi] 连接 %s", ssid);
  uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 15000) {
    delay(300);
    Serial.print('.');
  }
  Serial.println();
}

// 无线升级开始前先关掉视频流（最占 CPU 和带宽）；升级失败就重启，干净地回到旧固件
static void stopStreamForOta() {
  if (streamServer) {
    httpd_stop(streamServer);
    streamServer = nullptr;
  }
}

static void restartAfterOta() {
  delay(200);
  ESP.restart();
}

void setup() {
  Serial.begin(115200);
  pinMode(FLASH_LED_PIN, OUTPUT);
  digitalWrite(FLASH_LED_PIN, LOW);
  pinMode(STATUS_LED_PIN, OUTPUT);
  digitalWrite(STATUS_LED_PIN, HIGH);  // 熄灭

  if (!initCamera()) {
    delay(5000);
    ESP.restart();
  }
  startWifi();
  startServers();
}

void loop() {
  bool connected = WiFi.status() == WL_CONNECTED;
  if (connected && !mdnsStarted) {
    mdnsStarted = MDNS.begin(MDNS_NAME);
    if (mdnsStarted) {
      MDNS.addService("http", "tcp", HTTP_PORT);
      Serial.printf("[cam] http://%s  或  http://%s.local\n", WiFi.localIP().toString().c_str(), MDNS_NAME);
      wyvern::ota::begin(MDNS_NAME, OTA_PASSWORD, stopStreamForOta, restartAfterOta);
    }
  }
  wyvern::ota::handle();
  // 背面红灯：已连网常亮，未连网慢闪
  digitalWrite(STATUS_LED_PIN, connected ? LOW : ((millis() / 500) % 2 ? LOW : HIGH));
  delay(50);
}
