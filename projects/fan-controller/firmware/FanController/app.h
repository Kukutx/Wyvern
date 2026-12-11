#pragma once
// 串口命令解析、行缓冲、心跳灯和运行时间。纯逻辑，不依赖 Arduino.h，可以在电脑上做单元测试。

#include <stddef.h>
#include <stdint.h>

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

inline char lower(char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; }

inline bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

// 比较 s[0..n) 和 word（大小写不敏感，word 为小写）
inline bool equalsWord(const char* s, size_t n, const char* word) {
  size_t i = 0;
  for (; i < n && word[i] != '\0'; ++i) {
    if (lower(s[i]) != word[i]) return false;
  }
  return i == n && word[i] == '\0';
}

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
  const char* words[kMaxWords] = {};
  size_t lens[kMaxWords] = {};
  size_t count = 0;
  Command r = {Cmd::None, 0, {}};
  const char* p = line;
  while (*p != '\0') {
    while (isSpace(*p)) ++p;
    if (*p == '\0') break;
    if (count == kMaxWords) {
      r.cmd = (count > 0 && equalsWord(words[0], lens[0], "curve")) ? Cmd::BadArgs : Cmd::Unknown;
      return r;
    }
    words[count] = p;
    while (*p != '\0' && !isSpace(*p)) ++p;
    lens[count] = static_cast<size_t>(p - words[count]);
    ++count;
  }
  if (count == 0) return r;

  const char* w = words[0];
  const size_t n = lens[0];
  int v = 0;
  if (equalsWord(w, n, "help") || equalsWord(w, n, "?")) {
    r.cmd = count == 1 ? Cmd::Help : Cmd::BadArgs;
  } else if (equalsWord(w, n, "status")) {
    r.cmd = count == 1 ? Cmd::Status : Cmd::BadArgs;
  } else if (equalsWord(w, n, "save")) {
    r.cmd = count == 1 ? Cmd::Save : Cmd::BadArgs;
  } else if (equalsWord(w, n, "defaults")) {
    r.cmd = count == 1 ? Cmd::Defaults : Cmd::BadArgs;
  } else if (equalsWord(w, n, "curve")) {
    if (count == 1) {
      r.cmd = Cmd::ShowCurve;
    } else {
      r.cmd = Cmd::BadArgs;
      fan::Curve c = {};
      c.count = static_cast<uint8_t>(count - 1);
      for (size_t i = 1; i < count; ++i) {
        if (!parsePoint(words[i], lens[i], c.pts[i - 1])) return r;
      }
      if (!fan::validCurve(c)) return r;
      r.cmd = Cmd::SetCurve;
      r.curve = c;
    }
  } else if (equalsWord(w, n, "fan")) {
    r.cmd = Cmd::BadArgs;
    if (count != 2) return r;
    if (equalsWord(words[1], lens[1], "auto")) {
      r.cmd = Cmd::FanAuto;
    } else if (parseInt(words[1], lens[1], 0, 100, v)) {
      r.cmd = Cmd::FanManual;
      r.value = static_cast<uint8_t>(v);
    }
  } else if (equalsWord(w, n, "minduty")) {
    r.cmd = Cmd::BadArgs;
    if (count == 2 && parseInt(words[1], lens[1], 0, fan::kMaxMinDuty, v)) {
      r.cmd = Cmd::MinDuty;
      r.value = static_cast<uint8_t>(v);
    }
  } else if (equalsWord(w, n, "watch")) {
    r.cmd = Cmd::BadArgs;
    if (count == 2 && equalsWord(words[1], lens[1], "on")) r.cmd = Cmd::WatchOn;
    if (count == 2 && equalsWord(words[1], lens[1], "off")) r.cmd = Cmd::WatchOff;
  } else {
    r.cmd = Cmd::Unknown;
  }
  return r;
}

// 行缓冲：逐字节喂入，遇到 \n 或 \r 时返回 true，此时 line() 是完整的一行。
// 超过 N-1 个字符的行整行丢弃，避免把半截命令当成完整命令执行。
template <size_t N>
class LineBuffer {
  static_assert(N >= 2, "LineBuffer 至少要能放下一个字符和结尾的 \\0");

 public:
  bool feed(char c) {
    if (c == '\n' || c == '\r') {
      if (len_ == 0 && !overflow_) return false;  // 空行，或 \r\n 的第二个字符：保留上一行内容
      const bool complete = !overflow_;
      buf_[len_] = '\0';
      len_ = 0;
      overflow_ = false;
      return complete;
    }
    if (len_ < N - 1) {
      buf_[len_++] = c;
    } else {
      overflow_ = true;
    }
    return false;
  }

  const char* line() const { return buf_; }

 private:
  char buf_[N] = {};
  size_t len_ = 0;
  bool overflow_ = false;
};

// 状态灯：正常时每 period 毫秒短闪一次（心跳）；有故障时快闪。now 回绕后节奏不受影响。
inline bool ledOn(uint32_t now, bool fault, uint32_t period, uint32_t onTime) {
  if (fault) return (now % 200U) < 100U;
  return period > 0 && (now % period) < onTime;
}

// 开机以来的秒数。millis() 约 49.7 天回绕一次，直接除以 1000 会归零；这里按整秒累加，
// 只要每 49 天内至少调用一次 update()（在 loop 里每圈调用）就一直正确。
class Uptime {
 public:
  uint32_t update(uint32_t now) {
    const uint32_t kSecond = 1000;
    const uint32_t d = now - last_;
    if (d >= kSecond) {  // 满 1 秒才做一次除法，余下的毫秒留到下次
      const uint32_t k = d / kSecond;
      seconds_ += k;
      last_ += k * kSecond;
    }
    return seconds_;
  }
  uint32_t seconds() const { return seconds_; }

 private:
  uint32_t last_ = 0;
  uint32_t seconds_ = 0;
};

}  // namespace app
