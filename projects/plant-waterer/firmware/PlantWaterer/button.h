#pragma once
// 按键去抖与短按、长按识别。纯逻辑，可在电脑上测试。
// 短按在松开时触发；长按在按住满 longMs 时立即触发，松开后不再触发短按。

#include <stdint.h>

namespace plant {

enum class Press : uint8_t { None, Short, Long };

class Button {
 public:
  Button(uint16_t debounceMs, uint32_t longMs) : debounceMs_(debounceMs), longMs_(longMs) {}

  // pressed：这一刻读到的电平是否为“按下”
  Press update(uint32_t now, bool pressed) {
    if (pressed != raw_) {
      raw_ = pressed;
      rawSince_ = now;
    }
    if (raw_ != stable_ && now - rawSince_ >= debounceMs_) {
      stable_ = raw_;
      if (stable_) {
        pressedAt_ = now;
        longFired_ = false;
      } else if (!longFired_) {
        return Press::Short;
      }
    }
    if (stable_ && !longFired_ && now - pressedAt_ >= longMs_) {
      longFired_ = true;
      return Press::Long;
    }
    return Press::None;
  }

  // 去抖后的状态
  bool held() const { return stable_; }

  // 开机时把当前电平当作稳定状态，避免上电瞬间误触发
  void reset(bool pressed) {
    raw_ = stable_ = pressed;
    longFired_ = true;
  }

 private:
  uint16_t debounceMs_;
  uint32_t longMs_;
  uint32_t rawSince_ = 0;
  uint32_t pressedAt_ = 0;
  bool raw_ = false;
  bool stable_ = false;
  bool longFired_ = false;
};

}  // namespace plant
