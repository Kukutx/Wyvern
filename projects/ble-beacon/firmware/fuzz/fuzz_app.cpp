// app.h 的模糊测试（libFuzzer）：任意串口输入都不能让解析越界或出现未定义行为，
// 解析结果不受大小写和首尾空白影响。
//
// 运行：python tools/native_fuzz.py projects/ble-beacon/firmware -k app --time 60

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

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  // 1. 和固件一样逐字节拼行，每一行都解析：结果不受大小写和首尾空白影响
  wyvern::LineReader<SERIAL_LINE_MAX> lines;
  for (size_t i = 0; i < size; ++i) {
    if (!lines.feed(static_cast<char>(data[i]))) continue;
    const char* line = lines.line();
    CHECK(strlen(line) < SERIAL_LINE_MAX);
    const app::Cmd c = app::parseCommand(line);
    CHECK(c <= app::Cmd::Unknown);
    std::string upper(line);
    for (char& ch : upper) {
      if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
    }
    CHECK(app::parseCommand(upper.c_str()) == c);
    CHECK(app::parseCommand((std::string(" \t") + line + "\r ").c_str()) == c);
  }

  return 0;
}
