#pragma once
// 码盘闭环动作：两轮差速底盘按脉冲数走准距离 / 角度。纯逻辑，可在电脑上单测。
//
// 单路码盘（如 HC-020K）分不出正反转，方向取自下发的指令。
// 直行时用左右轮脉冲差做比例修正让车走直；接近目标时减速，减少冲过头；
// 超时、堵转（一段时间没有新脉冲）自动结束。
//
//   wyvern::DriveGoal goal;
//   goal.start(DriveGoal::Straight, +1, ticksForDistance(50, mpt), 150, left.count(), right.count(), millis(), 5000);
//   每个控制周期：Wheels w = goal.step(left.count(), right.count(), millis(), params);

#include <stdint.h>

#include "wyvern_diff_drive.h"
#include "wyvern_numeric.h"

namespace wyvern {

struct DriveGoalParams {
  int minDuty = 70;        // 低于它轮子转不动
  long slowTicks = 12;     // 距目标还剩这么多脉冲时开始减速
  int kpX10 = 8;           // 直行纠偏：每差 1 个脉冲修正 0.8 占空比
  uint32_t stallMs = 600;  // 这么久没有新脉冲视为堵转
};

class DriveGoal {
 public:
  enum Kind : uint8_t { None, Straight, Spin };
  enum State : uint8_t { Idle, Running, Done, Blocked, Timeout, Stalled, Cancelled };

  static const char* stateName(State s) {
    switch (s) {
      case Idle:
        return "idle";
      case Running:
        return "run";
      case Done:
        return "done";
      case Blocked:
        return "blocked";
      case Timeout:
        return "timeout";
      case Stalled:
        return "stalled";
      case Cancelled:
        return "cancel";
    }
    return "?";
  }

  // dir：直行 +1 前进 / -1 后退；原地转 +1 右转 / -1 左转。targetTicks 为每个轮子要走的脉冲数。
  void start(Kind kind, int dir, long targetTicks, int duty, long ticksL, long ticksR, uint32_t now,
             uint32_t timeoutMs) {
    kind_ = kind;
    state_ = targetTicks > 0 ? Running : Done;
    dir_ = dir >= 0 ? 1 : -1;
    target_ = targetTicks;
    duty_ = clamp(duty, 0, 255);
    baseL_ = ticksL;
    baseR_ = ticksR;
    startMs_ = now;
    timeoutMs_ = timeoutMs;
    lastProgress_ = 0;
    lastProgressMs_ = now;
  }

  // 每个控制周期调用一次，返回左右轮目标占空比；达成或出错时更新状态并返回 0
  Wheels step(long ticksL, long ticksR, uint32_t now, const DriveGoalParams& p) {
    if (state_ != Running) return Wheels{0, 0};
    long dl = ticksL - baseL_;
    long dr = ticksR - baseR_;
    long progress = (dl + dr) / 2;
    if (progress >= target_) {
      state_ = Done;
      return Wheels{0, 0};
    }
    if (now - startMs_ > timeoutMs_) {  // 无符号差：millis() 回绕、超时设得再长都不会误判
      state_ = Timeout;
      return Wheels{0, 0};
    }
    if (progress != lastProgress_) {
      lastProgress_ = progress;
      lastProgressMs_ = now;
    } else if (now - lastProgressMs_ > p.stallMs) {
      state_ = Stalled;
      return Wheels{0, 0};
    }

    int base = duty_;
    long remaining = target_ - progress;
    if (p.slowTicks > 0 && remaining < p.slowTicks) {
      base = p.minDuty + static_cast<int>((duty_ - p.minDuty) * remaining / p.slowTicks);
    }
    if (base < p.minDuty) base = p.minDuty;
    // 左轮快了（dl > dr）就给左轮减、右轮加。先限幅再乘，脉冲差再大也不会溢出；
    // 修正量超过 255 时两轮反正都已打到头，限幅不改变结果
    long corrL = clamp(dl - dr, -10000L, 10000L) * clamp(p.kpX10, -10000, 10000) / 10;
    int corr = static_cast<int>(clamp(corrL, -255L, 255L));
    int l = clamp(base - corr, 0, 255);
    int r = clamp(base + corr, 0, 255);
    if (kind_ == Straight) return Wheels{dir_ * l, dir_ * r};
    return Wheels{dir_ * l, -dir_ * r};  // 原地转：两轮反向
  }

  // 只结束正在执行的动作；已结束的保留原因
  void cancel(State why) {
    if (state_ == Running) state_ = why;
  }

  // 已完成的比例 0..1000
  int progressPermille(long ticksL, long ticksR) const {
    if (target_ <= 0) return 1000;
    long p = ((ticksL - baseL_) + (ticksR - baseR_)) / 2;
    long pm = p * 1000 / target_;
    return static_cast<int>(pm < 0 ? 0 : (pm > 1000 ? 1000 : pm));
  }

  bool running() const { return state_ == Running; }
  // 直行前进时才需要避障拦截
  bool forward() const { return kind_ == Straight && dir_ > 0; }
  Kind kind() const { return kind_; }
  State state() const { return state_; }
  int dir() const { return dir_; }
  long target() const { return target_; }
  uint32_t startMs() const { return startMs_; }

 private:
  Kind kind_ = None;
  State state_ = Idle;
  int dir_ = 1;
  long target_ = 0;
  int duty_ = 150;
  long baseL_ = 0, baseR_ = 0;
  uint32_t startMs_ = 0, timeoutMs_ = 0;
  long lastProgress_ = 0;
  uint32_t lastProgressMs_ = 0;
};

}  // namespace wyvern
