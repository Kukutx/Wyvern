#pragma once
// 运行参数：出厂默认值来自 config.h，可在串口里修改，存进 EEPROM（带版本号和 CRC，
// 读出来对不上就恢复默认值）。纯逻辑，可在电脑上测试。

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "config.h"
#include "soil.h"

namespace plant {

const uint8_t kSettingsVersion = 1;

// 字段按 2 字节对齐排好，AVR 和电脑上的内存布局一致，CRC 不受填充字节影响
struct Settings {
  uint16_t soakS;        // 每次开泵后等待渗透的秒数
  uint16_t cooldownMin;  // 一轮结束后的最短间隔（分钟）
  uint16_t dailyMaxS;    // 每 24 小时自动浇水累计开泵上限（秒）
  int16_t rawDry;        // 校准：干燥读数
  int16_t rawWet;        // 校准：湿润读数
  uint8_t version;
  uint8_t startPct;      // 低于它开始浇水
  uint8_t targetPct;     // 浇到它为止
  uint8_t pulseS;        // 每次开泵秒数
  uint8_t maxPulses;     // 一轮最多开泵次数
  uint8_t reserved;
  uint16_t crc;
};

static_assert(sizeof(Settings) == 18, "Settings 布局变了，记得提高 kSettingsVersion");

// CRC-16/CCITT-FALSE
inline uint16_t crc16(const uint8_t* data, size_t n) {
  uint16_t crc = 0xFFFF;
  for (size_t i = 0; i < n; ++i) {
    crc = static_cast<uint16_t>(crc ^ (data[i] << 8));
    for (int b = 0; b < 8; ++b) {
      crc = (crc & 0x8000) ? static_cast<uint16_t>((crc << 1) ^ 0x1021) : static_cast<uint16_t>(crc << 1);
    }
  }
  return crc;
}

inline uint16_t settingsCrc(const Settings& s) {
  return crc16(reinterpret_cast<const uint8_t*>(&s), offsetof(Settings, crc));
}

inline void seal(Settings& s) {
  s.version = kSettingsVersion;
  s.reserved = 0;
  s.crc = settingsCrc(s);
}

inline Calibration calibrationOf(const Settings& s) {
  Calibration c;
  c.dry = s.rawDry;
  c.wet = s.rawWet;
  return c;
}

// 各字段的取值范围；串口 set 命令和 EEPROM 校验共用
inline bool inRange(const Settings& s) {
  return s.startPct >= 1 && s.startPct <= 95 && s.targetPct > s.startPct && s.targetPct <= 100 &&
         s.pulseS >= 1 && s.pulseS <= 60 && s.soakS >= 5 && s.soakS <= 3600 && s.maxPulses >= 1 &&
         s.maxPulses <= 20 && s.cooldownMin <= 1440 && s.dailyMaxS >= s.pulseS &&
         s.dailyMaxS <= 3600 && calibrationValid(calibrationOf(s));
}

inline bool valid(const Settings& s) {
  return s.version == kSettingsVersion && s.crc == settingsCrc(s) && inRange(s);
}

inline Settings defaults() {
  Settings s;
  memset(&s, 0, sizeof(s));
  s.startPct = DEFAULT_START_PCT;
  s.targetPct = DEFAULT_TARGET_PCT;
  s.pulseS = DEFAULT_PULSE_S;
  s.soakS = DEFAULT_SOAK_S;
  s.maxPulses = DEFAULT_MAX_PULSES;
  s.cooldownMin = DEFAULT_COOLDOWN_MIN;
  s.dailyMaxS = DEFAULT_DAILY_MAX_S;
  s.rawDry = DEFAULT_RAW_DRY;
  s.rawWet = DEFAULT_RAW_WET;
  seal(s);
  return s;
}

enum class SetResult : uint8_t { Ok, UnknownKey, OutOfRange };

// 改一个参数（名字与 status 输出的字段一致）。改完整体不合理（如 start ≥ target）时不生效。
inline SetResult applySetting(Settings& s, const char* key, long value) {
  Settings next = s;
  if (value < -32768 || value > 65535) return SetResult::OutOfRange;
  if (strcmp(key, "start") == 0) {
    if (value < 0 || value > 255) return SetResult::OutOfRange;
    next.startPct = static_cast<uint8_t>(value);
  } else if (strcmp(key, "target") == 0) {
    if (value < 0 || value > 255) return SetResult::OutOfRange;
    next.targetPct = static_cast<uint8_t>(value);
  } else if (strcmp(key, "pulse") == 0) {
    if (value < 0 || value > 255) return SetResult::OutOfRange;
    next.pulseS = static_cast<uint8_t>(value);
  } else if (strcmp(key, "soak") == 0) {
    if (value < 0) return SetResult::OutOfRange;
    next.soakS = static_cast<uint16_t>(value);
  } else if (strcmp(key, "pulses") == 0) {
    if (value < 0 || value > 255) return SetResult::OutOfRange;
    next.maxPulses = static_cast<uint8_t>(value);
  } else if (strcmp(key, "cooldown") == 0) {
    if (value < 0) return SetResult::OutOfRange;
    next.cooldownMin = static_cast<uint16_t>(value);
  } else if (strcmp(key, "daily") == 0) {
    if (value < 0) return SetResult::OutOfRange;
    next.dailyMaxS = static_cast<uint16_t>(value);
  } else if (strcmp(key, "dry") == 0) {
    if (value > 32767) return SetResult::OutOfRange;
    next.rawDry = static_cast<int16_t>(value);
  } else if (strcmp(key, "wet") == 0) {
    if (value > 32767) return SetResult::OutOfRange;
    next.rawWet = static_cast<int16_t>(value);
  } else {
    return SetResult::UnknownKey;
  }
  if (!inRange(next)) return SetResult::OutOfRange;
  seal(next);
  s = next;
  return SetResult::Ok;
}

}  // namespace plant
