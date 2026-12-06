#pragma once
// 差速驱动的纯计算逻辑：摇杆 → 左右轮占空比。
// 不依赖 Arduino，可在电脑上做单元测试（test/test_drive）。

#include <stdint.h>

struct Wheels {
  int left;   // -255..255，正数前进
  int right;
};

namespace drive {

inline int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline int absi(int v) { return v < 0 ? -v : v; }
inline int signi(int v) { return (v > 0) - (v < 0); }

// 去掉摇杆中心死区，并把剩余行程重新拉满到 0..100，避免出死区时速度跳变
inline int applyDeadzone(int v, int deadzone) {
  v = clampi(v, -100, 100);
  if (absi(v) <= deadzone) return 0;
  return signi(v) * (absi(v) - deadzone) * 100 / (100 - deadzone);
}

// 0..100 的轮速百分比映射到占空比；非 0 时至少 minDuty，保证电机能起步
inline int pctToDuty(int pct, int topDuty, int minDuty) {
  if (pct == 0) return 0;
  if (topDuty < minDuty) topDuty = minDuty;
  int mag = minDuty + (absi(pct) * (topDuty - minDuty) + 50) / 100;
  return signi(pct) * mag;
}

// 摇杆 x（右为正）、y（前为正），范围 -100..100；speedPct 为网页上的速度档 0..100
inline Wheels mix(int x, int y, int speedPct, int deadzone, int maxDuty, int minDuty) {
  x = applyDeadzone(x, deadzone);
  y = applyDeadzone(y, deadzone);
  int l = y + x;
  int r = y - x;
  // 归一化：保持左右轮速比例不变，最大不超过 100
  int m = absi(l) > absi(r) ? absi(l) : absi(r);
  if (m > 100) {
    l = l * 100 / m;
    r = r * 100 / m;
  }
  int top = maxDuty * clampi(speedPct, 0, 100) / 100;
  if (top == 0) return Wheels{0, 0};
  return Wheels{pctToDuty(l, top, minDuty), pctToDuty(r, top, minDuty)};
}

// 前方有障碍时禁止净前进；后退和原地转向（左右轮反向）不受影响
inline Wheels blockForward(Wheels w, bool blocked) {
  if (!blocked || w.left + w.right <= 0) return w;
  if (w.left > 0) w.left = 0;
  if (w.right > 0) w.right = 0;
  return w;
}

// 每个控制周期向目标值靠近最多 step，实现软起步/软停车
inline int rampToward(int current, int target, int step) {
  if (target > current) return current + (target - current > step ? step : target - current);
  if (target < current) return current - (current - target > step ? step : current - target);
  return current;
}

}  // namespace drive
