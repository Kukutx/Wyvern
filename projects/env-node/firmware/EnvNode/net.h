#pragma once
// Wi-Fi：连路由器（失败按指数退避重试），开机一段时间连不上就开热点兜底，连上后自动关热点。
// 热点开着时带一个 DNS 服务器，把所有域名解析到本机，手机连上热点会自动弹出设置页（web.h）。
// 连上后启动 mDNS（http://<节点 ID>.local/）和无线升级（设置了 OTA_PASSWORD 时）。

#include <Arduino.h>
#include <DNSServer.h>
#include <ESPmDNS.h>
#include <WiFi.h>
#if !WYVERN_SIM
#include <ArduinoOTA.h>
#endif

#include "config.h"
#include "node_logic.h"
#include "state.h"

namespace net {

// 仿真里只连 Velxio 自带的开放网络
inline const char* ssid() { return WYVERN_SIM ? SIM_WIFI_SSID : node::state().cfg.ssid; }
inline const char* pass() { return WYVERN_SIM ? "" : node::state().cfg.pass; }
inline bool haveSta() { return ssid()[0] != '\0'; }

struct Link {
  env::Backoff retry{WIFI_RETRY_MIN_MS, WIFI_RETRY_MAX_MS};
  uint32_t downSinceMs = 0;
  uint32_t lastTryMs = 0;
  bool connected = false;
  bool ap = false;
  bool mdns = false;
  bool ota = false;
};

inline Link& link() {
  static Link l;
  return l;
}

inline DNSServer& dns() {
  static DNSServer d;
  return d;
}

inline bool apActive() { return link().ap; }
inline bool connected() { return link().connected; }

// 打开热点。仿真里没有热点。
inline void startAp() {
  Link& l = link();
  if (l.ap || WYVERN_SIM) return;
  WiFi.mode(WIFI_AP_STA);  // 保留 STA，热点模式下也能扫描附近的 Wi-Fi
  WiFi.softAP(AP_SSID, AP_PASSWORD);
  dns().start(53, "*", WiFi.softAPIP());
  l.ap = true;
  Serial.printf("[net] 热点 \"%s\" 已打开，连上后访问 http://%s/setup 设置 Wi-Fi\n", AP_SSID,
                WiFi.softAPIP().toString().c_str());
}

inline void stopAp() {
  Link& l = link();
  if (!l.ap) return;
  dns().stop();
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  l.ap = false;
  Serial.println("[net] 热点已关闭");
}

inline void startServices() {
  Link& l = link();
  const char* host = node::state().id;
  if (!l.mdns && MDNS.begin(host)) {
    MDNS.addService("http", "tcp", HTTP_PORT);
    l.mdns = true;
    Serial.printf("[net] 局域网地址 http://%s.local/\n", host);
  }
#if !WYVERN_SIM
  if (!l.ota && OTA_PASSWORD[0] != '\0') {
    ArduinoOTA.setHostname(host);
    ArduinoOTA.setPassword(OTA_PASSWORD);
    ArduinoOTA.onStart([]() { Serial.println("[ota] 开始无线升级"); });
    ArduinoOTA.onError([](ota_error_t e) { Serial.printf("[ota] 升级失败，错误 %u\n", static_cast<unsigned>(e)); });
    ArduinoOTA.begin();
    l.ota = true;
    Serial.println("[ota] 无线升级已开启");
  }
#endif
}

inline void begin() {
  WiFi.persistent(false);                // 账号由 config_store.h 管理，不让 Wi-Fi 库另存一份
  WiFi.setHostname(node::state().id);    // 要在 mode() 之前设置
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(false);          // 重连节奏由下面的退避控制
  link().downSinceMs = millis();
  if (!haveSta()) {
    Serial.println("[net] 还没有设置 Wi-Fi");
    startAp();
  }
}

inline void loop() {
  Link& l = link();
  const uint32_t now = millis();
  const bool up = WiFi.status() == WL_CONNECTED;

  if (up && !l.connected) {
    l.connected = true;
    l.retry.reset();
    Serial.printf("[net] 已连接 \"%s\"，IP %s，信号 %d dBm\n", ssid(),
                  WiFi.localIP().toString().c_str(), WiFi.RSSI());
    stopAp();
  } else if (!up && l.connected) {
    l.connected = false;
    l.downSinceMs = now;
    Serial.println("[net] 连接断开");
  }

  // 有手机连着热点时少重连：连路由器要逐个信道搜索，热点会跟着换信道，手机就掉线了
  const bool apInUse = l.ap && WiFi.softAPgetStationNum() > 0;
  const bool mayTry = !apInUse || now - l.lastTryMs >= WIFI_RETRY_AP_BUSY_MS;
  if (!up && haveSta() && mayTry && l.retry.due(now)) {
    l.lastTryMs = now;
    WiFi.disconnect();
    WiFi.begin(ssid(), pass());
    l.retry.fail(now);  // 连上后在上面复位
    Serial.printf("[net] 正在连接 \"%s\"（失败的话 %lu 秒后重试）\n", ssid(),
                  static_cast<unsigned long>(l.retry.waitMs() / 1000UL));
  }

  if (!up && !l.ap && now - l.downSinceMs >= AP_FALLBACK_MS) startAp();
  if (l.ap) dns().processNextRequest();
  if (up || l.ap) startServices();

#if !WYVERN_SIM
  if (l.ota) ArduinoOTA.handle();
#endif
}

}  // namespace net
