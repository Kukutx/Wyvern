#pragma once
// LCD1602 两行文字的排版（16 列）。LCD 字库只有 ASCII，所以用英文短词。纯逻辑，可在电脑上测试。
//
//   Soil  42%  35-55      第 1 行：当前湿度，右边是开始-目标阈值
//   Pump 2/5        4s    第 2 行：当前阶段和剩余时间

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "controller.h"

namespace plant {

const uint8_t kLcdCols = 16;

struct View {
  float moisture;  // NAN = 没有可信读数
  uint8_t startPct;
  uint8_t targetPct;
  Phase phase;
  uint8_t pulse;
  uint8_t maxPulses;
  uint32_t remainingS;
  uint32_t usedTodayS;
  bool dailyLimit;
  bool altPage;  // 故障时两句提示轮流显示
};

// left 靠左、right 靠右，中间补空格，总长 16；放不下时截断 left
inline void compose(char out[kLcdCols + 1], const char* left, const char* right) {
  const size_t rl = strlen(right) > kLcdCols ? kLcdCols : strlen(right);
  size_t ll = strlen(left);
  if (ll + rl > kLcdCols) ll = kLcdCols - rl;
  memset(out, ' ', kLcdCols);
  memcpy(out, left, ll);
  memcpy(out + kLcdCols - rl, right, rl);
  out[kLcdCols] = '\0';
}

// 剩余时间：两分钟以内按秒，两小时以内按分钟，再长按小时
inline void formatDuration(char* out, size_t cap, uint32_t s) {
  if (s < 120) {
    snprintf(out, cap, "%lus", static_cast<unsigned long>(s));
  } else if (s < 7200) {
    snprintf(out, cap, "%lum", static_cast<unsigned long>((s + 59) / 60));
  } else {
    snprintf(out, cap, "%luh", static_cast<unsigned long>((s + 3599) / 3600));
  }
}

inline void formatLine1(char out[kLcdCols + 1], const View& v) {
  char left[16], right[24];
  if (isnan(v.moisture)) {
    strcpy(left, "Soil  --%");
  } else {
    snprintf(left, sizeof(left), "Soil %3u%%", static_cast<unsigned>(v.moisture + 0.5f));
  }
  snprintf(right, sizeof(right), "%u-%u", static_cast<unsigned>(v.startPct),
           static_cast<unsigned>(v.targetPct));
  compose(out, left, right);
}

inline void formatLine2(char out[kLcdCols + 1], const View& v) {
  char left[24], right[24];
  right[0] = '\0';
  switch (v.phase) {
    case Phase::Watering:
    case Phase::Soaking:
      snprintf(left, sizeof(left), "%s %u/%u", v.phase == Phase::Watering ? "Pump" : "Soak",
               static_cast<unsigned>(v.pulse), static_cast<unsigned>(v.maxPulses));
      formatDuration(right, sizeof(right), v.remainingS);
      break;
    case Phase::Cooldown:
      strcpy(left, "Pause");
      formatDuration(right, sizeof(right), v.remainingS);
      break;
    case Phase::TankEmpty:
      strcpy(left, v.altPage ? "Refill the tank" : "Tank empty!");
      break;
    case Phase::SensorFault:
      strcpy(left, v.altPage ? "Check wiring" : "Sensor error");
      break;
    case Phase::Lockout:
      strcpy(left, v.altPage ? "Hold btn: reset" : "No moisture rise");
      break;
    case Phase::Idle:
    default:
      if (v.dailyLimit) {
        strcpy(left, "Daily limit hit");
      } else {
        strcpy(left, "Idle");
        snprintf(right, sizeof(right), "today %lus", static_cast<unsigned long>(v.usedTodayS));
      }
      break;
  }
  compose(out, left, right);
}

}  // namespace plant
