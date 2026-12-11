#pragma once
// 模拟 STM32duino 的 IWatchdog 库（超时单位微秒，超出范围时 begin 什么也不做）
#include "mock_watchdog.h"

#define LSI_VALUE 32000U
#define IWDG_TIMEOUT_MIN ((4 * 1000000) / LSI_VALUE)
#define IWDG_TIMEOUT_MAX (((256 * 1000000) / LSI_VALUE) * 0xFFF)

class IWatchdogClass {
 public:
  void begin(uint32_t timeout, uint32_t window = IWDG_TIMEOUT_MAX) {
    (void)window;
    if (timeout < IWDG_TIMEOUT_MIN || timeout > IWDG_TIMEOUT_MAX) return;
    mock::watchdog().enabled = true;
    mock::watchdog().timeoutMs = timeout / 1000u;
  }
  void reload() { mock::watchdog().feeds++; }
  bool isEnabled() { return mock::watchdog().enabled; }
  bool isReset(bool clear = false) {
    bool r = mock::watchdog().resetByWatchdog;
    if (clear) mock::watchdog().resetByWatchdog = false;
    return r;
  }
};

static IWatchdogClass IWatchdog;
