#pragma once
// 硬件看门狗：程序卡死（死循环、等不到外设、跑飞）时自动复位。各平台接口统一成 begin / feed。
//
//   wyvern::Watchdog wdt;
//   void setup() {
//     if (wyvern::Watchdog::causedLastReset()) Serial.println("[wdt] 上次是看门狗复位");
//     wdt.begin(4000);  // 4 秒内没喂狗就复位
//   }
//   void loop() {
//     wdt.feed();
//     ...
//   }
//
// - 超时取平台支持的、不小于 timeoutMs 的最近一档；超过平台上限时取上限。实际值用 timeoutMs() 查。
// - 只在 loop() 里喂狗。在定时器中断或别的任务里喂，主循环卡死了看门狗也不会动作。
// - 中间有长时间阻塞的操作（连 WiFi、OTA 写 flash）时，在里面也喂，或者把超时设得比它长。
// - 各平台的差别：
//   - AVR：avr/wdt.h，15 ms 到 8 s 共十档（标称值，内部振荡器误差较大），可以关闭。
//     老版 Nano 的引导程序不处理看门狗复位，会反复重启，要换成 Optiboot（Uno 自带）。
//     引导程序会清掉复位原因，causedLastReset() 总是 false。
//   - ESP32：任务看门狗（TWDT），订阅调用 begin() 的任务。核心 2.x 按秒取整，3.x 按毫秒。
//     超时是全局设置，对已订阅的空闲任务也生效。end() 只退订当前任务。
//   - ESP8266：核心一直开着软件看门狗，约 3.2 秒，不能改；begin() 只是确认它开着。
//   - STM32：IWatchdog 独立看门狗，最长约 26 到 32 秒（取决于 LSI 频率），开启后不能关闭。
//   - RP2040（arduino-pico 核心）：最长约 8.3 秒（RP2350 约 16.7 秒），开启后不能关闭。
//   - Arduino mbed 核心（Pico、Nano 33 BLE 等）：mbed::Watchdog，上限由芯片决定，能否关闭也由芯片决定。
//   - Arduino Uno R4：WDT 库，最长约 5.6 秒，开启后不能关闭，也不能再改超时；causedLastReset() 总是 false。
//   - 其他平台：begin() 返回 false。

#include <stdint.h>

namespace wyvern {
namespace detail {

// AVR 看门狗的十档标称超时：WDTO_15MS = 0 … WDTO_8S = 9
inline uint32_t avrWatchdogMs(uint8_t slot) {
  return slot < 4 ? static_cast<uint32_t>(15) << slot : static_cast<uint32_t>(250) << (slot - 4);
}

// 不小于 ms 的最近一档；都不够时取最后一档。slots 是芯片支持的档数（ATmega328P 等是 10）
inline uint8_t avrWatchdogSlot(uint32_t ms, uint8_t slots) {
  for (uint8_t i = 0; i < slots; i++) {
    if (avrWatchdogMs(i) >= ms) return i;
  }
  return static_cast<uint8_t>(slots - 1);
}

}  // namespace detail
}  // namespace wyvern

#if defined(ARDUINO)
#include <Arduino.h>

#if defined(ARDUINO_ARCH_AVR)
#include <avr/wdt.h>
#define WYVERN_WDT_AVR 1
#elif defined(ARDUINO_ARCH_ESP32)
#include <esp_idf_version.h>
#include <esp_system.h>
#include <esp_task_wdt.h>
#define WYVERN_WDT_ESP32 1
#elif defined(ARDUINO_ARCH_ESP8266)
#include <user_interface.h>
#define WYVERN_WDT_ESP8266 1
#elif defined(ARDUINO_ARCH_STM32)
#include <IWatchdog.h>
#define WYVERN_WDT_STM32 1
#elif defined(ARDUINO_ARCH_MBED)
#if defined(DEVICE_WATCHDOG) && DEVICE_WATCHDOG
#include "drivers/Watchdog.h"
#define WYVERN_WDT_MBED 1
#endif
#if defined(DEVICE_RESET_REASON) && DEVICE_RESET_REASON
#include "drivers/ResetReason.h"
#define WYVERN_WDT_MBED_RESET_REASON 1
#endif
#elif defined(ARDUINO_ARCH_RP2040)
#include <hardware/watchdog.h>  // pico-sdk，arduino-pico 核心自带
#define WYVERN_WDT_RP2040 1
#elif defined(ARDUINO_ARCH_RENESAS)
#include <WDT.h>
#define WYVERN_WDT_RENESAS 1
#endif

