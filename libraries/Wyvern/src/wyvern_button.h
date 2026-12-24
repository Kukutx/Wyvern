#pragma once
// 按键：消抖后识别单击、双击、长按和长按连发。
//
// ButtonLogic 是纯逻辑（喂“是否按下”和时间，吐事件），可在电脑上测试；
// Button 在它外面包了一层引脚读取，默认按键接 GND、用内部上拉（按下为低电平）。
//
//   wyvern::Button btn(4);
//   void setup() { btn.begin(); }
//   void loop() {
//     switch (btn.update(millis())) {
//       case wyvern::ButtonLogic::Click: ...; break;
//       case wyvern::ButtonLogic::LongPress: ...; break;
//       default: break;
//     }
//   }

#include <stdint.h>

#include "wyvern_timing.h"

namespace wyvern {

class ButtonLogic {
 public:
  enum Event : uint8_t {
    None,
    Pressed,      // 刚按下（消抖后）
    Released,     // 松开；识别双击时，单击要等双击窗口过去才报 Click
    Click,        // 单击。doubleClickMs 为 0 时在松开那一刻报，代替 Released
    DoubleClick,  // 第二次松开时报
    LongPress,    // 按住达到 longPressMs，只报一次；之后松开只报 Released，不再算单击
    Repeat,       // 长按后每隔 repeatMs 报一次（repeatMs 为 0 时不报），用来连续调数值
  };

  // debounceMs：消抖时间；doubleClickMs：两次单击的最大间隔，0 = 不识别双击（单击无延迟）；
  // longPressMs：长按门槛，0 = 不识别长按；repeatMs：长按后的连发间隔，0 = 不连发
  explicit ButtonLogic(uint16_t debounceMs = 20, uint16_t doubleClickMs = 0, uint16_t longPressMs = 800,
                       uint16_t repeatMs = 0)
      : debounce_(debounceMs), doubleClickMs_(doubleClickMs), longPressMs_(longPressMs), repeatMs_(repeatMs) {}

  // 每次 loop() 调用。一次最多返回一个事件
  Event update(bool down, uint32_t now) {
    if (debounce_.update(down, now)) {
      if (debounce_.state()) return onPress(now);
      return onRelease(now);
    }
    if (debounce_.state()) {
      if (longPressMs_ > 0 && !longFired_ && now - pressAt_ >= longPressMs_) {
        longFired_ = true;
        clickPending_ = false;
        lastRepeat_ = now;
        return LongPress;
      }
      if (longFired_ && !heldAtReset_ && repeatMs_ > 0 && now - lastRepeat_ >= repeatMs_) {
        lastRepeat_ += repeatMs_;
        return Repeat;
      }
    } else if (clickPending_ && now - releaseAt_ > doubleClickMs_) {
      clickPending_ = false;
      return Click;
    }
    return None;
  }

  bool pressed() const { return debounce_.state(); }
  // 当前这次按住了多久（没按住为 0）
  uint32_t heldMs(uint32_t now) const { return debounce_.state() ? now - pressAt_ : 0; }

  // 把 down 当作当前的稳定状态，清掉未报的单击。setup() 里用当前读数调用：开机时已经按着的键
  // 不报 Pressed，也不会在松开时算一次单击或在按满时算长按
  void reset(bool down, uint32_t now = 0) {
    debounce_.reset(down);
    pressAt_ = now;
    longFired_ = true;  // 这次按住不再报长按，松开只报 Released
    heldAtReset_ = down;
    clickPending_ = false;
    secondPress_ = false;
  }

 private:
  Event onPress(uint32_t now) {
    pressAt_ = now;
    longFired_ = false;
    heldAtReset_ = false;
    secondPress_ = clickPending_;  // 双击窗口内又按下
    clickPending_ = false;
    return Pressed;
  }

  Event onRelease(uint32_t now) {
    if (longFired_) return Released;
    if (secondPress_) {
      secondPress_ = false;
      return DoubleClick;
    }
    if (doubleClickMs_ == 0) return Click;
    clickPending_ = true;
    releaseAt_ = now;
    return Released;
  }

  Debouncer debounce_;
  uint16_t doubleClickMs_;
  uint16_t longPressMs_;
  uint16_t repeatMs_;
  uint32_t pressAt_ = 0;
  uint32_t releaseAt_ = 0;
  uint32_t lastRepeat_ = 0;
  bool longFired_ = false;
  bool clickPending_ = false;
  bool secondPress_ = false;
  bool heldAtReset_ = false;  // reset() 时按着：这次按住也不连发
};

}  // namespace wyvern

#if defined(ARDUINO)
#include <Arduino.h>

namespace wyvern {

class Button : public ButtonLogic {
 public:
  // activeLow：按下时为低电平（按键接 GND，最常见）；pullup：用芯片内部上拉，外面不用接电阻
  explicit Button(uint8_t pin, bool activeLow = true, bool pullup = true, uint16_t debounceMs = 20,
                  uint16_t doubleClickMs = 0, uint16_t longPressMs = 800, uint16_t repeatMs = 0)
      : ButtonLogic(debounceMs, doubleClickMs, longPressMs, repeatMs),
        pin_(pin),
        activeLow_(activeLow),
        pullup_(pullup) {}

  void begin() { pinMode(pin_, pullup_ ? INPUT_PULLUP : INPUT); }

  Event update(uint32_t now) { return ButtonLogic::update((digitalRead(pin_) == HIGH) != activeLow_, now); }

 private:
  uint8_t pin_;
  bool activeLow_;
  bool pullup_;
};

}  // namespace wyvern
#endif
