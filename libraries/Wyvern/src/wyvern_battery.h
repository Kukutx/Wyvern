#pragma once
// 电池电压：分压换算、带回差的电量分级、锂电池剩余电量估算。纯逻辑，可在电脑上单测。
// 电池经分压电阻接到 ADC：Vadc = Vbat × Rlow / (Rhigh + Rlow)。
// 平滑读数用 filter.h 里的 Ema。

#include <stdint.h>

#include "wyvern_numeric.h"

namespace wyvern {

enum class BatteryLevel : uint8_t { Unknown, Ok, Low, Critical };

inline const char* batteryLevelName(BatteryLevel l) {
  switch (l) {
    case BatteryLevel::Ok:
      return "ok";
    case BatteryLevel::Low:
      return "low";
    case BatteryLevel::Critical:
      return "critical";
    default:
      return "unknown";
  }
}

// ADC 读到的毫伏数 → 电池电压（伏）。ESP32 用 analogReadMilliVolts() 得到已校准的毫伏数。
inline float batteryVolts(uint32_t adcMilliVolts, float rHigh, float rLow) {
  return rLow > 0.0f ? static_cast<float>(adcMilliVolts) / 1000.0f * (rHigh + rLow) / rLow : 0.0f;
}

// 带回差的分级：进入 Low / Critical 后要回升 hysteresis 伏才解除，避免在阈值附近来回跳。
// 低于 1V 视为没接电池检测。
inline BatteryLevel classifyBattery(float v, BatteryLevel prev, float low, float critical, float hysteresis) {
  if (v < 1.0f) return BatteryLevel::Unknown;
  if (prev == BatteryLevel::Critical && v < critical + hysteresis) return BatteryLevel::Critical;
  if (v < critical) return BatteryLevel::Critical;
  if (prev == BatteryLevel::Low && v < low + hysteresis) return BatteryLevel::Low;
  if (v < low) return BatteryLevel::Low;
  return BatteryLevel::Ok;
}

// 锂离子 / 锂聚合物电池（3.7V 标称）静置电压 → 剩余电量 0..100。
// cells 为串联节数。负载下电压会偏低，只适合作粗略提示。
inline int liIonPercent(float volts, int cells = 1) {
  static const CurvePoint kCurve[] = {{3.30f, 0.0f},  {3.50f, 5.0f},  {3.60f, 10.0f}, {3.70f, 20.0f}, {3.75f, 30.0f},
                                      {3.80f, 40.0f}, {3.85f, 50.0f}, {3.95f, 65.0f}, {4.05f, 80.0f}, {4.20f, 100.0f}};
  if (cells <= 0) return 0;
  float pct = interpolate(kCurve, volts / static_cast<float>(cells));
  return pct > 0.0f ? static_cast<int>(pct + 0.5f) : 0;  // NaN 也落到 0
}

}  // namespace wyvern
