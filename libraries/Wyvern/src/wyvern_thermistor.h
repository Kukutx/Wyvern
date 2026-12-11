#pragma once
// NTC 热敏电阻测温。纯计算，不依赖 Arduino。
//
// 常见接法：3.3V（或 5V）→ 串联电阻 → ADC 引脚 → NTC → GND（ntcToGround = true）。
// 串联电阻取 NTC 在常用温度下的阻值（10k NTC 配 10k）时，这一段温度的分辨率最好。
//
//   float r = wyvern::ntcResistance(analogRead(A0), 4095, 10000.0f);
//   float c = wyvern::ntcCelsiusBeta(r, 10000.0f, 3950.0f);  // 25°C 时 10kΩ，B 值 3950（看规格书）
//
// 引脚悬空（NTC 断线）或被短路时返回 NAN，用 isnan() 判断。

#include <math.h>

namespace wyvern {

const float kKelvinOffset = 273.15f;

// 由 ADC 读数算 NTC 阻值（Ω）。adcMax：满量程读数（10 位 1023，12 位 4095）
inline float ntcResistance(int adc, int adcMax, float seriesOhm, bool ntcToGround = true) {
  if (adc <= 0 || adc >= adcMax || adcMax <= 0 || seriesOhm <= 0.0f) return NAN;
  float a = static_cast<float>(adc);
  float rest = static_cast<float>(adcMax - adc);
  return ntcToGround ? seriesOhm * a / rest : seriesOhm * rest / a;
}

// B 值公式：1/T = 1/T0 + ln(R/R0)/B。0~100°C 内误差一般在 1°C 以内
inline float ntcCelsiusBeta(float rOhm, float r0Ohm, float beta, float t0Celsius = 25.0f) {
  if (!(rOhm > 0.0f) || !(r0Ohm > 0.0f) || !(beta > 0.0f)) return NAN;
  float invT = 1.0f / (t0Celsius + kKelvinOffset) + logf(rOhm / r0Ohm) / beta;
  return 1.0f / invT - kKelvinOffset;
}

// Steinhart–Hart 公式：1/T = A + B·ln(R) + C·ln(R)³。系数由三个温度点标定得到，宽温区更准
inline float ntcCelsiusSteinhart(float rOhm, float a, float b, float c) {
  if (!(rOhm > 0.0f)) return NAN;
  float l = logf(rOhm);
  return 1.0f / (a + b * l + c * l * l * l) - kKelvinOffset;
}

}  // namespace wyvern
