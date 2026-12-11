#pragma once
// 开机以来的秒数。纯逻辑，可在电脑上测试。

#include <stdint.h>

namespace plant {

// millis() 约 49.7 天回绕一次，直接除以 1000 会归零；这里按整秒累加，
// 只要每 49 天内至少调用一次 update()（在 loop 里每圈调用）就一直正确。
class Uptime {
 public:
  uint32_t update(uint32_t now) {
    const uint32_t kSecond = 1000;
    const uint32_t d = now - last_;
    if (d >= kSecond) {  // 满 1 秒才做一次除法，余下的毫秒留到下次
      const uint32_t k = d / kSecond;
      seconds_ += k;
      last_ += k * kSecond;
    }
    return seconds_;
  }
  uint32_t seconds() const { return seconds_; }

 private:
  uint32_t last_ = 0;
  uint32_t seconds_ = 0;
};

}  // namespace plant
