#pragma once
// 无线升级（OTA）：同一网络里用 PlatformIO（env:esp32dev-ota）或 Arduino IDE 的“网络端口”上传固件，
// 不用每次插 USB 线。小车（firmware/SmartCar/ota.h）和摄像头（camera/WyvernCam/ota.h）是同一份代码，CI 会比对。
//
// 安全：
// - 只有设置了 OTA_PASSWORD 才开启。ArduinoOTA 用口令做挑战应答（MD5），口令本身不在网络上传。
// - 开始写入前调用 onStart：调用方在这里停车、关掉电机驱动。升级过程中 loop 被占住，不处理任何指令。
// - 成功后芯片自动重启；失败（断网、口令错、校验不过）时调用 onAbort，旧固件继续运行。
// - loop 任务挂在任务看门狗上时（共享库的 motor_guard 会这么做），写入过程中按进度喂狗，避免中途重启。
#include <Arduino.h>
#include <ArduinoOTA.h>
#include <ESPmDNS.h>
#include <esp_task_wdt.h>

namespace ota {

using Hook = void (*)();

constexpr uint16_t kPort = 3232;  // espota 默认端口

struct State {
  Hook onStart = nullptr;
  Hook onAbort = nullptr;
  bool enabled = false;
  bool running = false;
  uint8_t lastPct = 255;
};

inline State& state() {
  static State s;
  return s;
}

inline void feedWatchdog() {
  if (esp_task_wdt_status(nullptr) == ESP_OK) esp_task_wdt_reset();
}

// 在 WiFi 和 mDNS 都启动之后调用。password 为空时不开启，返回 false。
inline bool begin(const char* hostname, const char* password, Hook onStart, Hook onAbort) {
  State& s = state();
  if (password == nullptr || password[0] == '\0') {
    Serial.println("[ota] 没有设置 OTA_PASSWORD，无线升级关闭");
    return false;
  }
  s.onStart = onStart;
  s.onAbort = onAbort;
  ArduinoOTA.setPort(kPort);
  ArduinoOTA.setHostname(hostname);
  ArduinoOTA.setPassword(password);
  ArduinoOTA.setMdnsEnabled(false);  // mDNS 由调用方启动；这里只追加 OTA 服务，避免重复初始化
  ArduinoOTA.onStart([] {
    State& st = state();
    st.running = true;
    st.lastPct = 255;
    if (st.onStart) st.onStart();
    Serial.printf("[ota] 开始接收%s\n", ArduinoOTA.getCommand() == U_FLASH ? "固件" : "文件系统");
  });
  ArduinoOTA.onProgress([](unsigned int done, unsigned int total) {
    State& st = state();
    feedWatchdog();
    uint8_t pct = total ? (uint8_t)(done * 100ULL / total) : 0;
    if (pct / 10 != st.lastPct / 10) {
      st.lastPct = pct;
      Serial.printf("[ota] %u%%\n", pct);
    }
  });
  ArduinoOTA.onEnd([] { Serial.println("[ota] 完成，重启"); });
  ArduinoOTA.onError([](ota_error_t err) {
    State& st = state();
    const char* why = err == OTA_AUTH_ERROR      ? "口令不对"
                      : err == OTA_BEGIN_ERROR   ? "空间不够或分区表不支持 OTA"
                      : err == OTA_CONNECT_ERROR ? "连不回电脑"
                      : err == OTA_RECEIVE_ERROR ? "接收中断"
                                                 : "写入或校验失败";
    Serial.printf("[ota] 失败：%s，继续运行当前固件\n", why);
    if (st.running && st.onAbort) st.onAbort();
    st.running = false;
  });
  ArduinoOTA.begin();
  MDNS.enableArduino(kPort, true);
  s.enabled = true;
  Serial.printf("[ota] 已开启：%s.local 端口 %u\n", hostname, kPort);
  return true;
}

// 每次 loop 调用一次。有升级请求时会在这里阻塞到升级结束。
inline void handle() {
  if (state().enabled) ArduinoOTA.handle();
}

inline bool enabled() { return state().enabled; }

}  // namespace ota
