#pragma once
// 纯逻辑：不依赖 Arduino.h，可以在电脑上做单元测试（pio test -e native）。
// 和硬件打交道的代码放在 .ino 里，能抽出来的判断、计算、解析都放到这类头文件。
// 按行读串口、拆词用共享库 libraries/Wyvern 里的。

#include <stddef.h>
#include <stdint.h>
#include <wyvern_text.h>

namespace app {

enum class Cmd : uint8_t { None, Help, Status, Send, Sleep, Unknown };

// 把一行串口输入解析成命令：大小写不敏感，多余空白忽略。空行返回 None。
inline Cmd parseCommand(const char* line) {
  wyvern::Word w[1];
  const size_t count = wyvern::splitWords(line, w, 1);  // 命令都不带参数，多于 1 个词时返回 2
  if (count == 0) return Cmd::None;
  if (count == 1 && (w[0].is("help") || w[0].is("?"))) return Cmd::Help;
  if (count == 1 && w[0].is("status")) return Cmd::Status;
  if (count == 1 && w[0].is("send")) return Cmd::Send;
  if (count == 1 && w[0].is("sleep")) return Cmd::Sleep;
  return Cmd::Unknown;
}

}  // namespace app
