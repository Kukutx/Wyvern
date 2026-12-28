// app.h 的模糊测试（libFuzzer）：任意串口输入都不能让解析越界或出现未定义行为；
// 解析结果不受大小写和首尾空白影响；解析出的曲线和数值一定在允许范围内。
//
// 运行：python tools/native_fuzz.py projects/fan-controller/firmware -k app --time 60

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>

#include <wyvern_text.h>

#include "app.h"
#include "config.h"

#define CHECK(cond)                                                       \
  do {                                                                    \
    if (!(cond)) {                                                        \
      fprintf(stderr, "%s:%d: 不变量不成立：%s\n", __FILE__, __LINE__, #cond); \
      abort();                                                            \
    }                                                                     \
  } while (0)

static bool sameCommand(const app::Command& a, const app::Command& b) {
  if (a.cmd != b.cmd || a.value != b.value || a.curve.count != b.curve.count) return false;
  for (size_t i = 0; i < a.curve.count && i < fan::kMaxPoints; ++i) {
    if (a.curve.pts[i].tempC != b.curve.pts[i].tempC || a.curve.pts[i].duty != b.curve.pts[i].duty) return false;
  }
  return true;
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  wyvern::LineReader<SERIAL_LINE_MAX> lines;
  for (size_t i = 0; i < size; ++i) {
    if (!lines.feed(static_cast<char>(data[i]))) continue;
    const char* line = lines.line();
    CHECK(strlen(line) < SERIAL_LINE_MAX);
    const app::Command c = app::parseCommand(line);
    CHECK(c.cmd <= app::Cmd::Unknown);
    if (c.cmd == app::Cmd::SetCurve) CHECK(fan::validCurve(c.curve));
    if (c.cmd == app::Cmd::FanManual) CHECK(c.value <= 100);
    if (c.cmd == app::Cmd::MinDuty) CHECK(c.value <= fan::kMaxMinDuty);

    std::string upper(line);
    for (char& ch : upper) {
      if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
    }
    CHECK(sameCommand(app::parseCommand(upper.c_str()), c));
    CHECK(sameCommand(app::parseCommand((std::string(" \t") + line + "\r ").c_str()), c));
  }
  return 0;
}
