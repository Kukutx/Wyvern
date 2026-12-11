#pragma once
// 环境读数的纯计算：合理性检查、校准、露点。不依赖 Arduino，可在电脑上测试。

#include <math.h>

namespace env {

// 一次读数。单位：°C、%RH、hPa。没有该项数据（传感器不支持或读数无效）时为 NAN。
struct Sample {
  float t;
  float h;
  float p;
};

inline Sample emptySample() { return Sample{NAN, NAN, NAN}; }

inline bool has(float x) { return !isnan(x); }

// 传感器手册给出的测量范围，超出视为读数错误
inline bool plausibleTemperature(float t) { return has(t) && t >= -40.0f && t <= 85.0f; }
inline bool plausibleHumidity(float h) { return has(h) && h >= 0.0f && h <= 100.0f; }
inline bool plausiblePressure(float p) { return has(p) && p >= 300.0f && p <= 1100.0f; }

// 不合理的分量置为 NAN，其余保留
inline Sample sanitize(Sample s) {
  if (!plausibleTemperature(s.t)) s.t = NAN;
  if (!plausibleHumidity(s.h)) s.h = NAN;
  if (!plausiblePressure(s.p)) s.p = NAN;
  return s;
}

// 加上校准偏移；湿度限制在 0~100
inline Sample calibrate(Sample s, float tempOffset, float humOffset) {
  if (has(s.t)) s.t += tempOffset;
  if (has(s.h)) {
    s.h += humOffset;
    if (s.h < 0.0f) s.h = 0.0f;
    if (s.h > 100.0f) s.h = 100.0f;
  }
  return s;
}

// 至少要有温度才算一次可用的读数
inline bool usable(const Sample& s) { return has(s.t); }

// 露点（°C），Magnus 公式（Sonntag 1990 系数），-45~60°C 范围内误差约 0.35°C
inline float dewPoint(float t, float rh) {
  if (!has(t) || !has(rh) || rh <= 0.0f) return NAN;
  const float a = 17.62f;
  const float b = 243.12f;
  const float gamma = logf(rh / 100.0f) + a * t / (b + t);
  return b * gamma / (a - gamma);
}

}  // namespace env
