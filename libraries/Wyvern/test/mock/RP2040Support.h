#pragma once
// 模拟 arduino-pico 核心的 rp2040 对象（只有看门狗部分）。真核心由 Arduino.h 包含它。
// 真核心的 wdt_begin 直接调用 pico-sdk 的 watchdog_enable：RP2040 上超过约 8.3 秒是无效参数，
// 这里照此不开启，库没有先限幅时测试就能发现。
#include "mock_watchdog.h"

class RP2040 {
 public:
  void wdt_begin(uint32_t delay_ms) {
    if (delay_ms > 8388) return;
    mock::watchdog().enabled = true;
    mock::watchdog().timeoutMs = delay_ms;
  }
  void wdt_reset() { mock::watchdog().feeds++; }
};

static RP2040 rp2040 __attribute__((unused));
