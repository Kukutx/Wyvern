#pragma once
// 信标的纯逻辑：电池电量估算、要不要发送、深度睡眠之间保留的状态。不依赖 Arduino，可在电脑上测试。

#include <math.h>
#include <stddef.h>
#include <stdint.h>

#include <type_traits>

#include "bthome.h"

namespace beacon {

using bthome::Reading;

// 单节锂电池（3.7V 标称）静置电压对应的大致电量。小电流放电时误差约 10%，
// 低于 20% 后电压掉得很快，到 0% 时就该充电了。
inline uint8_t liionPercent(uint16_t mv) {
  struct Point {
    uint16_t mv;
    uint8_t pct;
  };
  static const Point kCurve[] = {
      {3270, 0},  {3610, 5},  {3690, 10}, {3710, 15}, {3730, 20}, {3750, 25}, {3770, 30},
      {3790, 35}, {3800, 40}, {3820, 45}, {3840, 50}, {3850, 55}, {3870, 60}, {3910, 65},
      {3950, 70}, {3980, 75}, {4020, 80}, {4080, 85}, {4110, 90}, {4150, 95}, {4200, 100},
  };
  const size_t n = sizeof(kCurve) / sizeof(kCurve[0]);
  if (mv <= kCurve[0].mv) return 0;
  if (mv >= kCurve[n - 1].mv) return 100;
  for (size_t i = 1; i < n; ++i) {
    if (mv <= kCurve[i].mv) {  // 两点之间线性插值
      const Point a = kCurve[i - 1];
      const Point b = kCurve[i];
      const uint32_t num = static_cast<uint32_t>(mv - a.mv) * static_cast<uint32_t>(b.pct - a.pct);
      return static_cast<uint8_t>(a.pct + (num + (b.mv - a.mv) / 2U) / (b.mv - a.mv));
    }
  }
  return 100;
}

// 分压电阻：电池 → R1 → ADC 引脚 → R2 → GND。adcMv 是引脚上的电压（毫伏）。
inline uint16_t batteryMv(uint32_t adcMv, uint32_t r1, uint32_t r2) {
  if (r2 == 0) return 0;
  const uint32_t mv = (adcMv * (r1 + r2) + r2 / 2U) / r2;
  return mv > 0xFFFFU ? 0xFFFFU : static_cast<uint16_t>(mv);
}

// 什么时候发：和上次发出的读数比，变化超过阈值才发；变化再小，每隔 heartbeatWakes 次唤醒也发一次，
// 让接收端知道设备还在（Home Assistant 长时间收不到会把传感器标为不可用）。
struct Policy {
  float minDeltaC = 0.2f;
  float minDeltaPct = 2.0f;
  uint8_t minDeltaBattery = 3;
  uint16_t heartbeatWakes = 10;
};

inline bool changed(float a, float b, float threshold) {
  if (isnan(a) != isnan(b)) return true;  // 传感器坏了或恢复了
  if (isnan(a)) return false;
  return fabsf(a - b) >= threshold;
}

inline bool shouldSend(const Reading& last, bool haveLast, const Reading& cur, uint16_t wakesSinceSend,
                       const Policy& p) {
  if (!haveLast) return true;
  if (static_cast<uint32_t>(wakesSinceSend) + 1U >= p.heartbeatWakes) return true;
  if (changed(last.temperatureC, cur.temperatureC, p.minDeltaC)) return true;
  if (changed(last.humidityPct, cur.humidityPct, p.minDeltaPct)) return true;
  if ((last.batteryMv == 0) != (cur.batteryMv == 0)) return true;
  const int d = static_cast<int>(last.batteryPct) - static_cast<int>(cur.batteryPct);
  return d >= p.minDeltaBattery || -d >= p.minDeltaBattery;
}

// 深度睡眠时保留在 RTC 内存里的状态。断电或按复位键后内容无效，用 magic 判断。
// 必须是没有构造函数的普通结构体：带默认值的成员会让它在每次唤醒时被重新初始化。
struct Memory {
  uint32_t magic;
  uint32_t wakes;        // 唤醒次数（含第一次上电）
  uint32_t sends;        // 发送次数
  uint32_t sensorFails;  // 读传感器失败的次数
  uint16_t wakesSinceSend;
  uint8_t packetId;
  bool haveLast;
  float lastT;           // 上次发出的读数
  float lastH;
  uint16_t lastMv;
  uint8_t lastPct;
};

inline Reading lastSent(const Memory& m) {
  Reading r;
  r.temperatureC = m.lastT;
  r.humidityPct = m.lastH;
  r.batteryMv = m.lastMv;
  r.batteryPct = m.lastPct;
  return r;
}

static_assert(std::is_trivial<Memory>::value, "Memory 要放进 RTC 内存，不能有构造函数");

const uint32_t kMagic = 0x57594231UL;  // "WYB1"

inline bool valid(const Memory& m) { return m.magic == kMagic; }

inline void reset(Memory& m) {
  m.magic = kMagic;
  m.wakes = 0;
  m.sends = 0;
  m.sensorFails = 0;
  m.wakesSinceSend = 0;
  m.packetId = 0;
  m.haveLast = false;
  m.lastT = NAN;
  m.lastH = NAN;
  m.lastMv = 0;
  m.lastPct = 0;
}

// 一次唤醒：决定发不发，并更新状态。发送时包编号加一（接收端靠它去重，0–255 循环）。
inline bool onWake(Memory& m, const Reading& cur, const Policy& p, bool force) {
  ++m.wakes;
  if (isnan(cur.temperatureC) && isnan(cur.humidityPct)) ++m.sensorFails;
  const bool send = force || shouldSend(lastSent(m), m.haveLast, cur, m.wakesSinceSend, p);
  if (send) {
    m.packetId = static_cast<uint8_t>(m.packetId + 1U);
    m.lastT = cur.temperatureC;
    m.lastH = cur.humidityPct;
    m.lastMv = cur.batteryMv;
    m.lastPct = cur.batteryPct;
    m.haveLast = true;
    m.wakesSinceSend = 0;
    ++m.sends;
  } else if (m.wakesSinceSend < 0xFFFF) {
    ++m.wakesSinceSend;
  }
  return send;
}

}  // namespace beacon
