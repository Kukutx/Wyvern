#pragma once
// 浇水状态机。纯逻辑：时间、湿度、水箱状态都由调用方传入，可在电脑上测试。
//
// 一轮浇水 = 开泵 pulse 秒 → 停泵等 soak 秒让水渗开 → 看湿度：到 target 就结束，
// 否则再开一次，最多 maxPulses 次。分多次少量浇，水来得及渗到传感器，不容易浇过头。
//
// 安全规则（优先级从高到低）：
// 1. 浇了一整轮湿度几乎没升（水泵坏、管子脱落、传感器拔出了土）→ 锁住水泵，长按按键或串口 clear 解除
// 2. 水箱缺水 → 立刻停泵，加水后恢复
// 3. 传感器故障 → 立刻停泵，读数恢复后继续
// 4. 每 24 小时自动开泵累计不超过 daily 秒；手动浇水不受限，但计入用量

#include <math.h>
#include <stdint.h>

#include "config.h"
#include "settings.h"

namespace plant {

enum class Phase : uint8_t { Idle, Watering, Soaking, Cooldown, TankEmpty, SensorFault, Lockout };

enum class Trigger : uint8_t { None, Auto, Manual };

const uint32_t kDayMs = 86400000UL;
// 回到空闲后至少等这么久才会自动开始浇水：开机、加水、传感器恢复后先让读数稳定
const uint32_t kIdleSettleMs = 3000UL;

inline const char* phaseName(Phase p) {
  switch (p) {
    case Phase::Watering:
      return "watering";
    case Phase::Soaking:
      return "soaking";
    case Phase::Cooldown:
      return "pause";
    case Phase::TankEmpty:
      return "tank_empty";
    case Phase::SensorFault:
      return "sensor_fault";
    case Phase::Lockout:
      return "locked";
    case Phase::Idle:
    default:
      return "idle";
  }
}

// 计时全部用“经过了多少毫秒”累加，不比较 millis() 的绝对时间点：millis() 每 49.7 天回绕一次，
// 用有符号差值判断先后只在 24.8 天内有效，设备连续运行一个月后会把“早已过去”误判成“还没到”。
// 只要求两次调用之间不超过 49 天。
class Controller {
 public:
  void begin(uint32_t now) {
    phase_ = Phase::Idle;
    trigger_ = Trigger::None;
    lastNow_ = now;
    elapsedMs_ = 0;
    cooldownLeftMs_ = 0;
    dayMs_ = 0;
    usedMs_ = 0;
    pulse_ = 0;
    locked_ = false;
    moisture_ = NAN;
  }

  // 每次 loop 调用。moisture 为 NAN 表示传感器故障（调用方负责去抖）；tankOk 为 false 表示缺水。
  void update(uint32_t now, float moisture, bool tankOk, const Settings& s) {
    account(now);
    if (locked_) {
      if (phase_ != Phase::Lockout) enter(Phase::Lockout);
      return;
    }
    if (!tankOk) {
      if (phase_ != Phase::TankEmpty) enter(Phase::TankEmpty);
      return;
    }
    if (isnan(moisture)) {
      if (phase_ != Phase::SensorFault) enter(Phase::SensorFault);
      return;
    }
    moisture_ = moisture;
    if (phase_ == Phase::TankEmpty || phase_ == Phase::SensorFault) rest();

    switch (phase_) {
      case Phase::Idle:
        if (moisture < s.startPct && elapsedMs_ >= kIdleSettleMs && budgetLeftMs(s) > 0) {
          startCycle(Trigger::Auto, s);
        }
        break;
      case Phase::Watering:
        if (elapsedMs_ >= pulseMs_) enter(Phase::Soaking);
        break;
      case Phase::Soaking:
        if (elapsedMs_ >= s.soakS * 1000UL) afterSoak(s);
        break;
      case Phase::Cooldown:
        if (cooldownLeftMs_ == 0) enter(Phase::Idle);
        break;
      default:
        break;
    }
  }

  // 手动浇一次（按键短按、串口 water）。只在空闲或间隔等待时有效。
  bool manualWater(uint32_t now, const Settings& s) {
    if (phase_ != Phase::Idle && phase_ != Phase::Cooldown) return false;
    account(now);
    startCycle(Trigger::Manual, s);
    return true;
  }

  // 中止当前一轮（按键短按、串口 stop），之后按 cooldown 等待
  bool stop(uint32_t now, const Settings& s) {
    if (phase_ != Phase::Watering && phase_ != Phase::Soaking) return false;
    account(now);
    cooldownLeftMs_ = s.cooldownMin * 60000UL;
    enter(Phase::Cooldown);
    return true;
  }

