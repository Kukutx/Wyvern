// app.h 的模糊测试（libFuzzer）：任意串口输入都不能让解析越界或出现未定义行为。
// 新加的解析或状态机照这个样子补不变量；按行读取、运行时间等共享库部件由库自己的模糊测试检查。
//
// 运行：python tools/native_fuzz.py projects/lora-link/firmware -k app --time 60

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
  // 和固件一样逐字节拼行，每一行都解析：结果不受大小写和首尾空白影响，节点号在范围内
  wyvern::LineReader<SERIAL_LINE_MAX> lines;
  for (size_t i = 0; i < size; ++i) {
    if (!lines.feed(static_cast<char>(data[i]))) continue;
    const char* line = lines.line();
    CHECK(strlen(line) < SERIAL_LINE_MAX);
    const app::Command c = app::parseCommand(line);
    CHECK(c.cmd <= app::Cmd::Unknown);
    if (c.cmd == app::Cmd::SetId || c.cmd == app::Cmd::Forget) CHECK(c.value >= 1 && c.value <= app::kMaxNodeId);
    std::string upper(line);
    for (char& ch : upper) {
      if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
    }
    const app::Command u = app::parseCommand(upper.c_str());
    CHECK(u.cmd == c.cmd && u.value == c.value);
    const app::Command w = app::parseCommand((std::string(" \t") + line + "\r ").c_str());
    CHECK(w.cmd == c.cmd && w.value == c.value);
  }
  return 0;
}
