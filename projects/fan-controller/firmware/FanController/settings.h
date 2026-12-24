#pragma once
// 可在串口里修改并保存的设置：温度曲线和最低占空比。出厂默认值来自 config.h。
// 存储时逐字段编码成字节（带版本号和 CRC），不直接写结构体，内存布局和填充字节不影响存储格式。

#include <stddef.h>
#include <stdint.h>
#include <wyvern_crc.h>  // CRC-16/CCITT-FALSE

#include "fan.h"

namespace settings {

const uint8_t kVersion = 1;
// 版本、最低占空比、点数、每点（温度、占空比）、CRC 两字节
const size_t kSize = 3 + 2 * fan::kMaxPoints + 2;

struct Settings {
  fan::Curve curve;
  uint8_t minDuty;
};

inline bool valid(const Settings& s) { return fan::validCurve(s.curve) && s.minDuty <= fan::kMaxMinDuty; }

inline void encode(const Settings& s, uint8_t out[kSize]) {
  out[0] = kVersion;
  out[1] = s.minDuty;
  out[2] = s.curve.count;
  for (size_t i = 0; i < fan::kMaxPoints; ++i) {
    const bool used = i < s.curve.count;
    out[3 + 2 * i] = used ? static_cast<uint8_t>(s.curve.pts[i].tempC) : 0;
    out[4 + 2 * i] = used ? s.curve.pts[i].duty : 0;
  }
  const uint16_t crc = wyvern::crc16Ccitt(out, kSize - 2);
  out[kSize - 2] = static_cast<uint8_t>(crc & 0xFF);
  out[kSize - 1] = static_cast<uint8_t>(crc >> 8);
}

// 版本、CRC、内容都对才返回 true；否则 out 不动，调用方用出厂默认值。
inline bool decode(const uint8_t* in, size_t n, Settings& out) {
  if (n < kSize || in[0] != kVersion) return false;
  const uint16_t crc = static_cast<uint16_t>(in[kSize - 2] | (in[kSize - 1] << 8));
  if (crc != wyvern::crc16Ccitt(in, kSize - 2)) return false;
  Settings s = {};
  s.minDuty = in[1];
  s.curve.count = in[2];
  if (s.curve.count > fan::kMaxPoints) return false;
  for (size_t i = 0; i < s.curve.count; ++i) {
    s.curve.pts[i].tempC = static_cast<int8_t>(in[3 + 2 * i]);
    s.curve.pts[i].duty = in[4 + 2 * i];
  }
  if (!valid(s)) return false;
  out = s;
  return true;
}

}  // namespace settings
