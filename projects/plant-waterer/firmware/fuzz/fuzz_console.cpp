// 串口命令和参数设置的模糊测试（libFuzzer）：任意串口输入都不能越界，
// 也不能把参数改成不合法的组合（EEPROM 里存的始终能通过校验）。
//
// 运行：python tools/native_fuzz.py projects/plant-waterer/firmware -k console --time 60

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>

#include <wyvern_text.h>

#include "console.h"
#include "settings.h"

#define CHECK(cond)                                                       \
  do {                                                                    \
    if (!(cond)) {                                                        \
      fprintf(stderr, "%s:%d: 不变量不成立：%s\n", __FILE__, __LINE__, #cond); \
      abort();                                                            \
    }                                                                     \
  } while (0)

namespace {

bool sameCommand(const plant::Command& a, const plant::Command& b) {
  return a.cmd == b.cmd && strcmp(a.key, b.key) == 0 && a.value == b.value;
}

// set 成功后，对应字段就是设定的值
long fieldOf(const plant::Settings& s, const char* key) {
  if (strcmp(key, "start") == 0) return s.startPct;
  if (strcmp(key, "target") == 0) return s.targetPct;
  if (strcmp(key, "pulse") == 0) return s.pulseS;
  if (strcmp(key, "soak") == 0) return s.soakS;
  if (strcmp(key, "pulses") == 0) return s.maxPulses;
  if (strcmp(key, "cooldown") == 0) return s.cooldownMin;
  if (strcmp(key, "daily") == 0) return s.dailyMaxS;
  if (strcmp(key, "dry") == 0) return s.rawDry;
  if (strcmp(key, "wet") == 0) return s.rawWet;
  abort();
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  plant::Settings s = plant::defaults();
  CHECK(plant::valid(s));
  wyvern::LineReader<SERIAL_LINE_MAX> lines;

  for (size_t i = 0; i < size; ++i) {
    if (!lines.feed(static_cast<char>(data[i]))) continue;  // 超长的行不算一行
    const char* line = lines.line();
    CHECK(strlen(line) < SERIAL_LINE_MAX);

    const plant::Command c = plant::parseCommand(line);
    CHECK(c.cmd <= plant::Cmd::Unknown);
    CHECK(memchr(c.key, '\0', sizeof(c.key)) != nullptr);
    if (c.cmd == plant::Cmd::Set) {
      CHECK(c.key[0] != '\0');
      for (const char* k = c.key; *k; ++k) CHECK(!(*k >= 'A' && *k <= 'Z'));
    } else {
      CHECK(c.key[0] == '\0' && c.value == 0);
    }

    // 大小写和首尾空白不影响结果
    std::string upper(line);
    for (char& ch : upper) {
      if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
    }
    CHECK(sameCommand(c, plant::parseCommand(upper.c_str())));
    const std::string padded = std::string("\t ") + line + " \r";
    CHECK(sameCommand(c, plant::parseCommand(padded.c_str())));

    if (c.cmd == plant::Cmd::Defaults) s = plant::defaults();
    if (c.cmd != plant::Cmd::Set) continue;

    const plant::Settings before = s;
    const plant::SetResult r = plant::applySetting(s, c.key, c.value);
    CHECK(plant::valid(s));  // 不管结果如何，参数始终合法
    if (r == plant::SetResult::Ok) {
      CHECK(fieldOf(s, c.key) == c.value);
    } else {
      CHECK(memcmp(&before, &s, sizeof(s)) == 0);  // 失败时原样不动
    }
  }
  return 0;
}
