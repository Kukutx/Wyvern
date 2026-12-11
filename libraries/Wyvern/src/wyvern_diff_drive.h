#pragma once
// 两轮差速底盘的纯计算逻辑：摇杆 → 左右轮占空比、前方障碍拦截、软起步。
// 不依赖 Arduino，可在电脑上单测。占空比统一用 -255..255（正数前进），
// 与 HBridgeMotor::set() 的输入一致。

#include "wyvern_numeric.h"

namespace wyvern {

struct Wheels {
  int left;  // -255..255，正数前进
  int right;
};

inline bool operator==(const Wheels& a, const Wheels& b) { return a.left == b.left && a.right == b.right; }
inline bool operator!=(const Wheels& a, const Wheels& b) { return !(a == b); }

struct DriveLimits {
  int deadzone;  // 摇杆死区，0..99（输入范围 -100..100）
  int maxDuty;   // 速度档 100% 时的最大占空比，0..255
  int minDuty;   // 电机克服静摩擦的最小占空比；非 0 输出至少这么大
};

// 0..100 的轮速百分比 → 占空比；非 0 时至少 minDuty，保证电机能起步
inline int pctToDuty(int pct, int topDuty, int minDuty) {
  pct = clamp(pct, -100, 100);
  if (pct == 0) return 0;
  topDuty = clamp(topDuty, 0, 255);
  minDuty = clamp(minDuty, 0, 255);
  if (topDuty < minDuty) topDuty = minDuty;  // 速度档很低时也至少给到起步占空比
  int mag = minDuty + (absOf(pct) * (topDuty - minDuty) + 50) / 100;
  return signOf(pct) * mag;
}

// 单摇杆混控（arcade）：x 右为正、y 前为正，范围 -100..100；speedPct 为速度档 0..100。
// 左 = y + x，右 = y - x，超过 100 时按比例缩小，保持转弯半径不变。
inline Wheels arcadeMix(int x, int y, int speedPct, const DriveLimits& lim) {
  x = applyDeadzone(x, lim.deadzone);
  y = applyDeadzone(y, lim.deadzone);
  int l = y + x;
  int r = y - x;
  int m = absOf(l) > absOf(r) ? absOf(l) : absOf(r);
  if (m > 100) {
    l = l * 100 / m;
    r = r * 100 / m;
  }
  int top = clamp(lim.maxDuty, 0, 255) * clamp(speedPct, 0, 100) / 100;
  if (top == 0) return Wheels{0, 0};
  return Wheels{pctToDuty(l, top, lim.minDuty), pctToDuty(r, top, lim.minDuty)};
}

// 双摇杆（tank）：左右轮各给 -100..100
inline Wheels tankMix(int left, int right, int speedPct, const DriveLimits& lim) {
  left = applyDeadzone(left, lim.deadzone);
  right = applyDeadzone(right, lim.deadzone);
  int top = clamp(lim.maxDuty, 0, 255) * clamp(speedPct, 0, 100) / 100;
  if (top == 0) return Wheels{0, 0};
  return Wheels{pctToDuty(left, top, lim.minDuty), pctToDuty(right, top, lim.minDuty)};
}

// 净前进：两轮合速度向前（原地转向、后退都不算）
inline bool isNetForward(Wheels w) { return w.left + w.right > 0; }

// 前方有障碍时禁止净前进；后退和原地转向（左右轮反向）不受影响
inline Wheels blockForward(Wheels w, bool blocked) {
  if (!blocked || !isNetForward(w)) return w;
  if (w.left > 0) w.left = 0;
  if (w.right > 0) w.right = 0;
  return w;
}

// 两轮各自向目标靠近最多 step
inline Wheels rampToward(Wheels current, Wheels target, int step) {
  return Wheels{rampToward(current.left, target.left, step), rampToward(current.right, target.right, step)};
}

}  // namespace wyvern
