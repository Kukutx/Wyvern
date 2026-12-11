#pragma once
// 纯逻辑：不依赖 Arduino.h，可以在电脑上做单元测试（pio test -e native）。
// 和硬件打交道的代码放在 .ino 里，能抽出来的判断、计算、解析都放到这类头文件。

#include <stddef.h>
#include <stdint.h>

namespace app {

enum class Cmd : uint8_t {
  None,
  Help,
  Status,
  LedOn,
  LedOff,
  LedAuto,
  ModeAuto,
  ModeOn,
  ModeOff,
  WatchOn,
  WatchOff,
  Unknown
};

enum class LedMode : uint8_t { Auto, On, Off };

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

// 把一行串口输入解析成命令：大小写不敏感，多余空白忽略。空行返回 None。
inline Cmd parseCommand(const char* line) {
  const char* words[3] = {nullptr, nullptr, nullptr};
  size_t lens[3] = {0, 0, 0};
  size_t count = 0;
  const char* p = line;
  while (*p != '\0') {
    while (isSpace(*p)) ++p;
    if (*p == '\0') break;
    if (count == 3) return Cmd::Unknown;  // 参数太多
    words[count] = p;
    while (*p != '\0' && !isSpace(*p)) ++p;
    lens[count] = static_cast<size_t>(p - words[count]);
    ++count;
  }
  if (count == 0) return Cmd::None;
  if (count == 1 && (equalsWord(words[0], lens[0], "help") || equalsWord(words[0], lens[0], "?"))) return Cmd::Help;
  if (count == 1 && equalsWord(words[0], lens[0], "status")) return Cmd::Status;
  if (count == 2 && equalsWord(words[0], lens[0], "led")) {
    if (equalsWord(words[1], lens[1], "on")) return Cmd::LedOn;
    if (equalsWord(words[1], lens[1], "off")) return Cmd::LedOff;
    if (equalsWord(words[1], lens[1], "auto")) return Cmd::LedAuto;
  }
  if (count == 2 && equalsWord(words[0], lens[0], "mode")) {
    if (equalsWord(words[1], lens[1], "auto")) return Cmd::ModeAuto;
    if (equalsWord(words[1], lens[1], "on")) return Cmd::ModeOn;
    if (equalsWord(words[1], lens[1], "off")) return Cmd::ModeOff;
  }
  if (count == 2 && equalsWord(words[0], lens[0], "watch")) {
    if (equalsWord(words[1], lens[1], "on")) return Cmd::WatchOn;
    if (equalsWord(words[1], lens[1], "off")) return Cmd::WatchOff;
  }
  return Cmd::Unknown;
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

// 心跳灯在 now 时刻应亮还是灭。now 溢出回绕（约 49.7 天）后节奏不受影响。
inline bool heartbeatOn(uint32_t now, uint32_t period, uint32_t onTime) {
  return period > 0 && (now % period) < onTime;
}

inline bool ledLevel(LedMode mode, uint32_t now, uint32_t period, uint32_t onTime) {
  switch (mode) {
    case LedMode::On:
      return true;
    case LedMode::Off:
      return false;
    case LedMode::Auto:
    default:
      return heartbeatOn(now, period, onTime);
  }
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
