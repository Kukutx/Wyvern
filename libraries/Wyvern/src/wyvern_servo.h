#pragma once
// 舵机输出（50Hz 脉宽）。基于 PwmOut，适用于能设 PWM 频率的平台：ESP32、STM32、ESP8266、RP2040（两种核心）、
// 其他 Arduino mbed 板。
// AVR 等频率固定的平台 begin() 返回 false，请改用官方 Servo 库。
//
//   wyvern::ServoOut pan;
//   pan.begin(PIN_SERVO);
//   pan.writeMicros(1500);          // 中位
//   pan.writeAngle(90);             // 0..180 度，按 minUs..maxUs 线性换算

#include <Arduino.h>

#include "wyvern_pwm.h"

namespace wyvern {

class ServoOut {
 public:
  static const uint32_t kFreqHz = 50;
  static const uint32_t kPeriodUs = 1000000ul / kFreqHz;

  // minUs / maxUs：0° 和 180° 对应的脉宽，大多数舵机在 500..2500 之间，先用保守的 1000..2000 试
  bool begin(uint8_t pin, uint16_t minUs = 1000, uint16_t maxUs = 2000, int8_t channel = -1) {
#if defined(WYVERN_PWM_GENERIC)
    (void)pin;
    (void)minUs;
    (void)maxUs;
    (void)channel;
    return false;
#else
    minUs_ = minUs < maxUs ? minUs : maxUs;
    maxUs_ = minUs < maxUs ? maxUs : minUs;
    if (!pwm_.begin(pin, kFreqHz, 16, channel)) return false;
    return true;
#endif
  }

  void writeMicros(uint16_t us) {
    us_ = us < minUs_ ? minUs_ : (us > maxUs_ ? maxUs_ : us);
    pwm_.write(static_cast<uint32_t>(static_cast<uint64_t>(us_) * pwm_.maxDuty() / kPeriodUs));
  }

  void writeAngle(int deg) {
    deg = deg < 0 ? 0 : (deg > 180 ? 180 : deg);
    writeMicros(static_cast<uint16_t>(minUs_ + static_cast<long>(maxUs_ - minUs_) * deg / 180));
  }

  // 停止输出脉冲：舵机不再出力（省电、不抖），位置不保持
  void detach() { pwm_.write(0); }

  uint16_t pulseUs() const { return us_; }
  bool ok() const { return pwm_.ok(); }

 private:
  PwmOut pwm_;
  uint16_t minUs_ = 1000;
  uint16_t maxUs_ = 2000;
  uint16_t us_ = 0;
};

}  // namespace wyvern
