#pragma once
// 状态机的公共部分：当前状态、上一个状态、进入时间，以及“刚进入这个状态”的信号。
// 状态本身用调用方的枚举，转移条件照常写在 switch 里；这里只省掉每个状态机都要重写的计时和标志。
//
//   enum class Pump : uint8_t { Idle, Running, Cooldown };
//   wyvern::StateMachine<Pump> pump(Pump::Idle);
//   void loop() {
//     uint32_t now = millis();
//     switch (pump.update(now)) {
//       case Pump::Idle:
//         if (soilDry()) pump.go(Pump::Running, now);
//         break;
//       case Pump::Running:
//         if (pump.entered()) digitalWrite(kPumpPin, HIGH);   // 只在进入后的第一轮执行
//         if (pump.elapsed(now) >= 5000) pump.go(Pump::Cooldown, now);
//         break;
//       case Pump::Cooldown:
//         if (pump.entered()) digitalWrite(kPumpPin, LOW);
//         if (pump.elapsed(now) >= 60000) pump.go(Pump::Idle, now);
//         break;
//     }
//   }
//
// - 每轮开头调用一次 update(now)：它决定这一轮的 entered()。go() 在这一轮里改状态，
//   新状态的 entered() 在下一轮 update() 之后才为 true，同一轮里多次查询结果一致。
// - 第一次 update() 时，初始状态也算“刚进入”，进入时间从这一刻算起。
// - 时间用无符号减法比较，millis() 回绕不影响 elapsed()。

#include <stdint.h>

namespace wyvern {

template <class S>
class StateMachine {
 public:
  explicit StateMachine(S initial) : state_(initial), previous_(initial) {}

  // 每轮开头调用，返回当前状态
  S update(uint32_t now) {
    if (!started_) {
      started_ = true;
      since_ = now;
    }
    entered_ = pending_;
    pending_ = false;
    return state_;
  }

  // 转到 next；和当前状态相同时什么也不做（要重新进入用 restart）
  void go(S next, uint32_t now) {
    if (next == state_) return;
    previous_ = state_;
    state_ = next;
    enter(now);
  }

  // 重新进入当前状态：计时归零，下一轮 entered() 为 true
  void restart(uint32_t now) { enter(now); }

  S state() const { return state_; }
  S previous() const { return previous_; }
  bool is(S s) const { return state_ == s; }

  // 这一轮是不是进入当前状态后的第一轮
  bool entered() const { return entered_; }

  // 进入当前状态以来的毫秒数
  uint32_t elapsed(uint32_t now) const { return started_ ? now - since_ : 0; }

  // 在当前状态待满 ms 毫秒
  bool timedOut(uint32_t now, uint32_t ms) const { return elapsed(now) >= ms; }

  // 状态切换的总次数（含 restart），用于日志和测试
  uint32_t transitions() const { return transitions_; }

 private:
  void enter(uint32_t now) {
    started_ = true;
    since_ = now;
    pending_ = true;
    entered_ = false;
    transitions_++;
  }

  S state_;
  S previous_;
  uint32_t since_ = 0;
  uint32_t transitions_ = 0;
  bool started_ = false;
  bool pending_ = true;
  bool entered_ = false;
};

}  // namespace wyvern