  // 解除“浇了没用”的锁定（按键长按、串口 clear）
  bool clearFault(uint32_t now) {
    if (!locked_) return false;
    account(now);
    locked_ = false;
    cooldownLeftMs_ = 0;
    enter(Phase::Idle);
    return true;
  }

  Phase phase() const { return phase_; }
  bool pumpOn() const { return phase_ == Phase::Watering; }
  bool locked() const { return locked_; }
  uint8_t pulse() const { return pulse_; }
  Trigger trigger() const { return trigger_; }
  uint32_t usedTodayMs() const { return usedMs_; }

  uint32_t budgetLeftMs(const Settings& s) const {
    const uint32_t budget = s.dailyMaxS * 1000UL;
    return usedMs_ >= budget ? 0 : budget - usedMs_;
  }

  // 自动浇水因为每日上限而暂停
  bool dailyLimitReached(const Settings& s) const { return budgetLeftMs(s) == 0; }

  // 当前阶段还剩多少毫秒（开泵、渗透、间隔等待），其他阶段为 0
  uint32_t remainingMs(uint32_t now, const Settings& s) const {
    const uint32_t since = now - lastNow_;  // 距上次 update 的时间
    const uint32_t elapsed = addSat(elapsedMs_, since);
    switch (phase_) {
      case Phase::Watering:
        return left(pulseMs_, elapsed);
      case Phase::Soaking:
        return left(s.soakS * 1000UL, elapsed);
      case Phase::Cooldown:
        return left(cooldownLeftMs_, since);
      default:
        return 0;
    }
  }

 private:
  // 不用 UINT32_MAX：avr-libc 在 C++ 里要定义 __STDC_LIMIT_MACROS 才提供
  static uint32_t addSat(uint32_t a, uint32_t b) { return a > 0xFFFFFFFFUL - b ? 0xFFFFFFFFUL : a + b; }
  static uint32_t left(uint32_t total, uint32_t used) { return used >= total ? 0 : total - used; }

  void enter(Phase p) {
    phase_ = p;
    elapsedMs_ = 0;
  }

  // 推进内部时钟：当前阶段已用时间、间隔倒计时、开泵用量；每满 24 小时用量清零
  void account(uint32_t now) {
    uint32_t d = now - lastNow_;
    lastNow_ = now;
    if (pumpOn()) usedMs_ = addSat(usedMs_, d);
    elapsedMs_ = addSat(elapsedMs_, d);
    cooldownLeftMs_ = left(cooldownLeftMs_, d);
    while (d >= kDayMs - dayMs_) {
      d -= kDayMs - dayMs_;
      dayMs_ = 0;
      usedMs_ = 0;
    }
    dayMs_ += d;
  }

  // 回到空闲；间隔还没到就继续等
  void rest() { enter(cooldownLeftMs_ == 0 ? Phase::Idle : Phase::Cooldown); }

  void startCycle(Trigger t, const Settings& s) {
    trigger_ = t;
    pulse_ = 0;
    cycleStartMoisture_ = moisture_;
    startPulse(s);
  }

  void startPulse(const Settings& s) {
    ++pulse_;
    pulseMs_ = s.pulseS * 1000UL;
    if (trigger_ == Trigger::Auto) {
      const uint32_t remaining = budgetLeftMs(s);
      if (pulseMs_ > remaining) pulseMs_ = remaining;
    }
    enter(Phase::Watering);
  }

  void afterSoak(const Settings& s) {
    if (trigger_ == Trigger::Manual) {  // 手动只浇一次
      rest();
      return;
    }
    const bool done = moisture_ >= s.targetPct;
    if (!done && pulse_ < s.maxPulses && budgetLeftMs(s) > 0) {
      startPulse(s);
      return;
    }
    if (!done && pulse_ >= s.maxPulses && !(moisture_ - cycleStartMoisture_ >= MIN_RISE_PCT)) {
      locked_ = true;
      enter(Phase::Lockout);
      return;
    }
    cooldownLeftMs_ = s.cooldownMin * 60000UL;
    enter(Phase::Cooldown);
  }

  Phase phase_ = Phase::Idle;
  Trigger trigger_ = Trigger::None;
  uint32_t lastNow_ = 0;
  uint32_t elapsedMs_ = 0;       // 进入当前阶段后经过的时间（封顶，不回绕）
  uint32_t pulseMs_ = 0;         // 这次开泵的时长
  uint32_t cooldownLeftMs_ = 0;  // 距下次允许自动浇水还剩的时间
  uint32_t dayMs_ = 0;           // 当前 24 小时统计周期已过去的时间
  uint32_t usedMs_ = 0;          // 当前统计周期内的开泵用量
  float moisture_ = NAN;
  float cycleStartMoisture_ = NAN;
  uint8_t pulse_ = 0;
  bool locked_ = false;
};

}  // namespace plant
