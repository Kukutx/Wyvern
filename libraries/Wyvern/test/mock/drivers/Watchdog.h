#pragma once
// 模拟 mbed::Watchdog（RP2040 上限 8388 ms，不支持 stop）
#include "../mock_watchdog.h"

namespace mbed {
class Watchdog {
 public:
  static Watchdog& get_instance() {
    static Watchdog w;
    return w;
  }
  bool start(uint32_t timeout) {
    if (timeout == 0 || timeout > get_max_timeout()) return false;  // 真库在这里断言
    mock::watchdog().enabled = true;
    mock::watchdog().timeoutMs = timeout;
    return true;
  }
  bool stop() { return false; }
  uint32_t get_timeout() const { return mock::watchdog().timeoutMs; }
  uint32_t get_max_timeout() const { return 8388; }
  bool is_running() const { return mock::watchdog().enabled; }
  void kick() { mock::watchdog().feeds++; }
};
}  // namespace mbed
