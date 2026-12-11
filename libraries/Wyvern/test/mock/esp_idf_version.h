#pragma once
// 模拟 ESP-IDF 版本号：Arduino 核心 2.x 基于 IDF 4.4，3.x 基于 IDF 5.x
#if defined(MOCK_ESP32_CORE) && MOCK_ESP32_CORE >= 3
#define ESP_IDF_VERSION_MAJOR 5
#else
#define ESP_IDF_VERSION_MAJOR 4
#endif
