// 串口命令、JSON 字符串转义、定点数格式化和节点 ID 的模糊测试（libFuzzer）。
// 任意字节都不能让这些函数越界或出现未定义行为，并且要满足下面列出的不变量。
//
// 运行：python tools/native_fuzz.py projects/env-node/firmware -k serial --time 60

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>

#include "node_logic.h"
#include "text_out.h"

#define CHECK(cond)                                                       \
  do {                                                                    \
    if (!(cond)) {                                                        \
      fprintf(stderr, "%s:%d: 不变量不成立：%s\n", __FILE__, __LINE__, #cond); \
      abort();                                                            \
    }                                                                     \
  } while (0)

namespace {

bool sameCommand(const env::Command& a, const env::Command& b) { return a.cmd == b.cmd && a.arg == b.arg; }

// 解析结果不受大小写和首尾空白影响；只有 history 带参数
void checkCommand(const char* line) {
  const env::Command c = env::parseCommand(line);
  CHECK(c.cmd <= env::Cmd::Unknown);
  if (c.cmd == env::Cmd::History) {
    CHECK(c.arg >= -1);
  } else {
    CHECK(c.arg == -1);
  }

  std::string upper(line);
  for (char& ch : upper) {
    if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
  }
  CHECK(sameCommand(c, env::parseCommand(upper.c_str())));

  const std::string padded = std::string(" \t") + line + "\r ";
  CHECK(sameCommand(c, env::parseCommand(padded.c_str())));
}

int hexValue(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}

// str() 的输出是合法的 JSON 字符串，解码后和原文逐字节相同
void checkJsonString(const char* text) {
  char buf[1024];
  env::BufferSink sink(buf, sizeof(buf));
  {
    env::TextOut<env::BufferSink> o(sink);
    o.str(text);
  }
  CHECK(!sink.overflow);  // 输入不超过 64 字节，转义后最多 6 倍加引号
  CHECK(strlen(buf) == sink.len);
  CHECK(sink.len >= 2 && buf[0] == '"' && buf[sink.len - 1] == '"');

  std::string decoded;
  for (size_t i = 1; i + 1 < sink.len; ++i) {
    const unsigned char c = static_cast<unsigned char>(buf[i]);
    CHECK(c >= 0x20);  // 控制字符必须转义
    CHECK(c != '"');   // 引号必须转义
    if (c != '\\') {
      decoded += static_cast<char>(c);
      continue;
    }
    CHECK(i + 2 < sink.len);
    const char e = buf[++i];
    if (e == '"' || e == '\\') {
      decoded += e;
    } else {
      CHECK(e == 'u' && i + 4 < sink.len - 1);
      CHECK(buf[i + 1] == '0' && buf[i + 2] == '0');
      const int hi = hexValue(buf[i + 3]);
      const int lo = hexValue(buf[i + 4]);
      CHECK(hi >= 0 && lo >= 0);
      decoded += static_cast<char>(hi * 16 + lo);
      i += 4;
    }
  }
  CHECK(decoded == text);
}

// formatFixed：形如 -?\d+(\.\d{decimals})?，数值误差不超过最后一位的一半；超出 ±1e12 输出 0
void checkFixed(float x, uint8_t decimalsIn) {
  char out[24];
  memset(out, 'x', sizeof(out));
  const size_t n = env::formatFixed(out, x, decimalsIn);
  const uint8_t decimals = decimalsIn > 4 ? 4 : decimalsIn;
  CHECK(n < sizeof(out) && out[n] == '\0' && strlen(out) == n);

  size_t i = out[0] == '-' ? 1 : 0;
  const size_t intStart = i;
  while (i < n && out[i] >= '0' && out[i] <= '9') ++i;
  CHECK(i > intStart);
  if (decimals > 0) {
    CHECK(out[i] == '.');
    for (uint8_t k = 1; k <= decimals; ++k) CHECK(out[i + k] >= '0' && out[i + k] <= '9');
    i += 1 + decimals;
  }
  CHECK(i == n);

  const double parsed = strtod(out, nullptr);
  if (out[0] == '-') CHECK(parsed != 0.0);  // 不输出 "-0.0"
  const double v = x;
  if (!(v > -1e12 && v < 1e12)) {
    CHECK(parsed == 0.0);
    return;
  }
  const double tol = 0.5 / pow(10.0, decimals) + fabs(v) * 1e-15 + 1e-12;
  CHECK(fabs(parsed - v) <= tol);
}

// 节点 ID 只含小写字母、数字和连字符，不以连字符开头，没有连续的连字符，不超过缓冲区
void checkNodeId(const char* name, const uint8_t mac[6], size_t cap) {
  char out[48];
  memset(out, 'x', sizeof(out));
  env::makeNodeId(out, cap, name, mac);
  if (cap == 0) {
    CHECK(out[0] == 'x');
    return;
  }
  const size_t n = strlen(out);
  CHECK(n < cap);
  CHECK(n == 0 || out[0] != '-');
  for (size_t i = 0; i < n; ++i) {
    const char c = out[i];
    CHECK((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-');
    if (i > 0) CHECK(!(c == '-' && out[i - 1] == '-'));
  }
  if (cap >= 12) {  // 至少 "node-" 加 6 位后缀放得下
    CHECK(n >= 7 && out[n - 7] == '-');
  }
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  // 1. 和固件一样逐字节拼行（缓冲区 64 字节），每一行都解析一次
  env::LineBuffer<64> lines;
  for (size_t i = 0; i < size; ++i) {
    if (!lines.feed(static_cast<char>(data[i]))) continue;
    if (lines.overflowed()) continue;
    const char* line = lines.line();
    CHECK(strlen(line) < 64);
    CHECK(strchr(line, '\r') == nullptr && strchr(line, '\n') == nullptr);
    checkCommand(line);
    checkJsonString(line);
  }

  // MQTT 指令的内容：任意字节都不越界，只有逐字节相同才算
  CHECK(env::payloadIs(data, size, "PRESS") == (std::string(reinterpret_cast<const char*>(data), size) == "PRESS"));

  // 2. 开头 5 个字节当作一个浮点数和小数位数
  if (size >= 5) {
    float x;
    memcpy(&x, data, sizeof(x));
    checkFixed(x, static_cast<uint8_t>(data[4] % 6));
  }

  // 3. 节点 ID：第 1 字节是缓冲区大小，接着 6 字节 MAC，其余是名字
  if (size >= 7) {
    const size_t cap = data[0] % 41;
    uint8_t mac[6];
    memcpy(mac, data + 1, sizeof(mac));
    const std::string name(reinterpret_cast<const char*>(data + 7), size - 7 > 64 ? 64 : size - 7);
    checkNodeId(name.c_str(), mac, cap);
  }
  return 0;
}
