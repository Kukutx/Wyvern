#pragma once
// 正交编码器：旋钮（EC11 等）、带 AB 相的电机编码器。
//
// QuadratureDecoder 是纯逻辑：查表把 A、B 两相的电平变化换成 +1 / -1，抖动产生的非法跳变不计数。
// RotaryEncoder 在 A、B 两个引脚上都挂 CHANGE 中断（引脚不支持中断时由 update() 轮询），
// 带定位手感的旋钮每“咔哒”一格通常是 4 个跳变，用 detents() 读格数。
//
//   wyvern::RotaryEncoder knob(32, 33);
//   void setup() { knob.begin(); }
//   void loop() {
//     knob.update();                       // 中断模式下什么也不做，可以一直调用
//     int d = knob.readDetentDelta();      // 自上次读取以来转了几格，顺时针为正
//   }

#include <stdint.h>

namespace wyvern {

class QuadratureDecoder {
 public:
  // 喂入当前 A、B 电平，返回这一步的方向：+1、-1 或 0（没变化或非法跳变）
  int8_t update(bool a, bool b) {
    // 下标 = 旧状态(2 位) << 2 | 新状态(2 位)；非法跳变（两相同时变）记 0
    static const int8_t kTable[16] = {0, -1, 1, 0, 1, 0, 0, -1, -1, 0, 0, 1, 0, 1, -1, 0};
    uint8_t now = static_cast<uint8_t>((a ? 2u : 0u) | (b ? 1u : 0u));
    uint8_t idx = static_cast<uint8_t>((state_ << 2) | now);
    if ((state_ ^ now) == 3u && errors_ < 0xFFFFu) errors_++;  // 计满后停在最大值，不回绕
    state_ = now;
    return kTable[idx];
  }

  void reset(bool a, bool b) { state_ = static_cast<uint8_t>((a ? 2u : 0u) | (b ? 1u : 0u)); }
  // 两相同时跳变的次数：偶尔有是抖动，持续增长说明转太快或接线有问题
  uint16_t errors() const { return errors_; }

 private:
  uint8_t state_ = 0;
  uint16_t errors_ = 0;
};

// 跳变数换成格数：向零取整，正反转对称
inline long countToDetents(long count, uint8_t stepsPerDetent) {
  if (stepsPerDetent <= 1) return count;
  return count / static_cast<long>(stepsPerDetent);
}

}  // namespace wyvern

#if defined(ARDUINO)
#include <Arduino.h>

#include "wyvern_isr.h"

namespace wyvern {

class RotaryEncoder {
 public:
  // stepsPerDetent：每格跳变数，EC11 一般是 4；电机编码器按 1 用 count()。
  // 方向反了就把 A、B 引脚对调
  RotaryEncoder(uint8_t pinA, uint8_t pinB, uint8_t stepsPerDetent = 4)
      : a_(pinA), b_(pinB), stepsPerDetent_(stepsPerDetent) {}

  // pullup：EC11 旋钮公共端接 GND 时用内部上拉（默认）；模块自带上拉电阻时可传 false。
  // 返回 true 表示两个引脚都用中断
  bool begin(bool pullup = true) {
    pinMode(a_, pullup ? INPUT_PULLUP : INPUT);
    pinMode(b_, pullup ? INPUT_PULLUP : INPUT);
    dec_.reset(digitalRead(a_) == HIGH, digitalRead(b_) == HIGH);
    irq_ = false;
    if (detail::pinSupportsInterrupt(a_) && detail::pinSupportsInterrupt(b_)) {
      detail::IsrFn fn = detail::IsrSlots<RotaryEncoder>::claim(this);
      if (fn != nullptr) {
        attachInterrupt(digitalPinToInterrupt(a_), fn, CHANGE);
        attachInterrupt(digitalPinToInterrupt(b_), fn, CHANGE);
        irq_ = true;
      }
    }
    return irq_;
  }

  // 停用：解除中断、让出中断槽位，之后可以再 begin()
  void end() {
    if (!irq_) return;
    detachInterrupt(digitalPinToInterrupt(a_));
    detachInterrupt(digitalPinToInterrupt(b_));
    detail::IsrSlots<RotaryEncoder>::release(this);
    irq_ = false;
  }

  // 轮询模式下每次 loop() 调用；中断模式下直接返回
  void update() {
    if (!irq_) step();
  }

  // 累计跳变数（顺时针为正）
  long count() const {
    noInterrupts();
    long c = count_;
    interrupts();
    return c;
  }

  long detents() const { return countToDetents(count(), stepsPerDetent_); }

  // 自上次调用以来转过的格数；不足一格的部分留到下次
  int readDetentDelta() {
    long d = detents();
    int delta = static_cast<int>(d - lastDetents_);
    lastDetents_ = d;
    return delta;
  }

  void reset() {
    noInterrupts();
    count_ = 0;
    interrupts();
    lastDetents_ = 0;
  }

  bool interruptDriven() const { return irq_; }
  uint16_t errors() const {
    noInterrupts();
    uint16_t e = dec_.errors();
    interrupts();
    return e;
  }

  // 中断入口（库内部使用）
  void handleInterrupt() { step(); }

 private:
  // 写成 x = x + d：C++20 起对 volatile 用 += 会告警（ESP32 核心 3.x 用 gnu++2b）
  void step() { count_ = count_ + dec_.update(digitalRead(a_) == HIGH, digitalRead(b_) == HIGH); }

  uint8_t a_;
  uint8_t b_;
  uint8_t stepsPerDetent_;
  QuadratureDecoder dec_;
  volatile long count_ = 0;
  long lastDetents_ = 0;
  bool irq_ = false;
};

}  // namespace wyvern
#endif
