#pragma once
// Wi-Fi：连路由器（失败按指数退避重试），开机一段时间连不上就开热点兜底，连上后自动关热点。
// 连上后启动 mDNS（http://<节点 ID>.local/）和无线升级（设置了 OTA_PASSWORD 时）。

#include <Arduino.h>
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
inline const char* ssid() { return WYVERN_SIM ? SIM_WIFI_SSID : WIFI_SSID; }
inline const char* pass() { return WYVERN_SIM ? "" : WIFI_PASS; }
inline bool haveSta() { return ssid()[0] != '\0'; }

struct Link {
  env::Backoff retry{WIFI_RETRY_MIN_MS, WIFI_RETRY_MAX_MS};
  uint32_t downSinceMs = 0;
  bool connected = false;
  bool ap = false;
  bool mdns = false;
  bool ota = false;
};

inline Link& link() {
  static Link l;
  return l;
}

inline bool apActive() { return link().ap; }
inline bool connected() { return link().connected; }

inline void startAp() {
  Link& l = link();
  if (l.ap) return;
  WiFi.mode(haveSta() ? WIFI_AP_STA : WIFI_AP);
  WiFi.softAP(AP_SSID, AP_PASSWORD);
  l.ap = true;
  Serial.printf("[net] hotspot \"%s\" on, open http://%s/\n", AP_SSID,
                WiFi.softAPIP().toString().c_str());
}

inline void stopAp() {
  Link& l = link();
  if (!l.ap) return;
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  l.ap = false;
  Serial.println("[net] hotspot off");
}

inline void startServices() {
  Link& l = link();
  const char* host = node::state().id;
  if (!l.mdns && MDNS.begin(host)) {
    MDNS.addService("http", "tcp", HTTP_PORT);
    l.mdns = true;
    Serial.printf("[net] mDNS http://%s.local/\n", host);
  }
#if !WYVERN_SIM
  if (!l.ota && OTA_PASSWORD[0] != '\0') {
    ArduinoOTA.setHostname(host);
    ArduinoOTA.setPassword(OTA_PASSWORD);
    ArduinoOTA.onStart([]() { Serial.println("[ota] update started"); });
    ArduinoOTA.onError([](ota_error_t e) { Serial.printf("[ota] error %u\n", static_cast<unsigned>(e)); });
    ArduinoOTA.begin();
    l.ota = true;
    Serial.println("[ota] ready");
  }
#endif
}

inline void begin() {
  WiFi.persistent(false);                // 不把账号写进闪存，以 secrets.h 为准
  WiFi.setHostname(node::state().id);    // 要在 mode() 之前设置
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(false);          // 重连节奏由下面的退避控制
  link().downSinceMs = millis();
  if (!haveSta()) {
    Serial.println("[net] no Wi-Fi configured (see secrets.example.h)");
    if (!WYVERN_SIM) startAp();
  }
}

inline void loop() {
  Link& l = link();
  const uint32_t now = millis();
  const bool up = WiFi.status() == WL_CONNECTED;

  if (up && !l.connected) {
    l.connected = true;
    l.retry.reset();
    Serial.printf("[net] connected to \"%s\", ip %s, rssi %d dBm\n", ssid(),
                  WiFi.localIP().toString().c_str(), WiFi.RSSI());
    stopAp();
  } else if (!up && l.connected) {
    l.connected = false;
    l.downSinceMs = now;
    Serial.println("[net] connection lost");
  }

  if (!up && haveSta() && l.retry.due(now)) {
    WiFi.disconnect();
    WiFi.begin(ssid(), pass());
    l.retry.fail(now);  // 连上后在上面复位
    Serial.printf("[net] connecting to \"%s\" (next try in %lus if it fails)\n", ssid(),
                  static_cast<unsigned long>(l.retry.waitMs() / 1000UL));
  }

  if (!up && !WYVERN_SIM && !l.ap && now - l.downSinceMs >= AP_FALLBACK_MS) startAp();
  if (up || l.ap) startServices();

#if !WYVERN_SIM
  if (l.ota) ArduinoOTA.handle();
#endif
}

}  // namespace net
