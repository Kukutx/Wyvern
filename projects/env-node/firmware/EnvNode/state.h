#pragma once
// 节点的运行状态：只有一份，网页、MQTT、串口都从这里读。

#include <Arduino.h>
#include <WiFi.h>
#include <esp_timer.h>
#include <stdio.h>

#include "config.h"
#include "node_logic.h"
#include "provision.h"
#include "report.h"
#include "sensors.h"

namespace node {

struct State {
  char id[40] = {0};      // 节点 ID，如 env-node-a1b2c3
  uint8_t mac[6] = {0};   // 出厂 MAC，节点 ID 的后缀由它来
  env::NetConfig cfg{};   // 网络设置：网页里保存的，否则是 secrets.h 里编译进去的
  bool cfgSaved = false;  // cfg 来自网页保存的设置
  char ip[16] = "0.0.0.0";
  env::Recorder<HISTORY_SIZE> history{HISTORY_BUCKET_S * 1000UL};
  env::Health health{SENSOR_FAIL_LIMIT};
  env::Sample last = env::emptySample();  // 最近一次成功的读数（已校准）
  uint32_t lastOkMs = 0;
  bool everOk = false;
  bool mqtt = false;
  env::Identify identify{IDENTIFY_MS};
};

inline State& state() {
  static State s;
  return s;
}

// millis() 是 32 位，约 49.7 天回绕；运行时间用 64 位的 esp_timer 计算
inline uint32_t uptimeS() { return static_cast<uint32_t>(esp_timer_get_time() / 1000000LL); }

// 至少成功读过一次，且最近没有连续失败
inline bool sensorOk() { return state().everOk && state().health.ok(); }

// 汇总当前状态，交给 report.h 生成各种输出
inline env::Snapshot snapshot() {
  State& s = state();
  const bool wifi = WiFi.status() == WL_CONNECTED;
  const IPAddress addr = wifi ? WiFi.localIP() : WiFi.softAPIP();
  snprintf(s.ip, sizeof(s.ip), "%u.%u.%u.%u", addr[0], addr[1], addr[2], addr[3]);

  env::Snapshot snap;
  snap.nodeId = s.id;
  snap.fw = FW_VERSION;
  snap.sensor = sensors::name();
  snap.uptimeS = uptimeS();
  snap.sensorOk = sensorOk();
  snap.sensorErrors = s.health.totalFailures();
  snap.now = s.last;
  snap.ageS = s.everOk ? (millis() - s.lastOkMs) / 1000UL : 0;
  snap.hasPressure = sensors::hasPressure();
  snap.wifi = wifi;
  snap.rssi = wifi ? WiFi.RSSI() : 0;
  snap.ip = s.ip;
  snap.mqtt = s.mqtt;
  return snap;
}

// 最新一个历史点距今的秒数
inline uint32_t historyAgeS() {
  const State& s = state();
  if (s.history.ring().size() == 0) return 0;
  return (millis() - s.history.lastCloseMs()) / 1000UL;
}

}  // namespace node
