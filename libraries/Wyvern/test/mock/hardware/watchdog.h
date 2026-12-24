#pragma once
// 模拟 pico-sdk 的 hardware/watchdog.h（arduino-pico 核心自带）
#include "../mock_watchdog.h"

// 上次复位是 watchdog_enable() 开启的看门狗超时引起的（不含 watchdog_reboot() 这类软件重启）
inline bool watchdog_enable_caused_reboot() { return mock::watchdog().resetByWatchdog; }
