#pragma once
// 里程计：由左右轮走过的距离推算位置和朝向。纯逻辑，可单测。
// 坐标约定与 AI 网关一致：开机位置为原点，开机时车头朝 +y；heading 为顺时针角度（度）。

#include <math.h>

struct Pose {
  float x = 0;        // cm
  float y = 0;        // cm
  float heading = 0;  // 度，0..360，顺时针
};

namespace odo {

constexpr float kPi = 3.14159265f;

// 每个码盘脉冲对应的轮子行程（mm）
inline float mmPerTick(float wheelDiameterMm, int ticksPerRev) {
  return ticksPerRev > 0 ? kPi * wheelDiameterMm / ticksPerRev : 0;
}

// 走 cm 厘米需要的脉冲数（四舍五入）
inline long ticksForDistance(float cm, float mmPerTickV) {
  return mmPerTickV > 0 ? (long)(fabsf(cm) * 10.0f / mmPerTickV + 0.5f) : 0;
}

// 原地转 deg 度时每个轮子需要的脉冲数：轮子沿半径为轮距一半的圆弧走
inline long ticksForSpin(float deg, float trackMm, float mmPerTickV) {
  if (mmPerTickV <= 0) return 0;
  float arcMm = kPi * trackMm * fabsf(deg) / 360.0f;
  return (long)(arcMm / mmPerTickV + 0.5f);
}

inline float wrap360(float deg) {
  while (deg >= 360.0f) deg -= 360.0f;
  while (deg < 0.0f) deg += 360.0f;
  return deg;
}

// dLeftMm / dRightMm 带符号（前进为正）
inline void integrate(Pose& p, float dLeftMm, float dRightMm, float trackMm) {
  float d = (dLeftMm + dRightMm) / 2.0f / 10.0f;        // cm
  float dTheta = (dLeftMm - dRightMm) / trackMm;         // rad，左轮多走 = 右转 = 顺时针
  float mid = (p.heading * kPi / 180.0f) + dTheta / 2.0f;
  p.x += d * sinf(mid);
  p.y += d * cosf(mid);
  p.heading = wrap360(p.heading + dTheta * 180.0f / kPi);
}

}  // namespace odo
