#pragma once
// HC-SR04 超声波测距。每 SONAR_PERIOD_MS 测一次，超时 25ms（约 4m）。

#include <Arduino.h>
#include "config.h"

class Sonar {
 public:
  void begin() {
#if ENABLE_ULTRASONIC
    pinMode(PIN_TRIG, OUTPUT);
    digitalWrite(PIN_TRIG, LOW);
    pinMode(PIN_ECHO, INPUT);
#endif
  }

  // 到时间就测一次；返回最近一次的距离（厘米），-1 表示没测到（超出量程或未接）
  float update(uint32_t now) {
#if ENABLE_ULTRASONIC
    if (now - last_ < SONAR_PERIOD_MS) return cm_;
    last_ = now;
    digitalWrite(PIN_TRIG, HIGH);
    delayMicroseconds(10);
    digitalWrite(PIN_TRIG, LOW);
    unsigned long us = pulseIn(PIN_ECHO, HIGH, 25000UL);
    cm_ = us == 0 ? -1.0f : us / 58.0f;
#endif
    return cm_;
  }

  // 立即测一次（阻塞最多 25ms），扫描时用
  float measureNow() {
#if ENABLE_ULTRASONIC
    last_ = millis();
    digitalWrite(PIN_TRIG, HIGH);
    delayMicroseconds(10);
    digitalWrite(PIN_TRIG, LOW);
    unsigned long us = pulseIn(PIN_ECHO, HIGH, 25000UL);
    cm_ = us == 0 ? -1.0f : us / 58.0f;
#endif
    return cm_;
  }

  float cm() const { return cm_; }

 private:
  uint32_t last_ = 0;
  float cm_ = -1.0f;
};
