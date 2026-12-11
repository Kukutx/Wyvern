#pragma once
// 模拟输入：各平台 analogRead() 的默认满量程和参考电压，读数换算成毫伏，多次采样取平均。
// 不同核心的默认值不一样（ESP32 是 12 位，大多数是 10 位；Uno 是 5V，其他多是 3.3V），
// 草图里不用再按平台各写一份。
//
//   int raw = analogRead(A0);
//   float ratio = raw / float(wyvern::kAnalogMax);         // 0..1
//   uint32_t mv = wyvern::readMilliVolts(A0, 16);           // 取 16 次平均，单位毫伏
//
// - ESP32 的 readMilliVolts() 用核心带出厂校准的 analogReadMilliVolts()，比按满量程换算准，
//   但量程取决于衰减设置（默认约 0~3.1V）。
// - 调过 analogReadResolution() 或参考电压的，把实际的位数、参考电压传给 readMilliVolts()。
// - 3.3V 供电的 AVR 板（Pro Mini 3.3V 等）参考电压是 3300，要自己传。
// - ESP8266 的 A0 在芯片上量程是 0~1V；NodeMCU、Wemos D1 mini 板上有分压，按 3.3V 算。

#include <stdint.h>

namespace wyvern {
namespace detail {

// 读数换算成毫伏，四舍五入；raw 超过满量程时按满量程算
inline uint32_t analogToMilliVolts(uint32_t raw, uint32_t refMilliVolts, uint8_t bits) {
  if (bits == 0 || bits > 16) return 0;
  uint32_t max = (static_cast<uint32_t>(1) << bits) - 1u;
  if (raw > max) raw = max;
  return (raw * refMilliVolts + max / 2u) / max;  // 16 位 × 65535 mV 也放得进 32 位
}

}  // namespace detail
}  // namespace wyvern

#if defined(ARDUINO)
#include <Arduino.h>

namespace wyvern {

// analogRead() 在核心默认设置下的位数和最大值
#if defined(ARDUINO_ARCH_ESP32) && defined(CONFIG_IDF_TARGET_ESP32S2)
const uint8_t kAnalogBits = 13;
#elif defined(ARDUINO_ARCH_ESP32)
const uint8_t kAnalogBits = 12;
#else
const uint8_t kAnalogBits = 10;  // AVR、Uno R4、STM32、ESP8266、RP2040、mbed、SAMD 默认都是 10 位
#endif
const uint16_t kAnalogMax = static_cast<uint16_t>((1u << kAnalogBits) - 1u);

// 默认参考电压（毫伏）：5V 的 AVR 板和 Uno R4 是 5000，其他是 3300
#if defined(ARDUINO_ARCH_AVR) || (defined(ARDUINO_ARCH_RENESAS) && !defined(ARDUINO_PORTENTA_C33))
const uint16_t kAnalogRefMilliVolts = 5000;
#else
const uint16_t kAnalogRefMilliVolts = 3300;
#endif

// 读 samples 次取平均，换算成毫伏
inline uint32_t readMilliVolts(uint8_t pin, uint8_t samples = 1, uint16_t refMilliVolts = kAnalogRefMilliVolts,
                               uint8_t bits = kAnalogBits) {
  if (samples == 0) samples = 1;
  uint32_t sum = 0;
#if defined(ARDUINO_ARCH_ESP32)
  (void)refMilliVolts;
  (void)bits;
  for (uint8_t i = 0; i < samples; i++) sum += static_cast<uint32_t>(analogReadMilliVolts(pin));
  return (sum + samples / 2u) / samples;
#else
  for (uint8_t i = 0; i < samples; i++) sum += static_cast<uint32_t>(analogRead(pin));
  return detail::analogToMilliVolts((sum + samples / 2u) / samples, refMilliVolts, bits);
#endif
}

}  // namespace wyvern

#endif  // ARDUINO
