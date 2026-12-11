#pragma once
// 协作式定时任务：把“每 50ms 读传感器、每 1s 发状态”这类事情登记进来，loop() 里调用 run()。
// 不依赖 Arduino、不用中断、不分配堆内存；任务函数要尽快返回（不要在里面 delay）。
//
//   wyvern::Scheduler<4> tasks;
//   void readSensors() { ... }
//   void setup() { tasks.every(50, readSensors); tasks.every(1000, sendStatus); }
//   void loop() { tasks.run(millis()); }
//
// 节拍与 Every 一致：落后不超过一个周期时按固定节拍补齐，落后更多时从当前时刻重新计时，不连发。
// maxLateMs() 记录任务实际执行比计划晚了多少，用来发现 loop() 里有阻塞的代码。

#include <stdint.h>

namespace wyvern {

template <uint8_t N>
class Scheduler {
  static_assert(N >= 1, "Scheduler 至少要有 1 个任务位");

 public:
  typedef void (*TaskFn)();

  // 登记周期任务，返回任务编号；没有空位返回 -1。runNow：第一次 run() 就执行，否则等一个周期
  int8_t every(uint32_t periodMs, TaskFn fn, bool runNow = true) {
    if (fn == nullptr) return -1;
    for (uint8_t i = 0; i < N; i++) {
      if (tasks_[i].fn == nullptr) {
        tasks_[i] = Task();
        tasks_[i].fn = fn;
        tasks_[i].period = periodMs;
        tasks_[i].runNow = runNow;
        tasks_[i].enabled = true;
        return static_cast<int8_t>(i);
      }
    }
    return -1;
  }

  void remove(int8_t id) {
    if (valid(id)) tasks_[id] = Task();
  }

  // 停用后不执行；重新启用时从下一次 run() 起重新计时
  void setEnabled(int8_t id, bool on) {
    if (!valid(id)) return;
    if (on && !tasks_[id].enabled) tasks_[id].started = false;
    tasks_[id].enabled = on;
  }

  void setPeriod(int8_t id, uint32_t periodMs) {
    if (valid(id)) tasks_[id].period = periodMs;
  }

  bool enabled(int8_t id) const { return valid(id) && tasks_[id].enabled; }

  // 执行所有到期的任务，返回本次执行了几个
  uint8_t run(uint32_t now) {
    uint8_t ran = 0;
    for (uint8_t i = 0; i < N; i++) {
      Task& t = tasks_[i];
      if (t.fn == nullptr || !t.enabled) continue;
      if (!t.started) {
        t.started = true;
        t.last = now;
        if (!t.runNow) continue;
      } else {
        uint32_t since = now - t.last;
        if (since < t.period) continue;
        uint32_t late = since - t.period;
        if (late > maxLate_) maxLate_ = late;
        t.last += t.period;
        if (now - t.last >= t.period) t.last = now;
      }
      t.fn();
      ran++;
    }
    return ran;
  }

  uint32_t maxLateMs() const { return maxLate_; }
  void resetStats() { maxLate_ = 0; }

 private:
  struct Task {
    TaskFn fn = nullptr;
    uint32_t period = 0;
    uint32_t last = 0;
    bool enabled = false;
    bool started = false;
    bool runNow = true;
  };

  bool valid(int8_t id) const { return id >= 0 && id < static_cast<int8_t>(N) && tasks_[id].fn != nullptr; }

  Task tasks_[N];
  uint32_t maxLate_ = 0;
};

}  // namespace wyvern