namespace wyvern {

class Watchdog {
 public:
  // 开启看门狗（已开启时按新超时重设，Uno R4 除外）。成功返回 true；平台不支持或 timeoutMs 为 0 返回 false
  bool begin(uint32_t timeoutMs) {
    if (timeoutMs == 0) return false;
    uint32_t actual = start(timeoutMs);
    if (actual == 0) return false;
    timeoutMs_ = actual;
    return true;
  }

  // 喂狗；begin() 成功之前什么也不做
  void feed() {
    if (timeoutMs_ == 0) return;
#if defined(WYVERN_WDT_AVR)
    wdt_reset();
#elif defined(WYVERN_WDT_ESP32)
    esp_task_wdt_reset();
#elif defined(WYVERN_WDT_ESP8266)
    ESP.wdtFeed();
#elif defined(WYVERN_WDT_STM32)
    IWatchdog.reload();
#elif defined(WYVERN_WDT_MBED)
    mbed::Watchdog::get_instance().kick();
#elif defined(WYVERN_WDT_RP2040)
    rp2040.wdt_reset();
#elif defined(WYVERN_WDT_RENESAS)
    WDT.refresh();
#endif
  }

  // 关闭看门狗；平台不能关闭时返回 false，看门狗继续运行
  bool end() {
    if (timeoutMs_ == 0) return true;
    bool stopped = false;
#if defined(WYVERN_WDT_AVR)
    wdt_disable();
    stopped = true;
#elif defined(WYVERN_WDT_ESP32)
    stopped = esp_task_wdt_delete(nullptr) == ESP_OK;
#elif defined(WYVERN_WDT_MBED)
    stopped = mbed::Watchdog::get_instance().stop();
#endif
    if (stopped) timeoutMs_ = 0;
    return stopped;
  }

  // 实际生效的超时（毫秒）；没开启时为 0
  uint32_t timeoutMs() const { return timeoutMs_; }
  bool running() const { return timeoutMs_ != 0; }

  // 这个平台有没有看门狗实现
  static bool supported() {
#if defined(WYVERN_WDT_AVR) || defined(WYVERN_WDT_ESP32) || defined(WYVERN_WDT_ESP8266) || \
    defined(WYVERN_WDT_STM32) || defined(WYVERN_WDT_MBED) || defined(WYVERN_WDT_RP2040) || defined(WYVERN_WDT_RENESAS)
    return true;
#else
    return false;
#endif
  }

  // 上次复位是不是看门狗引起的（ESP32、ESP8266、STM32、RP2040、mbed 核心里支持的芯片；其他平台返回 false）
  static bool causedLastReset() {
#if defined(WYVERN_WDT_ESP32)
    esp_reset_reason_t r = esp_reset_reason();
    return r == ESP_RST_TASK_WDT || r == ESP_RST_INT_WDT || r == ESP_RST_WDT;
#elif defined(WYVERN_WDT_ESP8266)
    const rst_info* info = ESP.getResetInfoPtr();
    return info && (info->reason == REASON_WDT_RST || info->reason == REASON_SOFT_WDT_RST);
#elif defined(WYVERN_WDT_STM32)
    return IWatchdog.isReset(false);
#elif defined(WYVERN_WDT_MBED_RESET_REASON)
    return mbed::ResetReason::get() == RESET_REASON_WATCHDOG;
#elif defined(WYVERN_WDT_RP2040)
    return watchdog_enable_caused_reboot();  // rp2040.reboot() 这类软件重启不算
#else
    return false;
#endif
  }

