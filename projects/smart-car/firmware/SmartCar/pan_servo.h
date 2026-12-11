#pragma once
// 舵机云台：用 LEDC 输出 50Hz 脉宽。通道 2 与电机的通道 0/1 不共用定时器。

#include <Arduino.h>
#include "config.h"

class PanServo {
 public:
  static constexpr uint8_t kChannel = 2;
  static constexpr uint32_t kFreq = 50;
  static constexpr uint8_t kBits = 16;

  void begin() {
#if ENABLE_SERVO
#if defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
    ledcAttachChannel(PIN_SERVO, kFreq, kBits, kChannel);
#else
    ledcSetup(kChannel, kFreq, kBits);
    ledcAttachPin(PIN_SERVO, kChannel);
#endif
    write(0);
#endif
  }

  // 角度：0 = 正前方，正数向右
  void write(int deg) {
    angle_ = constrain(deg, -SERVO_MAX_DEG, SERVO_MAX_DEG);
#if ENABLE_SERVO
    float us = SERVO_CENTER_US + angle_ * SERVO_US_PER_DEG;
    uint32_t duty = (uint32_t)(us * ((1UL << kBits) - 1) / (1000000.0f / kFreq));
#if defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
    ledcWrite(PIN_SERVO, duty);
#else
    ledcWrite(kChannel, duty);
#endif
#endif
  }

  int angle() const { return angle_; }

 private:
  int angle_ = 0;
};
