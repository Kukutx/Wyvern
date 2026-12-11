#pragma once
// 串口命令行：一行一条命令，按空格拆成参数，查表调用处理函数。不依赖 Arduino，不分配堆内存。
// 和 wyvern_text.h 的 LineReader 配合：
//
//   void cmdLed(int argc, char** argv) { ... }      // argv[0] 是命令名本身
//   const wyvern::Command kCommands[] = {
//     {"led", "led <0|1>  开关板载 LED", cmdLed},
//     {"speed", "speed <0..100>  设置速度", cmdSpeed},
//   };
//   wyvern::CommandLine commands(kCommands, sizeof(kCommands) / sizeof(kCommands[0]));  // 别叫 cli：AVR 上是宏
//   wyvern::LineReader<64> reader;
//
//   void loop() {
//     if (reader.poll(Serial) && commands.dispatch(reader.line()) == wyvern::CommandLine::Unknown) {
//       commands.printHelp(Serial);   // dispatch 就地拆分这一行；LineReader 下次读入前不再用它
//     }
//   }
//
// 参数解析用 parseLongArg / parseFloatArg：格式不对、超出范围、带多余字符都返回 false，不做猜测式修正。

#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "wyvern_text.h"

namespace wyvern {

struct Command {
  const char* name;
  const char* help;  // 一行用法说明，printHelp 原样打印
  void (*fn)(int argc, char** argv);
};

class CommandLine {
 public:
  static const uint8_t kMaxArgs = 8;
  enum Result : uint8_t { Ok, Empty, Unknown, TooManyArgs };

  CommandLine(const Command* table, uint8_t count) : table_(table), count_(count) {}

  // 就地拆分 line（把分隔的空格改成 '\0'），找到命令就调用。命令名区分大小写
  Result dispatch(char* line) {
    char* argv[kMaxArgs];
    int argc = 0;
    char* p = line;
    while (p != nullptr && *p != '\0') {
      while (*p == ' ' || *p == '\t') *p++ = '\0';
      if (*p == '\0') break;
      if (argc == kMaxArgs) return TooManyArgs;
      argv[argc++] = p;
      while (*p != '\0' && *p != ' ' && *p != '\t') p++;
    }
    if (argc == 0) return Empty;
    const Command* c = find(argv[0]);
    if (c == nullptr) return Unknown;
    c->fn(argc, argv);
    return Ok;
  }

  const Command* find(const char* name) const {
    for (uint8_t i = 0; i < count_; i++) {
      if (strcmp(table_[i].name, name) == 0) return &table_[i];
    }
    return nullptr;
  }

  // 每条命令打印一行 help；Out 只要有 print(const char*)
  template <class Out>
  void printHelp(Out& out) const {
    for (uint8_t i = 0; i < count_; i++) {
      out.print(table_[i].help ? table_[i].help : table_[i].name);
      out.print("\r\n");
    }
  }

 private:
  const Command* table_;
  uint8_t count_;
};

// 严格解析十进制整数：可带正负号，整串都必须是数字（不接受空白），且在 [lo, hi] 内
inline bool parseLongArg(const char* s, long lo, long hi, long* out) {
  if (s == nullptr || out == nullptr || !detail::isDecimalNumber(s, false)) return false;
  errno = 0;
  long v = strtol(s, nullptr, 10);
  if (errno == ERANGE || v < lo || v > hi) return false;
  *out = v;
  return true;
}

// 严格解析小数（如 "1.5"、"-0.25"、"3"、"1e3"），在 [lo, hi] 内。不接受空白、十六进制、inf、nan，
// 超出 float 表示范围（如 "1e999"）也算失败
inline bool parseFloatArg(const char* s, float lo, float hi, float* out) {
  if (s == nullptr || out == nullptr || !detail::isDecimalNumber(s, true)) return false;
  double v = strtod(s, nullptr);
  float f = static_cast<float>(v);
  if (f - f != 0.0f) return false;  // 溢出成 inf
  // 按 double 比较："100.0000001" 转成 float 会舍入成 100，不能因此混进 [lo, 100]
  if (!(v >= static_cast<double>(lo)) || !(v <= static_cast<double>(hi))) return false;
  *out = f;
  return true;
}

}  // namespace wyvern
