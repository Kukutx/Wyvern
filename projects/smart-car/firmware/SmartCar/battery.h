#pragma once
// 电池电压换算与分级。纯逻辑，可单测。
// 电池经分压电阻接到 ADC：Vadc = Vbat * Rlow / (Rhigh + Rlow)。

enum class BatteryLevel : unsigned char { Unknown, Ok, Low, Critical };

inline const char* batteryLevelName(BatteryLevel l) {
  switch (l) {
    case BatteryLevel::Ok: return "ok";
    case BatteryLevel::Low: return "low";
    case BatteryLevel::Critical: return "critical";
    default: return "unknown";
  }
}

inline float batteryVolts(unsigned adcMilliVolts, float rHigh, float rLow) {
  return adcMilliVolts / 1000.0f * (rHigh + rLow) / rLow;
}

// 指数平滑，alpha 越小越稳
inline float smooth(float prev, float v, float alpha) {
  return prev <= 0 ? v : prev + alpha * (v - prev);
}

// 带回差的分级：进入 Critical 后要回升 hysteresis 伏才解除，避免在阈值附近来回跳
inline BatteryLevel classifyBattery(float v, BatteryLevel prev, float low, float critical, float hysteresis) {
  if (v < 1.0f) return BatteryLevel::Unknown;   // 没接电池检测
  if (prev == BatteryLevel::Critical && v < critical + hysteresis) return BatteryLevel::Critical;
  if (v < critical) return BatteryLevel::Critical;
  if (prev == BatteryLevel::Low && v < low + hysteresis) return BatteryLevel::Low;
  if (v < low) return BatteryLevel::Low;
  return BatteryLevel::Ok;
}
