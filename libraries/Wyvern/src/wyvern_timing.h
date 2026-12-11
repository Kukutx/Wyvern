#pragma once
// 非阻塞定时：周期任务（Every）、带有效期的指令（Lease）、按键消抖（Debouncer）、
// 状态灯闪烁（Blinker）、开机秒数（Uptime）、失败重试的退避（Backoff）。
// 时间由调用方传入（通常是 millis()），不依赖 Arduino，可在电脑上单测。
// 全部用 uint32_t 减法比较，millis() 约 49.7 天回绕一次也不会出错。

#include <stdint.h>

namespace wyvern {

// 周期触发：if (tick.due(millis())) { ... }
// 落后不超过一个周期时按固定节拍补齐（不累积漂移）；落后更多时从当前时刻重新计时，不连发。
class Every {
 public:
  explicit Every(uint32_t periodMs, bool fireFirst = true) : period_(periodMs), fireFirst_(fireFirst) {}

  bool due(uint32_t now) {
    if (!started_) {
      started_ = true;
      last_ = now;
      return fireFirst_;
    }
    if (now - last_ < period_) return false;
    last_ += period_;
    if (now - last_ >= period_) last_ = now;
    return true;
  }

  // 从 now 开始重新计时；下一次在 now + period 触发
  void restart(uint32_t now) {
    started_ = true;
    last_ = now;
  }

  void setPeriod(uint32_t periodMs) { period_ = periodMs; }
  uint32_t period() const { return period_; }

 private:
  uint32_t period_;
  uint32_t last_ = 0;
  bool started_ = false;
  bool fireFirst_;
};

// 有效期：收到指令时 grant(now, ms)，控制循环里用 active(now) 判断是否还该执行。
// 过期即失效，用来实现“断联自动停车”这类兜底。
class Lease {
 public:
  void grant(uint32_t now, uint32_t durationMs) {
    start_ = now;
    duration_ = durationMs;
    active_ = durationMs > 0;
  }

  void revoke() { active_ = false; }

  // 非 const：发现过期时顺手清掉标志，这样即使 millis() 回绕也不会“复活”
  bool active(uint32_t now) {
    if (active_ && now - start_ >= duration_) active_ = false;
    return active_;
  }

  uint32_t remaining(uint32_t now) { return active(now) ? duration_ - (now - start_) : 0; }

 private:
  uint32_t start_ = 0;
  uint32_t duration_ = 0;
  bool active_ = false;
};

// 消抖：原始电平连续稳定 stableMs 后才认为状态改变。
//   if (btn.update(digitalRead(PIN) == LOW, millis()) && btn.rose()) { ... 按下 ... }
class Debouncer {
 public:
  explicit Debouncer(uint16_t stableMs = 20, bool initial = false)
      : stableMs_(stableMs), state_(initial), candidate_(initial) {}

  // 稳定状态发生变化时返回 true
  bool update(bool raw, uint32_t now) {
    changed_ = false;
    if (raw != candidate_) {
      candidate_ = raw;
      since_ = now;
    }
    if (candidate_ != state_ && now - since_ >= stableMs_) {
      state_ = candidate_;
      changed_ = true;
    }
    return changed_;
  }

  bool state() const { return state_; }
  bool rose() const { return changed_ && state_; }   // 本次 update 由 false 变 true
  bool fell() const { return changed_ && !state_; }  // 本次 update 由 true 变 false

  // 直接把 level 当作稳定状态，不报变化。setup() 里用当前读数调用，上电那一刻的电平不算一次按下或松开
  void reset(bool level) {
    state_ = level;
    candidate_ = level;
    changed_ = false;
  }

 private:
  uint16_t stableMs_;
  uint32_t since_ = 0;
  bool state_;
  bool candidate_;
  bool changed_ = false;
};

// 闪烁图案：pattern 的低 length 位从低到高依次表示每个时隙亮(1)或灭(0)，每个时隙 slotMs。
//   Blinker led = Blinker::slow();  digitalWrite(LED, led.level(millis()));
class Blinker {
 public:
  Blinker(uint32_t pattern = 0, uint8_t length = 1, uint16_t slotMs = 100) { set(pattern, length, slotMs); }

  void set(uint32_t pattern, uint8_t length, uint16_t slotMs) {
    pattern_ = pattern;
    length_ = length == 0 ? 1 : (length > 32 ? 32 : length);
    slotMs_ = slotMs == 0 ? 1 : slotMs;
  }

  bool level(uint32_t now) const { return (pattern_ >> ((now / slotMs_) % length_)) & 1u; }

  static Blinker off() { return Blinker(0, 1, 100); }
  static Blinker on() { return Blinker(1, 1, 100); }
  static Blinker slow() { return Blinker(0x1, 2, 500); }        // 1 Hz：等待连接
  static Blinker fast() { return Blinker(0x1, 2, 100); }        // 5 Hz：错误、注意
  static Blinker heartbeat() { return Blinker(0x5, 10, 100); }  // 两短闪一停：运行中

 private:
  uint32_t pattern_ = 0;
  uint8_t length_ = 1;
  uint16_t slotMs_ = 100;
};

// 开机以来的秒数：uptime.update(millis())。millis() 约 49.7 天回绕一次，直接除以 1000 会归零；
// 这里按整秒累加，只要每 49 天内至少调用一次 update()（在 loop() 里每圈调用）就一直正确。
class Uptime {
 public:
  uint32_t update(uint32_t now) {
    const uint32_t kSecond = 1000;
    uint32_t d = now - last_;
    if (d >= kSecond) {  // 满 1 秒才做一次除法，余下的毫秒留到下次
      uint32_t k = d / kSecond;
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

// 失败重试的指数退避：连 WiFi、MQTT、服务器失败后，下一次等的时间翻倍，直到上限；成功后复位。
// 路由器或服务器重启时，所有设备不会一起疯狂重试。
//
//   wyvern::Backoff retry(2000, 60000);  // 第一次失败后等 2 秒，之后 4、8、16 秒……最长 1 分钟
//   if (!connected && retry.due(millis())) {
//     if (tryConnect()) retry.reset();
//     else retry.fail(millis());
//   }
class Backoff {
 public:
  Backoff(uint32_t minMs, uint32_t maxMs) : min_(minMs), max_(maxMs), delay_(minMs) {}

  // 可以尝试了吗：还没失败过，或者从上次失败起已经等够
  bool due(uint32_t now) const { return !waiting_ || now - since_ >= lastWait_; }

  // 这次尝试失败了：从 now 起等 nextDelayMs()，下一次再失败时等待时间翻倍
  void fail(uint32_t now) {
    since_ = now;
    waiting_ = true;
    lastWait_ = delay_;
    delay_ = delay_ > max_ / 2 ? max_ : delay_ * 2;
  }

  // 成功了：回到最短等待
  void reset() {
    delay_ = min_;
    waiting_ = false;
  }

  // 最近一次失败后要等的时间（写日志用）
  uint32_t waitMs() const { return lastWait_; }
  // 再失败一次时要等的时间
  uint32_t nextDelayMs() const { return delay_; }

 private:
  uint32_t min_;
  uint32_t max_;
  uint32_t delay_;
  uint32_t since_ = 0;
  uint32_t lastWait_ = 0;
  bool waiting_ = false;
};

}  // namespace wyvern
