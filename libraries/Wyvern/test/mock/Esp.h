#pragma once
// 模拟 ESP8266 核心的 ESP 对象（看门狗、复位原因）。真核心由 Arduino.h 包含它。
#include "mock_watchdog.h"
#include "user_interface.h"

class EspClass {
 public:
  static void wdtEnable(uint32_t timeoutMs = 0) {
    (void)timeoutMs;
    mock::watchdog().enabled = true;
  }
  static void wdtDisable() { mock::watchdog().enabled = false; }
  static void wdtFeed() { mock::watchdog().feeds++; }
  static rst_info* getResetInfoPtr() {
    static rst_info info;
    info = rst_info();
    info.reason = mock::watchdog().resetByWatchdog ? REASON_SOFT_WDT_RST : REASON_DEFAULT_RST;
    return &info;
  }
};

static EspClass ESP;
