#pragma once
// 各平台看门狗模拟共用的状态（avr/wdt.h、esp_task_wdt.h、Esp.h、IWatchdog.h、drivers/Watchdog.h）
#include <stdint.h>
#include <string.h>

namespace mock {

struct WatchdogState {
  bool enabled;
  uint32_t timeoutMs;
  int avrSlot;
  uint32_t feeds;
  bool resetByWatchdog;  // 让各平台的“复位原因”报告看门狗
  // ESP32 任务看门狗
  bool twdtInitialized;  // 核心是否已经初始化过
  int twdtInitCalls;
  int twdtReconfigureCalls;
  bool twdtPanic;
  uint32_t twdtIdleMask;
  bool taskSubscribed;
};

inline WatchdogState& watchdog() {
  static WatchdogState w;
  return w;
}

inline void resetWatchdog() {
  memset(&watchdog(), 0, sizeof(WatchdogState));
  watchdog().avrSlot = -1;
}

}  // namespace mock
