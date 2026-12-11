#pragma once
// 整数与浮点的小工具：限幅、死区、斜坡、区间映射。
// 不依赖 Arduino，可在电脑上单测；只用 C++11，AVR 也能编译。
// 注意：AVR 的 Arduino.h 把 abs/min/max/constrain/round 定义成宏，这里的函数都避开这些名字。

#include <stdint.h>

namespace wyvern {

template <class T>
constexpr T clamp(T v, T lo, T hi) {
  return v < lo ? lo : (v > hi ? hi : v);
}

template <class T>
constexpr T absOf(T v) {
  return v < T(0) ? -v : v;
}

// 正数返回 1，负数返回 -1，0 返回 0
template <class T>
constexpr int signOf(T v) {
  return (T(0) < v) - (v < T(0));
}

// 去掉中心死区，并把剩余行程重新拉满到 0..range，出死区时不会跳变。
// 输入先限幅到 -range..range。
inline int applyDeadzone(int v, int deadzone, int range = 100) {
  if (range <= 0) return 0;
  v = clamp(v, -range, range);
  deadzone = clamp(deadzone, 0, range - 1);
  if (absOf(v) <= deadzone) return 0;
  return signOf(v) * (int)((long)(absOf(v) - deadzone) * range / (range - deadzone));
}

// 每次调用向 target 靠近最多 step（step <= 0 时直接到位），用于软起步、软停车。
inline int rampToward(int current, int target, int step) {
  if (step <= 0) return target;
  if (target > current) return target - current > step ? current + step : target;
  if (target < current) return current - target > step ? current - step : target;
  return current;
}

// 线性映射并限幅到输出区间；输入区间为空时返回 outLo。
// 与 Arduino 的 map() 不同：结果不会超出输出区间，也不会除以 0，中间结果也不会溢出
// （按 32 位 long 设计：各量的差不超过 2^32，乘积用无符号 64 位算）。
inline long mapRange(long v, long inLo, long inHi, long outLo, long outHi) {
  if (inHi == inLo) return outLo;
  v = inLo < inHi ? clamp(v, inLo, inHi) : clamp(v, inHi, inLo);  // 先限幅输入，结果相同，乘积更小
  int64_t dv = static_cast<int64_t>(v) - inLo;
  int64_t din = static_cast<int64_t>(inHi) - inLo;
  int64_t dout = static_cast<int64_t>(outHi) - outLo;
  bool neg = (dv < 0) != (din < 0) ? dout >= 0 : dout < 0;
  uint64_t mag = static_cast<uint64_t>(dv < 0 ? -dv : dv) * static_cast<uint64_t>(dout < 0 ? -dout : dout) /
                 static_cast<uint64_t>(din < 0 ? -din : din);  // |dv| <= |din|，所以 mag <= |dout|
  return static_cast<long>(neg ? outLo - static_cast<int64_t>(mag) : outLo + static_cast<int64_t>(mag));
}

inline float mapRangef(float v, float inLo, float inHi, float outLo, float outHi) {
  if (inHi == inLo) return outLo;
  float r = outLo + (v - inLo) * (outHi - outLo) / (inHi - inLo);
  float lo = outLo < outHi ? outLo : outHi;
  float hi = outLo < outHi ? outHi : outLo;
  return clamp(r, lo, hi);
}

}  // namespace wyvern
