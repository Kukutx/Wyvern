#pragma once
// 串口命令解析。纯逻辑，可在电脑上测试。按行读取用共享库的 wyvern::LineReader。

#include <ctype.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

namespace plant {

enum class Cmd : uint8_t { None, Help, Status, Water, Stop, Clear, Set, CalDry, CalWet, Defaults, Unknown };

struct Command {
  Cmd cmd;
  char key[10];  // set 的参数名
  long value;    // set 的值
};

inline bool isBlank(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

// 取下一个单词（转小写），返回单词后的位置；单词超长时返回 nullptr
inline const char* nextWord(const char* p, char* out, size_t cap) {
  while (isBlank(*p)) ++p;
  size_t n = 0;
  while (*p && !isBlank(*p)) {
    if (n + 1 >= cap) return nullptr;
    out[n++] = static_cast<char>(tolower(static_cast<unsigned char>(*p++)));
  }
  out[n] = '\0';
  return p;
}

inline Command parseCommand(const char* line) {
  Command c;
  c.cmd = Cmd::Unknown;
  c.key[0] = '\0';
  c.value = 0;

  char w1[10], w2[10], w3[8], w4[2];
  const char* p = nextWord(line, w1, sizeof(w1));
  if (p) p = nextWord(p, w2, sizeof(w2));
  if (p) p = nextWord(p, w3, sizeof(w3));
  if (p) p = nextWord(p, w4, sizeof(w4));
  if (!p || w4[0]) return c;  // 单词太长或多余参数

  const bool one = w1[0] && !w2[0];
  if (!w1[0]) {
    c.cmd = Cmd::None;
  } else if (one && (strcmp(w1, "help") == 0 || strcmp(w1, "?") == 0)) {
    c.cmd = Cmd::Help;
  } else if (one && strcmp(w1, "status") == 0) {
    c.cmd = Cmd::Status;
  } else if (one && strcmp(w1, "water") == 0) {
    c.cmd = Cmd::Water;
  } else if (one && strcmp(w1, "stop") == 0) {
    c.cmd = Cmd::Stop;
  } else if (one && strcmp(w1, "clear") == 0) {
    c.cmd = Cmd::Clear;
  } else if (one && strcmp(w1, "defaults") == 0) {
    c.cmd = Cmd::Defaults;
  } else if (strcmp(w1, "cal") == 0 && w2[0] && !w3[0]) {
    if (strcmp(w2, "dry") == 0) c.cmd = Cmd::CalDry;
    if (strcmp(w2, "wet") == 0) c.cmd = Cmd::CalWet;
  } else if (strcmp(w1, "set") == 0 && w2[0] && w3[0]) {
    char* end = nullptr;
    const long v = strtol(w3, &end, 10);
    if (end != w3 && *end == '\0') {
      c.cmd = Cmd::Set;
      strcpy(c.key, w2);
      c.value = v;
    }
  }
  return c;
}

}  // namespace plant
