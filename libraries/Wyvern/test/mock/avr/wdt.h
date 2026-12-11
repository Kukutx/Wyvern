#pragma once
// 模拟 avr-libc 的 avr/wdt.h
#include "../mock_watchdog.h"

#define WDTO_15MS 0
#define WDTO_30MS 1
#define WDTO_60MS 2
#define WDTO_120MS 3
#define WDTO_250MS 4
#define WDTO_500MS 5
#define WDTO_1S 6
#define WDTO_2S 7
#define WDTO_4S 8
#define WDTO_8S 9

inline void wdt_enable(const uint8_t value) {
  mock::watchdog().enabled = true;
  mock::watchdog().avrSlot = value;
}
inline void wdt_reset() { mock::watchdog().feeds++; }
inline void wdt_disable() { mock::watchdog().enabled = false; }
