#pragma once
// 整数与浮点的小工具：限幅、死区、斜坡、区间映射、查表插值。
// 不依赖 Arduino，可在电脑上单测；只用 C++11，AVR 也能编译。
// 注意：AVR 的 Arduino.h 把 abs/min/max/constrain/round 定义成宏，这里的函数都避开这些名字。

#include <stddef.h>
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

// 折线上的一点（interpolate 查表用）
struct CurvePoint {
  float x;
  float y;
};

// 按折线查表：points 按 x 从小到大排列，x 落在两点之间时线性插值，超出两端取端点的 y；x 是 NaN 时返回 NaN。
// 用于把非线性的读数换算成物理量：夏普红外测距、电池放电曲线、厂家给的热敏电阻分度表等。
// x 相同的相邻两点表示台阶，x 正好落在台阶上时取前一点的 y。
inline float interpolate(const CurvePoint* points, size_t count, float x) {
  if (x != x) return x;  // NaN
  if (count == 0) return 0.0f;
  if (x <= points[0].x) return points[0].y;
  for (size_t i = 1; i < count; ++i) {
    const CurvePoint& b = points[i];
    if (x <= b.x) {
      const CurvePoint& a = points[i - 1];  // 走到这里说明 x > a.x，所以 b.x > a.x，不会除以 0
      float t = (x - a.x) / (b.x - a.x);
      return a.y + t * (b.y - a.y);
    }
  }
  return points[count - 1].y;
}

template <size_t N>
inline float interpolate(const CurvePoint (&points)[N], float x) {
  return interpolate(points, N, x);
}

}  // namespace wyvern
