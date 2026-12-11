#pragma once
// 串口命令解析和心跳灯。纯逻辑，不依赖 Arduino.h，可以在电脑上做单元测试。
// 按行读串口、拆词、开机秒数用共享库 libraries/Wyvern 里的。

#include <stddef.h>
#include <stdint.h>
#include <wyvern_text.h>

#include "fan.h"

namespace app {

enum class Cmd : uint8_t {
  None,
  Help,
  Status,
  ShowCurve,  // curve
  SetCurve,   // curve 25:20 35:40 45:70 55:100
  FanAuto,    // fan auto
  FanManual,  // fan 0..100
  MinDuty,    // minduty 0..60
  Save,
  Defaults,
  WatchOn,
  WatchOff,
  BadArgs,  // 命令认识，参数不对
  Unknown,
};

struct Command {
  Cmd cmd;
  uint8_t value;    // FanManual、MinDuty 的数值
  fan::Curve curve;  // SetCurve 的曲线，已经过 validCurve 检查
};

// s[0..n) 解析成 lo..hi 之间的整数：可带一个负号，最多 4 位数字，不接受其他字符
inline bool parseInt(const char* s, size_t n, int lo, int hi, int& out) {
  size_t i = 0;
  bool neg = false;
  if (n > 0 && s[0] == '-') {
    neg = true;
    i = 1;
  }
  if (i == n || n - i > 4) return false;
  int v = 0;
  for (; i < n; ++i) {
    if (s[i] < '0' || s[i] > '9') return false;
    v = v * 10 + (s[i] - '0');
  }
  if (neg) v = -v;
  if (v < lo || v > hi) return false;
  out = v;
  return true;
}

// "温度:占空比"，如 "45:70"
inline bool parsePoint(const char* s, size_t n, fan::Point& out) {
  size_t colon = 0;
  while (colon < n && s[colon] != ':') ++colon;
  if (colon == n) return false;
  int t = 0;
  int d = 0;
  if (!parseInt(s, colon, fan::kMinCurveC, fan::kMaxCurveC, t)) return false;
  if (!parseInt(s + colon + 1, n - colon - 1, 0, 100, d)) return false;
  out.tempC = static_cast<int8_t>(t);
  out.duty = static_cast<uint8_t>(d);
  return true;
}

// 把一行串口输入解析成命令：大小写不敏感，多余空白忽略。空行返回 None。
inline Command parseCommand(const char* line) {
  const size_t kMaxWords = 1 + fan::kMaxPoints;
  wyvern::Word w[kMaxWords];
  const size_t count = wyvern::splitWords(line, w, kMaxWords);
  Command r = {Cmd::None, 0, {}};
  if (count > kMaxWords) {  // 词太多：curve 报参数不对，其他报未知命令
    r.cmd = w[0].is("curve") ? Cmd::BadArgs : Cmd::Unknown;
    return r;
  }
  if (count == 0) return r;

  int v = 0;
  if (w[0].is("help") || w[0].is("?")) {
    r.cmd = count == 1 ? Cmd::Help : Cmd::BadArgs;
  } else if (w[0].is("status")) {
    r.cmd = count == 1 ? Cmd::Status : Cmd::BadArgs;
  } else if (w[0].is("save")) {
    r.cmd = count == 1 ? Cmd::Save : Cmd::BadArgs;
  } else if (w[0].is("defaults")) {
    r.cmd = count == 1 ? Cmd::Defaults : Cmd::BadArgs;
  } else if (w[0].is("curve")) {
    if (count == 1) {
      r.cmd = Cmd::ShowCurve;
    } else {
      r.cmd = Cmd::BadArgs;
      fan::Curve c = {};
      c.count = static_cast<uint8_t>(count - 1);
      for (size_t i = 1; i < count; ++i) {
        if (!parsePoint(w[i].p, w[i].n, c.pts[i - 1])) return r;
      }
      if (!fan::validCurve(c)) return r;
      r.cmd = Cmd::SetCurve;
      r.curve = c;
    }
  } else if (w[0].is("fan")) {
    r.cmd = Cmd::BadArgs;
    if (count != 2) return r;
    if (w[1].is("auto")) {
      r.cmd = Cmd::FanAuto;
    } else if (parseInt(w[1].p, w[1].n, 0, 100, v)) {
      r.cmd = Cmd::FanManual;
      r.value = static_cast<uint8_t>(v);
    }
  } else if (w[0].is("minduty")) {
    r.cmd = Cmd::BadArgs;
    if (count == 2 && parseInt(w[1].p, w[1].n, 0, fan::kMaxMinDuty, v)) {
      r.cmd = Cmd::MinDuty;
      r.value = static_cast<uint8_t>(v);
    }
  } else if (w[0].is("watch")) {
    r.cmd = Cmd::BadArgs;
    if (count == 2 && w[1].is("on")) r.cmd = Cmd::WatchOn;
    if (count == 2 && w[1].is("off")) r.cmd = Cmd::WatchOff;
  } else {
    r.cmd = Cmd::Unknown;
  }
  return r;
}

// 状态灯：正常时每 period 毫秒短闪一次（心跳）；有故障时快闪。now 回绕后节奏不受影响。
inline bool ledOn(uint32_t now, bool fault, uint32_t period, uint32_t onTime) {
  if (fault) return (now % 200U) < 100U;
  return period > 0 && (now % period) < onTime;
}

}  // namespace app
