#pragma once
// 模拟 ESP-IDF 的任务看门狗：IDF 4.4（init 按秒，已初始化时改超时）和 IDF 5.x（结构体配置，已初始化要 reconfigure）
#include <stdint.h>

#include "esp_idf_version.h"
#include "mock_watchdog.h"

typedef int esp_err_t;
typedef void* TaskHandle_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_NOT_FOUND 0x105

#if ESP_IDF_VERSION_MAJOR >= 5
typedef struct {
  uint32_t timeout_ms;
  uint32_t idle_core_mask;
  bool trigger_panic;
} esp_task_wdt_config_t;

inline esp_err_t esp_task_wdt_init(const esp_task_wdt_config_t* config) {
  mock::WatchdogState& w = mock::watchdog();
  w.twdtInitCalls++;
  if (w.twdtInitialized) return ESP_ERR_INVALID_STATE;
  w.twdtInitialized = true;
  w.timeoutMs = config->timeout_ms;
  w.twdtIdleMask = config->idle_core_mask;
  w.twdtPanic = config->trigger_panic;
  return ESP_OK;
}

inline esp_err_t esp_task_wdt_reconfigure(const esp_task_wdt_config_t* config) {
  mock::WatchdogState& w = mock::watchdog();
  w.twdtReconfigureCalls++;
  if (!w.twdtInitialized) return ESP_ERR_INVALID_STATE;
  w.timeoutMs = config->timeout_ms;
  w.twdtIdleMask = config->idle_core_mask;
  w.twdtPanic = config->trigger_panic;
  return ESP_OK;
}
#else
inline esp_err_t esp_task_wdt_init(uint32_t timeoutSeconds, bool panic) {
  mock::WatchdogState& w = mock::watchdog();
  w.twdtInitCalls++;
  w.twdtInitialized = true;
  w.timeoutMs = timeoutSeconds * 1000u;
  w.twdtPanic = panic;
  return ESP_OK;
}
#endif

inline esp_err_t esp_task_wdt_add(TaskHandle_t task) {
  (void)task;
  mock::WatchdogState& w = mock::watchdog();
  if (!w.twdtInitialized) return ESP_ERR_INVALID_STATE;
  if (w.taskSubscribed) return ESP_ERR_INVALID_ARG;  // 已订阅
  w.taskSubscribed = true;
  w.enabled = true;
  return ESP_OK;
}

inline esp_err_t esp_task_wdt_status(TaskHandle_t task) {
  (void)task;
  return mock::watchdog().taskSubscribed ? ESP_OK : ESP_ERR_NOT_FOUND;
}

inline esp_err_t esp_task_wdt_delete(TaskHandle_t task) {
  (void)task;
  mock::WatchdogState& w = mock::watchdog();
  if (!w.taskSubscribed) return ESP_ERR_INVALID_ARG;
  w.taskSubscribed = false;
  w.enabled = false;
  return ESP_OK;
}

inline esp_err_t esp_task_wdt_reset() {
  mock::WatchdogState& w = mock::watchdog();
  if (!w.taskSubscribed) return ESP_ERR_NOT_FOUND;
  w.feeds++;
  return ESP_OK;
}
