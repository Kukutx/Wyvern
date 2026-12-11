#pragma once
// 脉冲计数：测速码盘（HC-020K、光电对管）、霍尔传感器、流量计、雨量计等。
// 中断里只计数（可选按最小间隔消抖），换算放在主循环。
//
//   wyvern::PulseCounter left(PIN_ENC_LEFT, 300);   // 300µs 内的重复边沿视为抖动
//   void setup() { left.begin(); }
//   void loop()  { long n = left.count(); ... }

#include <Arduino.h>

#include "wyvern_isr.h"

namespace wyvern {

class PulseCounter {
 public:
  // edge：CHANGE（上下沿都计，分辨率翻倍）、RISING 或 FALLING
  PulseCounter(uint8_t pin, uint16_t debounceUs = 0, int edge = CHANGE)
      : pin_(pin), debounceUs_(debounceUs), edge_(edge) {}

  // inputMode：INPUT 或 INPUT_PULLUP（开漏输出的模块用上拉）。引脚不支持中断或槽位用完时返回 false
  bool begin(uint8_t inputMode = INPUT) {
    pinMode(pin_, inputMode);
    if (!detail::pinSupportsInterrupt(pin_)) return false;
    detail::IsrFn fn = detail::IsrSlots<PulseCounter>::claim(this);
    if (fn == nullptr) return false;
    // ArduinoCore-API 系的核心（STM32duino 2.x、Arduino mbed）里中断模式是 PinStatus 枚举，不能从 int 隐式转换
    attachInterrupt(digitalPinToInterrupt(pin_), fn, static_cast<decltype(CHANGE)>(edge_));
    ok_ = true;
    return true;
  }

  void end() {
    if (!ok_) return;
    detachInterrupt(digitalPinToInterrupt(pin_));
    detail::IsrSlots<PulseCounter>::release(this);
    ok_ = false;
  }

  // 累计脉冲数（只增不减，不分方向）。关中断读取，AVR 上也不会读到半个值。
  long count() const {
    noInterrupts();
    long n = count_;
    interrupts();
    return n;
  }

  // 最近一次计数的时刻（micros）
  uint32_t lastPulseUs() const {
    noInterrupts();
    uint32_t t = lastUs_;
    interrupts();
    return t;
  }

  void reset() {
    noInterrupts();
    count_ = 0;
    interrupts();
  }

  bool ok() const { return ok_; }

  // 内部使用：由中断调用
  void handleInterrupt() {
    uint32_t now = micros();
    if (debounceUs_ && count_ > 0 && now - lastUs_ < debounceUs_) return;
    lastUs_ = now;
    count_ = count_ + 1;
  }

 private:
  uint8_t pin_;
  uint16_t debounceUs_;
  int edge_;
  bool ok_ = false;
  volatile long count_ = 0;
  volatile uint32_t lastUs_ = 0;
};

}  // namespace wyvern