 private:
  // 按平台开启，返回实际超时；失败返回 0
  uint32_t start(uint32_t ms) {
#if defined(WYVERN_WDT_AVR)
#if defined(WDTO_8S)
    const uint8_t slots = 10;
#else
    const uint8_t slots = 8;  // 只到 WDTO_2S 的老芯片
#endif
    uint8_t slot = detail::avrWatchdogSlot(ms, slots);
    wdt_enable(slot);
    return detail::avrWatchdogMs(slot);
#elif defined(WYVERN_WDT_ESP32)
#if ESP_IDF_VERSION_MAJOR >= 5
    esp_task_wdt_config_t config = {};  // 以后的 IDF 加字段时也是零值
    config.timeout_ms = ms;
    config.idle_core_mask = idleCoreMask();  // 保持核心默认订阅的空闲任务
    config.trigger_panic = true;
    esp_err_t err = esp_task_wdt_reconfigure(&config);
    if (err == ESP_ERR_INVALID_STATE) err = esp_task_wdt_init(&config);  // 核心没有预先初始化
    if (err != ESP_OK) return 0;
#else
    uint32_t seconds = ms / 1000 + (ms % 1000 ? 1 : 0);
    if (esp_task_wdt_init(seconds, true) != ESP_OK) return 0;  // 已初始化时 IDF 4 会改成新超时
    ms = seconds * 1000;
#endif
    if (esp_task_wdt_add(nullptr) != ESP_OK && esp_task_wdt_status(nullptr) != ESP_OK) return 0;
    return ms;
#elif defined(WYVERN_WDT_ESP8266)
    (void)ms;
    ESP.wdtEnable(static_cast<uint32_t>(0));  // 参数被核心忽略
    return 3200;
#elif defined(WYVERN_WDT_STM32)
    uint64_t us = static_cast<uint64_t>(ms) * 1000u;
    if (us < IWDG_TIMEOUT_MIN) us = IWDG_TIMEOUT_MIN;
    if (us > IWDG_TIMEOUT_MAX) us = IWDG_TIMEOUT_MAX;
    IWatchdog.begin(static_cast<uint32_t>(us));
    if (!IWatchdog.isEnabled()) return 0;
    return static_cast<uint32_t>((us + 999u) / 1000u);
#elif defined(WYVERN_WDT_MBED)
    mbed::Watchdog& wd = mbed::Watchdog::get_instance();
    uint32_t max = wd.get_max_timeout();
    if (ms > max) ms = max;
    if (!wd.start(ms)) return 0;
    return ms;
#elif defined(WYVERN_WDT_RP2040)
#if defined(PICO_RP2350)
    const uint32_t max = 16777;
#else
    const uint32_t max = 8388;  // RP2040 勘误 E1：计数器快一倍，24 位计数只够约 8.3 秒
#endif
    if (ms > max) ms = max;
    rp2040.wdt_begin(ms);
    return ms;
#elif defined(WYVERN_WDT_RENESAS)
    if (timeoutMs_ != 0) return timeoutMs_;  // 库只允许设置一次
    // 上限取决于时钟（Uno R4 约 5592 ms），库不公开；超过上限时 begin() 失败，逐步减小重试
    while (!WDT.begin(ms)) {
      if (ms <= 1) return 0;
      ms -= ms / 8 + 1;
    }
    return ms;
#else
    (void)ms;
    return 0;
#endif
  }

#if defined(WYVERN_WDT_ESP32) && ESP_IDF_VERSION_MAJOR >= 5
  static uint32_t idleCoreMask() {
    uint32_t mask = 0;
#if defined(CONFIG_ESP_TASK_WDT_CHECK_IDLE_TASK_CPU0) && CONFIG_ESP_TASK_WDT_CHECK_IDLE_TASK_CPU0
    mask |= 1u << 0;
#endif
#if defined(CONFIG_ESP_TASK_WDT_CHECK_IDLE_TASK_CPU1) && CONFIG_ESP_TASK_WDT_CHECK_IDLE_TASK_CPU1
    mask |= 1u << 1;
#endif
    return mask;
  }
#endif

  uint32_t timeoutMs_ = 0;
};

}  // namespace wyvern

#endif  // ARDUINO
