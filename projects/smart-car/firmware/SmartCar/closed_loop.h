#pragma once
// 测速码盘闭环：按码盘脉冲走准距离 / 角度。纯逻辑，不依赖 Arduino，可在电脑上单测。
//
// 码盘（如 HC-020K）只有一路信号，分不出正反转；方向取自我们下发的指令。
// 直行时用左右轮脉冲差做比例修正，让车走直；接近目标时减速，减少冲过头。

#include <stdint.h>
#include "drive.h"

namespace cl {

enum class Kind : uint8_t { None, Straight, Spin };
enum class State : uint8_t { Idle, Running, Done, Blocked, Timeout, Stalled, Cancelled };

inline const char* stateName(State s) {
  switch (s) {
    case State::Idle: return "idle";
    case State::Running: return "run";
    case State::Done: return "done";
    case State::Blocked: return "blocked";
    case State::Timeout: return "timeout";
    case State::Stalled: return "stalled";
    case State::Cancelled: return "cancel";
  }
  return "?";
}

struct Params {
  int minDuty = 70;          // 低于它轮子转不动
  long slowTicks = 12;       // 距目标还剩这么多脉冲时开始减速
  int kpX10 = 8;             // 直行纠偏：每差 1 个脉冲修正 0.8 占空比
  uint32_t stallMs = 600;    // 这么久没有新脉冲视为堵转
};

struct Goal {
  Kind kind = Kind::None;
  State state = State::Idle;
  int dir = 1;               // 直行：+1 前进 / -1 后退；原地转：+1 右转 / -1 左转
  long target = 0;           // 每个轮子需要走的脉冲数
  int duty = 150;            // 巡航占空比
  long baseL = 0, baseR = 0; // 开始时的累计脉冲
  uint32_t startMs = 0, deadlineMs = 0;
  long lastProgress = 0;
  uint32_t lastProgressMs = 0;

  bool running() const { return state == State::Running; }
  // 直行前进时才需要避障拦截
  bool forward() const { return kind == Kind::Straight && dir > 0; }
};

inline void start(Goal& g, Kind kind, int dir, long targetTicks, int duty, long ticksL, long ticksR,
                  uint32_t now, uint32_t timeoutMs) {
  g.kind = kind;
  g.state = targetTicks > 0 ? State::Running : State::Done;
  g.dir = dir >= 0 ? 1 : -1;
  g.target = targetTicks;
  g.duty = drive::clampi(duty, 0, 255);
  g.baseL = ticksL;
  g.baseR = ticksR;
  g.startMs = now;
  g.deadlineMs = now + timeoutMs;
  g.lastProgress = 0;
  g.lastProgressMs = now;
}

// 已完成的比例 0..1000
inline int progressPermille(const Goal& g, long ticksL, long ticksR) {
  if (g.target <= 0) return 1000;
  long p = ((ticksL - g.baseL) + (ticksR - g.baseR)) / 2;
  return (int)drive::clampi((int)(p * 1000 / g.target), 0, 1000);
}

// 每个控制周期调用一次，返回左右轮目标占空比；目标达成或出错时更新 g.state 并返回 0
inline Wheels step(Goal& g, long ticksL, long ticksR, uint32_t now, const Params& p) {
  if (g.state != State::Running) return Wheels{0, 0};
  long dl = ticksL - g.baseL;
  long dr = ticksR - g.baseR;
  long progress = (dl + dr) / 2;
  if (progress >= g.target) {
    g.state = State::Done;
    return Wheels{0, 0};
  }
  if ((int32_t)(now - g.deadlineMs) > 0) {
    g.state = State::Timeout;
    return Wheels{0, 0};
  }
  if (progress != g.lastProgress) {
    g.lastProgress = progress;
    g.lastProgressMs = now;
  } else if (now - g.lastProgressMs > p.stallMs) {
    g.state = State::Stalled;
    return Wheels{0, 0};
  }

  int base = g.duty;
  long remaining = g.target - progress;
  if (remaining < p.slowTicks && p.slowTicks > 0) {
    base = p.minDuty + (int)((g.duty - p.minDuty) * remaining / p.slowTicks);
  }
  if (base < p.minDuty) base = p.minDuty;
  // 左轮快了（dl > dr）就给左轮减、右轮加
  int corr = (int)((dl - dr) * p.kpX10 / 10);
  int l = drive::clampi(base - corr, 0, 255);
  int r = drive::clampi(base + corr, 0, 255);
  if (g.kind == Kind::Straight) return Wheels{g.dir * l, g.dir * r};
  return Wheels{g.dir * l, -g.dir * r};  // 原地转：两轮反向
}

inline void cancel(Goal& g, State why) {
  if (g.state == State::Running) g.state = why;
}

}  // namespace cl
