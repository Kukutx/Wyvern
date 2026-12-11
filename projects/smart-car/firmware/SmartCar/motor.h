#pragma once
// TB6612FNG 双路电机驱动。每路：IN1/IN2 决定方向，PWM 决定速度。
// 兼容 ESP32 Arduino 核心 2.x 和 3.x 的 LEDC 接口。

#include <Arduino.h>
#include "config.h"

class Motor {
 public:
  Motor(uint8_t pwmPin, uint8_t in1, uint8_t in2, uint8_t channel, bool invert)
      : pwm_(pwmPin), in1_(in1), in2_(in2), ch_(channel), invert_(invert) {}

  void begin() {
    pinMode(in1_, OUTPUT);
    pinMode(in2_, OUTPUT);
#if defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
    ledcAttachChannel(pwm_, PWM_FREQ_HZ, PWM_BITS, ch_);
#else
    ledcSetup(ch_, PWM_FREQ_HZ, PWM_BITS);
    ledcAttachPin(pwm_, ch_);
#endif
    set(0);
  }

  // duty: -255..255，正数前进；0 为刹车（两个 IN 同为低电平时 TB6612 是滑行，这里用短路刹车停得更准）
  void set(int duty) {
    if (invert_) duty = -duty;
    duty = constrain(duty, -255, 255);
    if (duty > 0) {
      digitalWrite(in1_, HIGH);
      digitalWrite(in2_, LOW);
    } else if (duty < 0) {
      digitalWrite(in1_, LOW);
      digitalWrite(in2_, HIGH);
    } else {
      digitalWrite(in1_, HIGH);
      digitalWrite(in2_, HIGH);
    }
    writePwm(abs(duty));
  }

 private:
  void writePwm(uint32_t v) {
#if defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
    ledcWrite(pwm_, v);
#else
    ledcWrite(ch_, v);
#endif
  }

  uint8_t pwm_, in1_, in2_, ch_;
  bool invert_;
};
