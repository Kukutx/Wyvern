#pragma once
// 纯逻辑：不依赖 Arduino.h，可以在电脑上做单元测试（pio test -e native）。
// 和硬件打交道的代码放在 .ino 里，能抽出来的判断、计算、解析都放到这类头文件。
// 按行读串口、拆词、开机秒数用共享库 libraries/Wyvern 里的。

#include <stddef.h>
#include <stdint.h>
#include <wyvern_text.h>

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

// 把一行串口输入解析成命令：大小写不敏感，多余空白忽略。空行返回 None。
inline Cmd parseCommand(const char* line) {
  wyvern::Word w[2];
  const size_t count = wyvern::splitWords(line, w, 2);  // 参数太多时返回 3，下面都不匹配
  if (count == 0) return Cmd::None;
  if (count == 1 && (w[0].is("help") || w[0].is("?"))) return Cmd::Help;
  if (count == 1 && w[0].is("status")) return Cmd::Status;
  if (count == 2 && w[0].is("led")) {
    if (w[1].is("on")) return Cmd::LedOn;
    if (w[1].is("off")) return Cmd::LedOff;
    if (w[1].is("auto")) return Cmd::LedAuto;
  }
  if (count == 2 && w[0].is("mode")) {
    if (w[1].is("auto")) return Cmd::ModeAuto;
    if (w[1].is("on")) return Cmd::ModeOn;
    if (w[1].is("off")) return Cmd::ModeOff;
  }
  if (count == 2 && w[0].is("watch")) {
    if (w[1].is("on")) return Cmd::WatchOn;
    if (w[1].is("off")) return Cmd::WatchOff;
  }
  return Cmd::Unknown;
}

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

}  // namespace app
