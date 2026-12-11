#pragma once
// 跨平台 PWM 输出：同一套代码在 ESP32、STM32、ESP8266、RP2040、AVR 上都能设频率和分辨率。
//
//   - ESP32（Arduino 核心 3.x）：ledcAttach()，通道由核心自动分配
//   - ESP32（Arduino 核心 2.x）：ledcSetup() / ledcAttachPin()，通道由本库分配（0、2、4……），也可手动指定
//   - STM32（STM32duino）：analogWriteFrequency() / analogWriteResolution()（全局设置）
//   - ESP8266、RP2040（Earle Philhower 核心）：analogWriteFreq() / analogWriteRange()（全局设置）
//   - Arduino mbed 核心（Pico、Nano RP2040 Connect、Nano 33 BLE、Portenta）：每个引脚一个 mbed::PwmOut，
//     频率和分辨率按引脚设置
//   - 其他（AVR、SAMD……）：analogWrite()，频率由核心决定，固定 8 位
//
// 2.x 核心下如果还用了其他占用 LEDC 通道的库（如 ESP32Servo），用 begin() 的 channel 参数错开。

#include <Arduino.h>

#if defined(ARDUINO_ARCH_ESP32) && defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
#define WYVERN_PWM_LEDC_V3 1
#elif defined(ARDUINO_ARCH_ESP32)
#define WYVERN_PWM_LEDC_V2 1
#elif defined(ARDUINO_ARCH_STM32)
#define WYVERN_PWM_STM32 1
#elif defined(ARDUINO_ARCH_ESP8266) || (defined(ARDUINO_ARCH_RP2040) && !defined(ARDUINO_ARCH_MBED))
#define WYVERN_PWM_FREQ_RANGE 1
#elif defined(ARDUINO_ARCH_MBED)
#include <pinDefinitions.h>  // digitalPinToPwm()：核心给每个引脚建的 mbed::PwmOut
#define WYVERN_PWM_MBED 1
#else
#define WYVERN_PWM_GENERIC 1
#endif

namespace wyvern {

#if defined(WYVERN_PWM_LEDC_V2)
namespace detail {
// 已占用的 LEDC 通道（位图）。只在 ESP32 2.x 核心下使用。
inline uint16_t& ledcUsedChannels() {
  static uint16_t used = 0;
  return used;
}
}  // namespace detail
#endif

class PwmOut {
 public:
  // freqHz：电机用 20000（超出人耳范围）；LED 用 1000 左右即可。bits：分辨率，1..16。
  // channel：仅 ESP32 2.x 核心使用，-1 表示自动分配。返回 false 表示硬件资源不够。
  bool begin(uint8_t pin, uint32_t freqHz = 20000, uint8_t bits = 8, int8_t channel = -1) {
    pin_ = pin;
    bits_ = bits < 1 ? 1 : (bits > 16 ? 16 : bits);
    pinMode(pin_, OUTPUT);
#if defined(WYVERN_PWM_LEDC_V3)
    (void)channel;
    ok_ = ledcAttach(pin_, freqHz, bits_);
#elif defined(WYVERN_PWM_LEDC_V2)
    // 2.x 核心里通道 2n 和 2n+1 共用一个定时器（频率、分辨率相同），自动分配只用偶数通道，
    // 这样电机的 20kHz 和舵机的 50Hz 不会互相改掉；最多 8 路。
    int ch = channel;
    if (ch < 0) {
      for (int c = 0; c < 16 && ch < 0; c += 2) {
        if (!(detail::ledcUsedChannels() & (1u << c))) ch = c;
      }
      if (ch < 0) return ok_ = false;  // 8 个定时器都用完了
    }
    if (ch > 15) return ok_ = false;
    detail::ledcUsedChannels() = static_cast<uint16_t>(detail::ledcUsedChannels() | (1u << ch));
    ch_ = static_cast<uint8_t>(ch);
    ok_ = ledcSetup(ch_, freqHz, bits_) != 0;
    if (ok_) ledcAttachPin(pin_, ch_);
#elif defined(WYVERN_PWM_STM32)
    (void)channel;
    analogWriteResolution(bits_);
    analogWriteFrequency(freqHz);
    ok_ = true;
#elif defined(WYVERN_PWM_FREQ_RANGE)
    (void)channel;
    analogWriteFreq(freqHz);
    analogWriteRange(maxDuty());
    ok_ = true;
#elif defined(WYVERN_PWM_MBED)
    (void)channel;
    analogWrite(pin_, 0);  // 让核心按需创建这个引脚的 mbed::PwmOut（默认 500Hz），再改成要的频率
    pwm_ = digitalPinToPwm(pin_);
    ok_ = pwm_ != nullptr && freqHz > 0;
    if (ok_) pwm_->period_us(freqHz >= 1000000ul ? 1 : static_cast<int>(1000000ul / freqHz));
#else
    (void)channel;
    (void)freqHz;
    bits_ = 8;
    ok_ = true;
#endif
    write(0);
    return ok_;
  }

  // duty：0..maxDuty()
  void write(uint32_t duty) {
    if (!ok_) return;
    if (duty > maxDuty()) duty = maxDuty();
    duty_ = duty;
#if defined(WYVERN_PWM_LEDC_V3)
    ledcWrite(pin_, duty);
#elif defined(WYVERN_PWM_LEDC_V2)
    ledcWrite(ch_, duty);
#elif defined(WYVERN_PWM_MBED)
    pwm_->write(static_cast<float>(duty) / static_cast<float>(maxDuty()));  // 直接写占空比，不受全局分辨率影响
#else
    analogWrite(pin_, static_cast<int>(duty));
#endif
  }

  // 按 0..255 写入，内部换算到实际分辨率
  void write8(uint8_t duty) { write(static_cast<uint32_t>(duty) * maxDuty() / 255u); }

  uint32_t maxDuty() const { return (static_cast<uint32_t>(1) << bits_) - 1u; }
  uint32_t duty() const { return duty_; }
  uint8_t pin() const { return pin_; }
  bool ok() const { return ok_; }

 private:
#if defined(WYVERN_PWM_LEDC_V2)
  uint8_t ch_ = 0;
#elif defined(WYVERN_PWM_MBED)
  mbed::PwmOut* pwm_ = nullptr;
#endif
  uint8_t pin_ = 0xFF;
  uint8_t bits_ = 8;
  uint32_t duty_ = 0;
  bool ok_ = false;
};

}  // namespace wyvern
