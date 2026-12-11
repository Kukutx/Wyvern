#pragma once
// 指令和参数的严格解析。不依赖 Arduino，可在电脑上单测（test/test_protocol）。
//
// 原则：格式不对、超出范围、带多余字符一律拒绝（调用方返回 400），不做“猜测式”修正。
// 这样页面或网关的 bug 会立刻暴露，而不是变成一次意料之外的动作。

#include <stddef.h>

namespace proto {

// 网页 / 串口 / WebSocket 的文本指令 "x,y,speed,avoid"
struct DriveCmd {
  int x;       // -100..100，右为正
  int y;       // -100..100，前为正
  int speed;   // 0..100
  bool avoid;  // 0 / 1
};

const size_t MAX_CMD_LEN = 32;  // "-100,-100,100,1" 只有 15 个字符，留足余量

// 从 s 开始解析一个十进制整数：可选的 + / - 号，后面 1..6 位数字。
// 成功时写入 *out 并返回下一个字符的位置；格式错误或不在 [lo, hi] 内返回 nullptr。
inline const char* parseInt(const char* s, long lo, long hi, long* out) {
  if (s == nullptr) return nullptr;
  bool neg = false;
  if (*s == '+' || *s == '-') {
    neg = *s == '-';
    ++s;
  }
  long v = 0;
  int digits = 0;
  while (*s >= '0' && *s <= '9') {
    if (++digits > 6) return nullptr;  // 防溢出：本协议里没有超过 6 位的合法值
    v = v * 10 + (*s - '0');
    ++s;
  }
  if (digits == 0) return nullptr;
  if (neg) v = -v;
  if (v < lo || v > hi) return nullptr;
  *out = v;
  return s;
}

// 整个字符串恰好是一个 [lo, hi] 内的整数（HTTP 查询参数用）
inline bool parseIntArg(const char* s, long lo, long hi, long* out) {
  long v = 0;
  const char* end = parseInt(s, lo, hi, &v);
  if (end == nullptr || *end != '\0') return false;
  *out = v;
  return true;
}

// 期望下一个字符是 c：是则返回其后一位，否则 nullptr
inline const char* expect(const char* p, char c) { return (p != nullptr && *p == c) ? p + 1 : nullptr; }

// 解析 "x,y,speed,avoid"。允许结尾一个换行（串口输入），其余多余字符都算错。
inline bool parseDrive(const char* s, DriveCmd* out) {
  if (s == nullptr || out == nullptr) return false;
  size_t n = 0;
  while (s[n] != '\0') {
    if (++n > MAX_CMD_LEN) return false;
  }
  long x = 0, y = 0, sp = 0, av = 0;
  const char* p = expect(parseInt(s, -100, 100, &x), ',');
  p = expect(parseInt(p, -100, 100, &y), ',');
  p = expect(parseInt(p, 0, 100, &sp), ',');
  p = parseInt(p, 0, 1, &av);
  if (p == nullptr) return false;
  if (*p == '\r') ++p;
  if (*p == '\n') ++p;
  if (*p != '\0') return false;
  out->x = static_cast<int>(x);
  out->y = static_cast<int>(y);
  out->speed = static_cast<int>(sp);
  out->avoid = av != 0;
  return true;
}

}  // namespace proto
