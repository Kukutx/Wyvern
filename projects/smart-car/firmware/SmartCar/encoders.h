#pragma once
// 测速码盘计数。中断里只做计数，换算和方向判断放在主循环。

#include <Arduino.h>
#include "config.h"

namespace enc {

#if ENABLE_ENCODERS
static volatile long countL = 0, countR = 0;
static volatile uint32_t lastUsL = 0, lastUsR = 0;

static void IRAM_ATTR onLeft() {
  uint32_t now = micros();
  if (now - lastUsL >= ENC_DEBOUNCE_US) {
    lastUsL = now;
    countL++;
  }
}

static void IRAM_ATTR onRight() {
  uint32_t now = micros();
  if (now - lastUsR >= ENC_DEBOUNCE_US) {
    lastUsR = now;
    countR++;
  }
}
#endif

inline void begin() {
#if ENABLE_ENCODERS
  pinMode(PIN_ENC_LEFT, INPUT);
  pinMode(PIN_ENC_RIGHT, INPUT);
  attachInterrupt(digitalPinToInterrupt(PIN_ENC_LEFT), onLeft, CHANGE);
  attachInterrupt(digitalPinToInterrupt(PIN_ENC_RIGHT), onRight, CHANGE);
#endif
}

// 累计脉冲数（只增不减，不分方向）
inline void read(long& left, long& right) {
#if ENABLE_ENCODERS
  noInterrupts();
  left = countL;
  right = countR;
  interrupts();
#else
  left = right = 0;
#endif
}

}  // namespace enc
