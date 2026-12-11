#pragma once
// 控制周期看门狗（ESP32 专用）。
//
// 背景：控制周期跑在 loop() 里，和 WebServer、WebSocket 共用一个任务。网络库在遇到慢客户端时
// 会阻塞几百毫秒到数秒，这期间 loop() 不再更新电机，车会保持最后的速度继续跑，指令有效期也失效。
//
// 做法：单独起一个高优先级的小任务，每 20ms 看一眼控制周期的心跳。车在动、且心跳超过 stallMs
// 没更新，就调用 brake()（拉低 TB6612 的 STBY 并把 PWM 清零），同时置位 tripped。
// loop() 恢复后在控制周期开头看到 tripped，取消当前动作、清零输出、重新使能驱动，再 rearm()。
//
// 另外 begin() 会把 loop 任务挂到 ESP-IDF 的任务看门狗上（Arduino 默认超时 5 秒）：
// loop() 真正卡死时芯片重启，重启后电机引脚复位，车停下。

#include <Arduino.h>

namespace mguard {

// 纯逻辑，便于理解和单测：车在动且心跳超时才需要刹车
inline bool shouldBrake(uint32_t now, uint32_t lastBeat, uint32_t stallMs, bool moving) {
  return moving && now - lastBeat > stallMs;
}

class ControlWatchdog {
 public:
  using BrakeFn = void (*)();

  // brake 在看门狗任务里调用，只能做简单的引脚操作，不能打印、不能分配内存
  void begin(BrakeFn brake, uint32_t stallMs, bool taskWdt) {
    brake_ = brake;
    stallMs_ = stallMs;
    beat(false);
    // 优先级高于 loop 任务（1），和 loop 同在核心 1，loop 忙等时也能抢占
    xTaskCreatePinnedToCore(task, "ctrl-guard", 3072, this, 3, nullptr, 1);
    if (taskWdt) enableLoopWDT();
  }

  // 每个控制周期调用一次；moving 为本周期是否有轮子在转
  void beat(bool moving) {
    lastBeat_ = millis();
    moving_ = moving;
  }

  bool tripped() const { return tripped_; }
  void rearm() { tripped_ = false; }

 private:
  static void task(void* arg) {
    auto* self = static_cast<ControlWatchdog*>(arg);
    TickType_t wake = xTaskGetTickCount();
    for (;;) {
      vTaskDelayUntil(&wake, pdMS_TO_TICKS(20));
      if (!self->tripped_ && shouldBrake(millis(), self->lastBeat_, self->stallMs_, self->moving_)) {
        self->tripped_ = true;  // 先置位再刹车：loop 恰好在此时恢复也会在下个周期看到
        self->brake_();
      }
    }
  }

  BrakeFn brake_ = nullptr;
  uint32_t stallMs_ = 300;
  volatile uint32_t lastBeat_ = 0;
  volatile bool moving_ = false;
  volatile bool tripped_ = false;
};

}  // namespace mguard
