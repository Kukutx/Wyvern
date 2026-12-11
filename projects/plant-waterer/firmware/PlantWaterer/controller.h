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

// now 是否已到达或越过 t（millis() 回绕安全）
inline bool reached(uint32_t now, uint32_t t) { return static_cast<int32_t>(now - t) >= 0; }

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

class Controller {
 public:
  void begin(uint32_t now) {
    phase_ = Phase::Idle;
    phaseStart_ = now;
    lastNow_ = now;
    dayStart_ = now;
    nextAutoAt_ = now;
    usedMs_ = 0;
    pulse_ = 0;
    trigger_ = Trigger::None;
    locked_ = false;
    moisture_ = NAN;
  }

  // 每次 loop 调用。moisture 为 NAN 表示传感器故障（调用方负责去抖）；tankOk 为 false 表示缺水。
  void update(uint32_t now, float moisture, bool tankOk, const Settings& s) {
    account(now);
    if (locked_) {
      if (phase_ != Phase::Lockout) enter(Phase::Lockout, now);
      return;
    }
    if (!tankOk) {
      if (phase_ != Phase::TankEmpty) enter(Phase::TankEmpty, now);
      return;
    }
    if (isnan(moisture)) {
      if (phase_ != Phase::SensorFault) enter(Phase::SensorFault, now);
      return;
    }
    moisture_ = moisture;
    if (phase_ == Phase::TankEmpty || phase_ == Phase::SensorFault) rest(now);

    switch (phase_) {
      case Phase::Idle:
        if (moisture < s.startPct && reached(now, phaseStart_ + kIdleSettleMs) && budgetLeftMs(s) > 0) {
          startCycle(now, Trigger::Auto, s);
        }
        break;
      case Phase::Watering:
        if (reached(now, phaseStart_ + pulseMs_)) enter(Phase::Soaking, now);
        break;
      case Phase::Soaking:
        if (reached(now, phaseStart_ + s.soakS * 1000UL)) afterSoak(now, s);
        break;
      case Phase::Cooldown:
        if (reached(now, nextAutoAt_)) enter(Phase::Idle, now);
        break;
      default:
        break;
    }
  }

  // 手动浇一次（按键短按、串口 water）。只在空闲或间隔等待时有效。
  bool manualWater(uint32_t now, const Settings& s) {
    if (phase_ != Phase::Idle && phase_ != Phase::Cooldown) return false;
    account(now);
    startCycle(now, Trigger::Manual, s);
    return true;
  }

  // 中止当前一轮（按键短按、串口 stop），之后按 cooldown 等待
  bool stop(uint32_t now, const Settings& s) {
    if (phase_ != Phase::Watering && phase_ != Phase::Soaking) return false;
    account(now);
    nextAutoAt_ = now + s.cooldownMin * 60000UL;
    enter(Phase::Cooldown, now);
    return true;
  }

  // 解除“浇了没用”的锁定（按键长按、串口 clear）
  bool clearFault(uint32_t now) {
    if (!locked_) return false;
    locked_ = false;
    nextAutoAt_ = now;
    enter(Phase::Idle, now);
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
    uint32_t end;
    switch (phase_) {
      case Phase::Watering:
        end = phaseStart_ + pulseMs_;
        break;
      case Phase::Soaking:
        end = phaseStart_ + s.soakS * 1000UL;
        break;
      case Phase::Cooldown:
        end = nextAutoAt_;
        break;
      default:
        return 0;
    }
    return reached(now, end) ? 0 : end - now;
  }

 private:
  void enter(Phase p, uint32_t now) {
    phase_ = p;
    phaseStart_ = now;
  }

  // 统计开泵时间；每满 24 小时清零一次
  void account(uint32_t now) {
    if (pumpOn()) usedMs_ += now - lastNow_;
    lastNow_ = now;
    while (reached(now, dayStart_ + kDayMs)) {
      dayStart_ += kDayMs;
      usedMs_ = 0;
    }
  }

  // 回到空闲；间隔还没到就继续等
  void rest(uint32_t now) { enter(reached(now, nextAutoAt_) ? Phase::Idle : Phase::Cooldown, now); }

  void startCycle(uint32_t now, Trigger t, const Settings& s) {
    trigger_ = t;
    pulse_ = 0;
    cycleStartMoisture_ = moisture_;
    startPulse(now, s);
  }

  void startPulse(uint32_t now, const Settings& s) {
    ++pulse_;
    pulseMs_ = s.pulseS * 1000UL;
    if (trigger_ == Trigger::Auto) {
      const uint32_t left = budgetLeftMs(s);
      if (pulseMs_ > left) pulseMs_ = left;
    }
    enter(Phase::Watering, now);
  }

  void afterSoak(uint32_t now, const Settings& s) {
    if (trigger_ == Trigger::Manual) {  // 手动只浇一次
      rest(now);
      return;
    }
    const bool done = moisture_ >= s.targetPct;
    if (!done && pulse_ < s.maxPulses && budgetLeftMs(s) > 0) {
      startPulse(now, s);
      return;
    }
    if (!done && pulse_ >= s.maxPulses && !(moisture_ - cycleStartMoisture_ >= MIN_RISE_PCT)) {
      locked_ = true;
      enter(Phase::Lockout, now);
      return;
    }
    nextAutoAt_ = now + s.cooldownMin * 60000UL;
    enter(Phase::Cooldown, now);
  }

  Phase phase_ = Phase::Idle;
  Trigger trigger_ = Trigger::None;
  uint32_t phaseStart_ = 0;
  uint32_t pulseMs_ = 0;
  uint32_t lastNow_ = 0;
  uint32_t dayStart_ = 0;
  uint32_t nextAutoAt_ = 0;
  uint32_t usedMs_ = 0;
  float moisture_ = NAN;
  float cycleStartMoisture_ = NAN;
  uint8_t pulse_ = 0;
  bool locked_ = false;
};

}  // namespace plant
