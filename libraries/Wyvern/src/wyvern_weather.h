#pragma once
// 温湿度、气压的常用换算：露点、绝对湿度、体感温度（酷热指数）、海拔与海平面气压。
//
//   float dew = wyvern::dewPointC(sensor.celsius(), sensor.humidity());
//   if (wallCelsius < dew + 1.0f) Serial.println("墙面快要结露");
//   float feels = wyvern::heatIndexC(25.0f, 80.0f);
//   float msl = wyvern::seaLevelHpa(bme.readPressure() / 100.0f, 120.0f);  // 所在海拔 120 m
//
// - 输入是 NaN（传感器还没读到）时结果是 NaN，不会把无效读数算成看似正常的值；露点和绝对湿度在湿度不大于 0
//   时也是 NaN（对数没有定义）。
// - 露点、绝对湿度用 Magnus 公式（Sonntag 1990 系数），-45～60 °C 内露点误差约 0.35 °C。
// - 体感温度按美国国家气象局（NWS）的酷热指数算法：先用简式，结果在 26.7 °C（80 °F）以上时改用
//   Rothfusz 回归式并做低湿、高湿修正。只适用于炎热天气，低温时结果接近气温本身。
// - 海拔和海平面气压按国际标准大气的气压高度公式，适合几千米以内；天气变化会让同一地点的读数差几十米，
//   要准确海拔就用当地气象站给的海平面气压。

#include <math.h>

namespace wyvern {

// 露点（°C）：空气降到这个温度就会结露
inline float dewPointC(float celsius, float humidity) {
  if (isnan(celsius) || isnan(humidity) || humidity <= 0.0f) return NAN;
  const float a = 17.62f;
  const float b = 243.12f;
  const float gamma = logf(humidity / 100.0f) + a * celsius / (b + celsius);
  return b * gamma / (a - gamma);
}

// 绝对湿度（g/m³）：每立方米空气里的水汽质量，比较室内外湿度、判断开窗能不能除湿时用
inline float absoluteHumidity(float celsius, float humidity) {
  if (isnan(celsius) || isnan(humidity) || humidity <= 0.0f) return NAN;
  const float saturationHpa = 6.112f * expf(17.62f * celsius / (243.12f + celsius));
  return 216.74f * saturationHpa * (humidity / 100.0f) / (273.15f + celsius);
}

// 体感温度（°C），即酷热指数
inline float heatIndexC(float celsius, float humidity) {
  if (isnan(celsius) || isnan(humidity)) return NAN;
  const float t = celsius * 1.8f + 32.0f;
  const float rh = humidity;
  float hi = 0.5f * (t + 61.0f + (t - 68.0f) * 1.2f + rh * 0.094f);
  if ((hi + t) * 0.5f >= 80.0f) {
    hi = -42.379f + 2.04901523f * t + 10.14333127f * rh - 0.22475541f * t * rh - 0.00683783f * t * t -
         0.05481717f * rh * rh + 0.00122874f * t * t * rh + 0.00085282f * t * rh * rh - 0.00000199f * t * t * rh * rh;
    if (rh < 13.0f && t >= 80.0f && t <= 112.0f) {
      hi -= (13.0f - rh) * 0.25f * sqrtf((17.0f - fabsf(t - 95.0f)) / 17.0f);
    } else if (rh > 85.0f && t >= 80.0f && t <= 87.0f) {
      hi += (rh - 85.0f) * 0.1f * (87.0f - t) * 0.2f;
    }
  }
  return (hi - 32.0f) / 1.8f;
}

// 按气压估算海拔（m）。seaLevel 是当地当时的海平面气压（hPa），不知道时用标准大气的 1013.25
inline float altitudeM(float hpa, float seaLevel = 1013.25f) {
  if (isnan(hpa) || isnan(seaLevel) || hpa <= 0.0f || seaLevel <= 0.0f) return NAN;
  return 44330.0f * (1.0f - powf(hpa / seaLevel, 0.1903f));
}

// 把所在海拔测到的气压换算成海平面气压（hPa），天气预报和气象站报的都是这个值
inline float seaLevelHpa(float hpa, float altitudeMeters) {
  if (isnan(hpa) || isnan(altitudeMeters) || hpa <= 0.0f || altitudeMeters >= 44330.0f) return NAN;
  return hpa / powf(1.0f - altitudeMeters / 44330.0f, 5.255f);
}

}  // namespace wyvern
