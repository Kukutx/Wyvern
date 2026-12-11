#pragma once
// Wi-Fi：连路由器（失败按指数退避重试），开机一段时间连不上就开热点兜底，连上后自动关热点。
// 热点开着时带一个 DNS 服务器，把所有域名解析到本机，手机连上热点会自动弹出设置页（web.h）。
// 连上后启动 mDNS（http://<节点 ID>.local/）和无线升级（设置了 OTA_PASSWORD 时）。
// 无线升级用共享库的 wyvern_ota.h（和智能小车同一份）：口令连续输错就暂停、设备空闲才开端口、
// 新固件稳定运行 30 秒才确认，之前重启自动回到旧固件。

#include <Arduino.h>
#include <DNSServer.h>
#include <ESPmDNS.h>
#include <WiFi.h>
#if !WYVERN_SIM
#include <wyvern_ota.h>  // 定义了全局符号，整个程序只能有这一处包含（net.h 只被 EnvNode.ino 包含）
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
  wyvern::Backoff retry{WIFI_RETRY_MIN_MS, WIFI_RETRY_MAX_MS};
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
  // 在 mDNS 之后开启：OTA 服务登记在 mDNS 里，Arduino IDE 的“网络端口”和 espota 靠它找到设备。
  // 节点升级时没有要先停的执行器，所以不需要 onStart / onAbort
  if (!l.ota && l.mdns && OTA_PASSWORD[0] != '\0') l.ota = wyvern::ota::begin(host, OTA_PASSWORD, nullptr, nullptr);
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
  wyvern::ota::handle();  // 每轮都调用，没设口令也要：它负责确认刚升级的固件
#endif
}

}  // namespace net
