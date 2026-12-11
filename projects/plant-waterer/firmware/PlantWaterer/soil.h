#pragma once
// 土壤湿度：原始读数换算成百分比、合理性检查、平滑。纯逻辑，可在电脑上测试。

#include <math.h>
#include <stdint.h>

namespace plant {

// dry = 干燥时（空气中）的原始读数，wet = 湿润时（水中）的原始读数。
// 电容式传感器越湿读数越小（dry > wet），电阻式相反，两种方向都支持。
struct Calibration {
  int16_t dry;
  int16_t wet;
};

const int16_t kAdcMax = 1023;
const int16_t kMinSpan = 50;  // dry 与 wet 至少差这么多，否则校准无效

inline int16_t absDiff(int16_t a, int16_t b) { return a > b ? a - b : b - a; }

inline bool calibrationValid(const Calibration& c) {
  return c.dry >= 0 && c.dry <= kAdcMax && c.wet >= 0 && c.wet <= kAdcMax &&
         absDiff(c.dry, c.wet) >= kMinSpan;
}

// 原始读数是否可信：贴着 0 或满量程多半是短路或断线；离校准范围太远（超出半个量程）
// 多半是传感器拔出来了或者坏了。
inline bool rawPlausible(float raw, const Calibration& c) {
  if (isnan(raw) || raw < 5.0f || raw > kAdcMax - 5) return false;
  const float lo = c.dry < c.wet ? c.dry : c.wet;
  const float hi = c.dry < c.wet ? c.wet : c.dry;
  const float margin = (hi - lo) / 2.0f;
  return raw >= lo - margin && raw <= hi + margin;
}

// 原始读数 → 湿度百分比（0~100）。读数或校准不可信时返回 NAN。
inline float moisturePercent(float raw, const Calibration& c) {
  if (!calibrationValid(c) || !rawPlausible(raw, c)) return NAN;
  float pct = (c.dry - raw) * 100.0f / (c.dry - c.wet);
  if (pct < 0.0f) pct = 0.0f;
  if (pct > 100.0f) pct = 100.0f;
  return pct;
}

// 指数平滑：alpha 越小越平稳、反应越慢
class Smoother {
 public:
  explicit Smoother(float alpha) : alpha_(alpha), value_(NAN) {}
  float add(float x) {
    value_ = isnan(value_) ? x : value_ + alpha_ * (x - value_);
    return value_;
  }
  float value() const { return value_; }
  void reset() { value_ = NAN; }

 private:
  float alpha_;
  float value_;
};

}  // namespace plant
