#pragma once
// 夜灯的判断逻辑：明暗（回差 + 持续确认）、有人后延时熄灭、渐亮渐灭。
// 纯逻辑，不依赖 Arduino.h，在电脑上做单元测试（pio test -e native）。
//
// 计时都是累加每次 update() 之间经过的毫秒，不存绝对时间点，所以 millis() 回绕、
// 几个月没人经过都不影响判断。

#include <stdint.h>

namespace light {

enum class Mode : uint8_t { Auto, On, Off };

struct Params {
  uint16_t darkBelow;    // 光线读数低于它算天黑（读数越大越亮）
  uint16_t brightAbove;  // 高于它算天亮。两个阈值之间是回差：读数落在这里时保持原来的判断
  uint32_t confirmMs;    // 读数越过阈值后要持续这么久才改判断，挡住路过的车灯、影子
  uint32_t holdMs;       // 最后一次检测到有人之后，灯再亮多久
  uint32_t settleMs;     // 灯完全熄灭后等这么久才重新判断明暗：灯亮着时光敏电阻会被自己照到
  uint32_t fadeMs;       // 从全灭到全亮（或反过来）的时间，0 = 直接开关
};

inline bool validParams(const Params& p) { return p.darkBelow < p.brightAbove; }

const uint8_t kFull = 255;
const uint32_t kNever = 0xFFFFFFFFUL;  // 不用 UINT32_MAX：avr-libc 在 C++ 里要定义 __STDC_LIMIT_MACROS 才提供

class Controller {
 public:
  explicit Controller(const Params& p) : p_(p) {}

  // now：millis()；reading：光线读数；motion：人体传感器此刻是否检测到人；mode：工作模式。
  // 返回灯此刻应有的亮度 0..255（PWM 占空比）。
  uint8_t update(uint32_t now, uint16_t reading, bool motion, Mode mode) {
    uint32_t dt = 0;
    if (!started_) {
      // 开机第一次：直接按当前读数定明暗，不等确认；当作很久没人
      started_ = true;
      dark_ = reading < p_.darkBelow;
    } else {
      dt = now - last_;
    }
    last_ = now;

    idle_ = motion ? 0 : addSat(idle_, dt);
    offFor_ = level_ == 0 ? addSat(offFor_, dt) : 0;  // 用上一步的亮度：这段时间里灯是否亮着
    judge(reading, dt);

    switch (mode) {
      case Mode::On:
        target_ = kFull;
        break;
      case Mode::Off:
        target_ = 0;
        break;
      case Mode::Auto:
      default:
        target_ = (dark_ && (motion || idle_ < p_.holdMs)) ? kFull : 0;
        break;
    }
    fade(dt);
    return level_;
  }

  bool dark() const { return dark_; }
  uint8_t level() const { return level_; }
  // 灯是否“该亮”（渐灭过程中 level() 还大于 0，这里已经是 false）
  bool on() const { return target_ > 0; }
  // 距离最后一次有人过了多久，上限约 49.7 天
  uint32_t idleMs() const { return idle_; }
  // 自动模式下还要亮多久才熄灭；没人时或不在延时中返回 0
  uint32_t holdLeftMs() const { return (dark_ && idle_ < p_.holdMs) ? p_.holdMs - idle_ : 0; }

 private:
  static uint32_t addSat(uint32_t a, uint32_t b) { return (a > kNever - b) ? kNever : a + b; }

  // 明暗判断。灯没灭透或刚灭时不判断，否则灯光照到光敏电阻会被当成天亮，灯一灭又“天黑”，来回闪。
  // level_ 此时还是上一步的亮度：settleMs 为 0 时也要等灯全灭。
  void judge(uint16_t reading, uint32_t dt) {
    if (level_ != 0 || offFor_ < p_.settleMs) {
      crossing_ = false;
      return;
    }
    const bool wantDark = dark_ ? reading <= p_.brightAbove : reading < p_.darkBelow;
    if (wantDark == dark_) {
      crossing_ = false;
      return;
    }
    // 从越过阈值之后的下一步开始计时，确认时间不会因为上一步的间隔而提前满足
    if (!crossing_) {
      crossing_ = true;
      pending_ = 0;
    } else {
      pending_ = addSat(pending_, dt);
    }
    if (pending_ >= p_.confirmMs) {
      dark_ = wantDark;
      crossing_ = false;
    }
  }

  // 亮度按 255 / fadeMs 每毫秒的速度靠近目标，余数留到下一步，长时间平均速度准确
  void fade(uint32_t dt) {
    if (level_ == target_ || p_.fadeMs == 0) {
      level_ = target_;
      fadeAcc_ = 0;
      return;
    }
    const uint32_t kMaxStepMs = 60000;  // 防止乘法溢出；一步超过 1 分钟时早就该到目标了
    fadeAcc_ += (dt > kMaxStepMs ? kMaxStepMs : dt) * kFull;
    const uint32_t steps = fadeAcc_ / p_.fadeMs;
    fadeAcc_ %= p_.fadeMs;
    if (level_ < target_) {
      const uint32_t room = static_cast<uint32_t>(target_ - level_);
      level_ = static_cast<uint8_t>(level_ + (steps < room ? steps : room));
    } else {
      const uint32_t room = static_cast<uint32_t>(level_ - target_);
      level_ = static_cast<uint8_t>(level_ - (steps < room ? steps : room));
    }
  }

  Params p_;
  uint32_t last_ = 0;
  uint32_t idle_ = kNever;
  uint32_t offFor_ = kNever;
  uint32_t pending_ = 0;
  uint32_t fadeAcc_ = 0;
  uint8_t level_ = 0;
  uint8_t target_ = 0;
  bool started_ = false;
  bool dark_ = false;
  bool crossing_ = false;
};

}  // namespace light
