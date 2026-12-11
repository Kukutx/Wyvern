// protocol.h 的模糊测试（libFuzzer）：任意字节都不能让解析器越界、溢出或出现未定义行为，
// 而且接受与拒绝的结果要和一份写法完全不同的参考实现一致。
//
// 运行：python tools/native_fuzz.py projects/smart-car/firmware -k protocol --time 60

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vector>

#include "protocol.h"

#define CHECK(cond)                                                       \
  do {                                                                    \
    if (!(cond)) {                                                        \
      fprintf(stderr, "%s:%d: 不变量不成立：%s\n", __FILE__, __LINE__, #cond); \
      abort();                                                            \
    }                                                                     \
  } while (0)

namespace {

bool isDigit(char c) { return c >= '0' && c <= '9'; }

// 参考实现：按“可选符号 + 1..6 位数字”的文法逐字符判断，数值交给 strtol
bool refInt(const char* s, long lo, long hi, long* out) {
  const char* p = s;
  if (*p == '+' || *p == '-') ++p;
  size_t n = 0;
  while (isDigit(p[n])) ++n;
  if (n == 0 || n > 6 || p[n] != '\0') return false;
  long v = strtol(s, nullptr, 10);
  if (v < lo || v > hi) return false;
  *out = v;
  return true;
}

// 参考实现：可选符号 + 1..6 位整数 + 可选的 '.' 和 1..3 位小数，数值交给 strtod
bool refFloat(const char* s, double* out) {
  const char* p = s;
  if (*p == '+' || *p == '-') ++p;
  size_t n = 0;
  while (isDigit(p[n])) ++n;
  if (n == 0 || n > 6) return false;
  p += n;
  if (*p == '.') {
    ++p;
    size_t f = 0;
    while (isDigit(p[f])) ++f;
    if (f == 0 || f > 3) return false;
    p += f;
  }
  if (*p != '\0') return false;
  *out = strtod(s, nullptr);
  return true;
}

void fuzzInt(const char* s) {
  static const long ranges[][2] = {{-100, 100}, {0, 1}, {0, 100}, {-999999, 999999}, {1, 5000}};
  for (size_t i = 0; i < sizeof(ranges) / sizeof(ranges[0]); ++i) {
    long got = 12345678, want = 12345678;
    bool ok = proto::parseIntArg(s, ranges[i][0], ranges[i][1], &got);
    bool refOk = refInt(s, ranges[i][0], ranges[i][1], &want);
    CHECK(ok == refOk);
    if (ok) {
      CHECK(got == want);
      CHECK(got >= ranges[i][0] && got <= ranges[i][1]);
    }
  }
}

void fuzzFloat(const char* s) {
  const float lo = -1000.0f, hi = 1000.0f;
  float got = 0.0f;
  double want = 0.0;
  bool ok = proto::parseFloatArg(s, lo, hi, &got);
  bool syntax = refFloat(s, &want);
  if (ok) {
    CHECK(syntax);                       // 接受的一定符合文法
    CHECK(isfinite(got));                // 绝不产生 NaN / 无穷
    CHECK(got >= lo && got <= hi);
    CHECK(fabs(static_cast<double>(got) - want) <= 1e-3 * (fabs(want) > 1.0 ? fabs(want) : 1.0));
  } else if (syntax) {
    // 符合文法却被拒绝，只能是因为超出范围（边界附近允许 float 舍入误差）
    CHECK(want < lo + 1e-3 || want > hi - 1e-3);
  }
}

void fuzzDrive(const char* s) {
  proto::DriveCmd cmd = {7, 7, 7, true};
  if (!proto::parseDrive(s, &cmd)) return;
  CHECK(cmd.x >= -100 && cmd.x <= 100);
  CHECK(cmd.y >= -100 && cmd.y <= 100);
  CHECK(cmd.speed >= 0 && cmd.speed <= 100);
  CHECK(strlen(s) <= proto::MAX_CMD_LEN);
  // 规范写法再解析一次，结果必须相同
  char canon[48];
  snprintf(canon, sizeof(canon), "%d,%d,%d,%d", cmd.x, cmd.y, cmd.speed, cmd.avoid ? 1 : 0);
  proto::DriveCmd again = {0, 0, 0, false};
  CHECK(proto::parseDrive(canon, &again));
  CHECK(again.x == cmd.x && again.y == cmd.y && again.speed == cmd.speed && again.avoid == cmd.avoid);
}

// queryParam 读的是不以 '\0' 结尾的缓冲区：用恰好 size 字节的堆内存，越界读会被 ASan 抓到
void fuzzQuery(const uint8_t* data, size_t size) {
  std::vector<char> url(data, data + size);
  const char* keys[] = {"token", "x", "t"};
  const size_t sizes[] = {1, 8, 65};
  for (size_t k = 0; k < 3; ++k) {
    for (size_t z = 0; z < 3; ++z) {
      std::vector<char> out(sizes[z], 'Z');
      bool ok = proto::queryParam(url.empty() ? nullptr : &url[0], url.size(), keys[k], &out[0], out.size());
      size_t len = strnlen(&out[0], out.size());
      CHECK(len < out.size());          // 结果一定以 '\0' 结尾、不溢出
      if (!ok) {
        CHECK(len == 0);
        continue;
      }
      // 值里不会有分隔符；而且 "key=值" 确实出现在 '?' 之后
      CHECK(memchr(&out[0], '&', len) == nullptr && memchr(&out[0], '#', len) == nullptr);
      const char* q = static_cast<const char*>(memchr(&url[0], '?', url.size()));
      CHECK(q != nullptr);
      size_t klen = strlen(keys[k]);
      bool found = false;
      for (const char* p = q; p + 2 + klen + len <= &url[0] + url.size() && !found; ++p) {
        if ((*p == '?' || *p == '&') && memcmp(p + 1, keys[k], klen) == 0 && p[1 + klen] == '=' &&
            memcmp(p + 2 + klen, &out[0], len) == 0)
          found = true;
      }
      CHECK(found);
    }
  }
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  fuzzQuery(data, size);
  // 其余解析器读 C 字符串：截到第一个 '\0'
  std::vector<char> buf(data, data + size);
  buf.push_back('\0');
  const char* s = &buf[0];
  fuzzInt(s);
  fuzzFloat(s);
  fuzzDrive(s);
  return 0;
}
