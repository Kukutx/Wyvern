#pragma once
// 两轮差速里程计：由左右轮走过的距离推算位置和朝向。纯逻辑，可在电脑上单测。
// 坐标约定：起点为原点，起始车头朝 +y；heading 为相对 +y 的顺时针角度（度，0..360）。
// 距离单位：轮子与轮距用 mm（量具常用），位置用 cm。

#include <math.h>

namespace wyvern {

struct Pose {
  float x = 0.0f;        // cm
  float y = 0.0f;        // cm
  float heading = 0.0f;  // 度，0..360，顺时针
};

const float kPi = 3.14159265f;

namespace detail {
// 非负数四舍五入成 long。超过 32 位范围时取上限、NaN 和负数取 0：float 直接转换超范围是未定义行为
inline long roundTicks(float v) {
  if (!(v >= 0.0f)) return 0;
  return v < 2147483520.0f ? static_cast<long>(v + 0.5f) : 2147483520L;
}
}  // namespace detail

// 每个脉冲对应的轮子行程（mm）。ticksPerRev 按实际计数的边沿算：20 槽码盘上下沿都计就是 40。
inline float mmPerTick(float wheelDiameterMm, int ticksPerRev) {
  return ticksPerRev > 0 ? kPi * wheelDiameterMm / static_cast<float>(ticksPerRev) : 0.0f;
}

// 走 cm 厘米需要的脉冲数（四舍五入，不分方向；超出 32 位范围时取上限）
inline long ticksForDistance(float cm, float mmPerTickV) {
  return mmPerTickV > 0.0f ? detail::roundTicks(fabsf(cm) * 10.0f / mmPerTickV) : 0;
}

// 原地转 deg 度时每个轮子需要的脉冲数：轮子沿半径为轮距一半的圆弧走
inline long ticksForSpin(float deg, float trackMm, float mmPerTickV) {
  if (mmPerTickV <= 0.0f) return 0;
  float arcMm = kPi * trackMm * fabsf(deg) / 360.0f;
  return detail::roundTicks(arcMm / mmPerTickV);
}

// 把角度归一到 [0, 360)。用 fmodf，输入再大也不会循环很多次。
inline float wrap360(float deg) {
  if (!(deg == deg)) return 0.0f;  // NaN
  float r = fmodf(deg, 360.0f);
  if (r < 0.0f) r += 360.0f;
  return r >= 360.0f ? 0.0f : r;
}

// 两个角度之差，归一到 (-180, 180]：从 from 转到 to，正数右转
inline float angleDiff(float to, float from) {
  float d = wrap360(to - from);
  return d > 180.0f ? d - 360.0f : d;
}

// dLeftMm / dRightMm 带符号（前进为正）。用中点朝向积分，转弯时误差更小。
inline void integrate(Pose& p, float dLeftMm, float dRightMm, float trackMm) {
  if (trackMm <= 0.0f) return;
  float d = (dLeftMm + dRightMm) / 2.0f / 10.0f;  // cm
  float dTheta = (dLeftMm - dRightMm) / trackMm;  // 弧度；左轮多走 = 右转 = 顺时针
  float mid = p.heading * kPi / 180.0f + dTheta / 2.0f;
  p.x += d * sinf(mid);
  p.y += d * cosf(mid);
  p.heading = wrap360(p.heading + dTheta * 180.0f / kPi);
}

}  // namespace wyvern
