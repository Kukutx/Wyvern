#pragma once
// 网页与 HTTP 接口。接口格式见 ../../docs/api.md，输出由 report.h 和 provision.h 生成。

#include <Arduino.h>
#include <WebServer.h>
#include <WiFi.h>
#include <stdlib.h>

#include "config.h"
#include "config_store.h"
#include "net.h"
#include "provision.h"
#include "report.h"
#include "state.h"
#include "web_page.h"

namespace web {

inline WebServer& server() {
  static WebServer s(HTTP_PORT);
  return s;
}

// 分块发送：边生成边发，历史数据再长也不用占一整块内存
struct ChunkSink {
  void write(const char* s, size_t n) { server().sendContent(s, n); }
};

inline void beginChunked(const char* type) {
  server().setContentLength(CONTENT_LENGTH_UNKNOWN);
  server().sendHeader("Cache-Control", "no-store");
  server().send(200, type, "");
}

inline void endChunked() { server().sendContent(""); }

// ?minutes=N → 要输出的桶数，限制在 1 到 HISTORY_SIZE；不带参数时输出全部
inline size_t requestedBuckets() {
  if (!server().hasArg("minutes")) return HISTORY_SIZE;
  const long minutes = strtol(server().arg("minutes").c_str(), nullptr, 10);
  if (minutes <= 0) return 1;
  const unsigned long buckets = (static_cast<unsigned long>(minutes) * 60UL + HISTORY_BUCKET_S - 1) /
                                HISTORY_BUCKET_S;
  return buckets > HISTORY_SIZE ? HISTORY_SIZE : static_cast<size_t>(buckets);
}

// ---- 访问控制（只用于设置页和设置接口） ----

// 请求是经设备热点进来的
inline bool viaAp() { return net::apActive() && server().client().localIP() == WiFi.softAPIP(); }

// Host 头是本机地址（热点 IP、局域网 IP 或 <节点 ID>.local），防 DNS 重绑定
inline bool hostIsLocal() {
  String h = server().hostHeader();
  const int colon = h.indexOf(':');
  if (colon >= 0) h = h.substring(0, colon);
  h.toLowerCase();
  if (h.length() == 0) return false;
  if (net::apActive() && h == WiFi.softAPIP().toString()) return true;
  if (net::connected() && h == WiFi.localIP().toString()) return true;
  return h == String(node::state().id) + ".local";
}

// 连热点后手机访问任何网址（包括系统的联网检测）都跳到设置页，系统会自动弹出它
inline bool captiveRedirect() {
  if (!viaAp() || hostIsLocal()) return false;
  server().sendHeader("Location", String("http://") + WiFi.softAPIP().toString() + "/setup", true);
  server().send(302, "text/plain", "");
  return true;
}

inline void sendJson(int code, const char* body) {
  server().sendHeader("Cache-Control", "no-store");
  server().send(code, "application/json", body);
}

// 读取或修改网络设置的前提：
// 1. Host 是本机地址，并带自定义头 X-Wyvern（别的网站的页面发不出这样的请求，防跨站请求伪造）；
// 2. 经设备热点访问，或者在局域网里用 OTA 口令登录（用户名 admin，摘要认证，口令不以明文传输）。
// 没设 OTA_PASSWORD 时只能经热点修改。
inline bool allowConfig() {
  WebServer& s = server();
  if (!hostIsLocal() || !s.hasHeader("X-Wyvern")) {
    sendJson(403, "{\"ok\":false,\"error\":\"forbidden\"}");
    return false;
  }
  if (viaAp()) return true;
  if (OTA_PASSWORD[0] != '\0') {
    if (s.authenticate("admin", OTA_PASSWORD)) return true;
    s.requestAuthentication(DIGEST_AUTH, PROJECT_NAME, "{\"ok\":false,\"error\":\"auth\"}");
    return false;
  }
  sendJson(403, "{\"ok\":false,\"error\":\"hotspot_only\"}");
  return false;
}

struct Restart {
  bool pending = false;
  uint32_t atMs = 0;
};

inline Restart& restart() {
  static Restart r;
  return r;
}

inline void handleIndex() {
  if (captiveRedirect()) return;
  server().sendHeader("Cache-Control", "no-cache");
  server().send_P(200, "text/html; charset=utf-8", kIndexHtml, sizeof(kIndexHtml) - 1);
}

inline void handleNow() {
  char buf[384];
  env::BufferSink sink(buf, sizeof(buf));
  {
    env::TextOut<env::BufferSink> o(sink);
    env::writeNowJson(o, node::snapshot());
  }
  server().sendHeader("Cache-Control", "no-store");
  server().send(200, "application/json", buf);
}

inline void handleInfo() {
  char buf[512];
  env::BufferSink sink(buf, sizeof(buf));
  {
    env::TextOut<env::BufferSink> o(sink);
    env::writeInfoJson(o, node::snapshot(), SAMPLE_PERIOD_MS / 1000UL, HISTORY_BUCKET_S,
                       HISTORY_SIZE);
  }
  server().sendHeader("Cache-Control", "no-store");
  server().send(200, "application/json", buf);
}

inline void handleHistoryJson() {
  const size_t n = requestedBuckets();
  beginChunked("application/json");
  {
    ChunkSink sink;
    env::TextOut<ChunkSink> o(sink);
    env::writeHistoryJson(o, node::state().history.ring(), n, HISTORY_BUCKET_S, node::historyAgeS());
  }
  endChunked();
}

inline void handleHistoryCsv() {
  const size_t n = requestedBuckets();
  char disposition[80];
  snprintf(disposition, sizeof(disposition), "attachment; filename=\"%s-history.csv\"",
           node::state().id);
  server().sendHeader("Content-Disposition", disposition);
  beginChunked("text/csv; charset=utf-8");
  {
    ChunkSink sink;
    env::TextOut<ChunkSink> o(sink);
    env::writeHistoryCsv(o, node::state().history.ring(), n, HISTORY_BUCKET_S, node::historyAgeS());
  }
  endChunked();
}

inline void handleMetrics() {
  beginChunked("text/plain; version=0.0.4; charset=utf-8");
  {
    ChunkSink sink;
    env::TextOut<ChunkSink> o(sink);
    env::writeMetrics(o, node::snapshot());
  }
  endChunked();
}

// ---- 网页配网 ----

inline void handleSetupPage() {
  // 局域网里设了 OTA 口令时，打开页面就先登录，后面的接口请求会自动带上凭据
  if (!viaAp() && OTA_PASSWORD[0] != '\0' && hostIsLocal() && !server().authenticate("admin", OTA_PASSWORD)) {
    server().requestAuthentication(DIGEST_AUTH, PROJECT_NAME);
    return;
  }
  server().sendHeader("Cache-Control", "no-cache");
  server().send_P(200, "text/html; charset=utf-8", kSetupHtml, sizeof(kSetupHtml) - 1);
}

inline void handleConfigGet() {
  if (!allowConfig()) return;
  char buf[512];
  env::BufferSink sink(buf, sizeof(buf));
  {
    env::TextOut<env::BufferSink> o(sink);
    env::writeConfigJson(o, node::state().cfg, viaAp(), node::state().cfgSaved);
  }
  sendJson(200, buf);
}

inline void handleConfigPost() {
  if (!allowConfig()) return;
  node::State& st = node::state();
  const String body = server().arg("plain");  // 页面以 text/plain 发送表单编码的内容，由 provision.h 解析
  env::NetConfig next = st.cfg;
  const env::ConfigError e = env::applyForm(next, body.c_str());
  char buf[160];
  if (e != env::ConfigError::None) {
    snprintf(buf, sizeof(buf), "{\"ok\":false,\"field\":\"%s\"}", env::configErrorField(e));
    sendJson(400, buf);
    return;
  }
  if (!store::save(next)) {
    sendJson(500, "{\"ok\":false,\"error\":\"save\"}");
    return;
  }
  char id[40];
  env::makeNodeId(id, sizeof(id), next.name, st.mac);
  snprintf(buf, sizeof(buf), "{\"ok\":true,\"restart_ms\":1500,\"url\":\"http://%s.local/\"}", id);
  sendJson(200, buf);
  Serial.printf("[cfg] 网页保存了新设置（Wi-Fi \"%s\"），1.5 秒后重启\n", next.ssid);
  restart().pending = true;
  restart().atMs = millis();
}

// 附近的 Wi-Fi。扫描在后台进行（约 3 秒），页面每秒问一次直到 scanning 为 false。
inline void handleScan() {
  if (!allowConfig()) return;
  const int16_t n = WiFi.scanComplete();
  if (n == WIFI_SCAN_RUNNING) {
    sendJson(200, "{\"scanning\":true,\"networks\":[]}");
    return;
  }
  if (n < 0 || server().hasArg("refresh")) {  // 还没扫过、上次失败，或要求重扫
    WiFi.scanDelete();
    WiFi.scanNetworks(true);
    if (n < 0) {
      sendJson(200, "{\"scanning\":true,\"networks\":[]}");
      return;
    }
  }
  static env::ScanEntry entries[24];
  size_t count = 0;
  for (int16_t i = 0; i < n && count < sizeof(entries) / sizeof(entries[0]); ++i) {
    env::copyText(entries[count].ssid, sizeof(entries[count].ssid), WiFi.SSID(i).c_str());
    entries[count].rssi = WiFi.RSSI(i);
    entries[count].open = WiFi.encryptionType(i) == WIFI_AUTH_OPEN;
    ++count;
  }
  count = env::tidyScan(entries, count);
  char buf[2048];
  env::BufferSink sink(buf, sizeof(buf));
  {
    env::TextOut<env::BufferSink> o(sink);
    env::writeScanJson(o, entries, count, server().hasArg("refresh"));
  }
  sendJson(200, buf);
}

inline void handleNotFound() {
  if (captiveRedirect()) return;
  server().send(404, "application/json", "{\"error\":\"not found\"}");
}

inline void begin() {
  WebServer& s = server();
  s.enableCORS(true);  // 允许别的网页（如 Grafana 面板）直接读数据接口；设置接口另有保护，见 allowConfig()
  static const char* headers[] = {"X-Wyvern"};
  s.collectHeaders(headers, 1);
  s.on("/", HTTP_GET, handleIndex);
  s.on("/api/now", HTTP_GET, handleNow);
  s.on("/api/info", HTTP_GET, handleInfo);
  s.on("/api/history", HTTP_GET, handleHistoryJson);
  s.on("/api/history.csv", HTTP_GET, handleHistoryCsv);
  s.on("/metrics", HTTP_GET, handleMetrics);
  s.on("/setup", HTTP_GET, handleSetupPage);
  s.on("/api/config", HTTP_GET, handleConfigGet);
  s.on("/api/config", HTTP_POST, handleConfigPost);
  s.on("/api/scan", HTTP_GET, handleScan);
  s.on("/favicon.ico", HTTP_GET, []() { server().send(204); });
  s.onNotFound(handleNotFound);
  s.begin();
}

inline void loop() {
  server().handleClient();
  if (restart().pending && millis() - restart().atMs >= 1500UL) {  // 先让响应发出去
    Serial.flush();
    ESP.restart();
  }
}

}  // namespace web
