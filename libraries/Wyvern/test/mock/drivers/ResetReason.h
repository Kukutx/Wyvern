#pragma once
// 模拟 mbed 的复位原因
#include "../mock_watchdog.h"

typedef enum {
  RESET_REASON_POWER_ON,
  RESET_REASON_PIN_RESET,
  RESET_REASON_BROWN_OUT,
  RESET_REASON_SOFTWARE,
  RESET_REASON_WATCHDOG,
  RESET_REASON_LOCKUP,
  RESET_REASON_UNKNOWN
} reset_reason_t;

namespace mbed {
class ResetReason {
 public:
  static reset_reason_t get() {
    return mock::watchdog().resetByWatchdog ? RESET_REASON_WATCHDOG : RESET_REASON_POWER_ON;
  }
};
}  // namespace mbed
