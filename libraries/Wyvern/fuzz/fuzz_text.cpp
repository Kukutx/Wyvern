// wyvern_text.h、wyvern_cli.h、wyvern_settings.h（记录解码）的模糊测试（libFuzzer）：任意字节都不能越界或触发未定义行为，
// 接受 / 拒绝的结果和解析出的值要与一份按文法逐字符写的参考实现一致。
//
// 运行：python tools/native_fuzz.py libraries/Wyvern -k text --time 60

#include <limits.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>
#include <vector>

#include "wyvern_cli.h"
#include "wyvern_settings.h"
#include "wyvern_text.h"

#define CHECK(cond)                                                            \
  do {                                                                         \
    if (!(cond)) {                                                             \
      fprintf(stderr, "%s:%d: 不变量不成立：%s\n", __FILE__, __LINE__, #cond); \
      abort();                                                                 \
    }                                                                          \
  } while (0)

namespace {

bool digit(char c) { return c >= '0' && c <= '9'; }

// 参考：[+-]?数字+，按位累加（超过 lo..hi 能表示的范围就提前判失败），不调用 strtol
bool refInteger(const std::string& f, long long lo, long long hi, long long* out) {
  size_t i = 0;
  bool neg = false;
  if (i < f.size() && (f[i] == '+' || f[i] == '-')) neg = f[i++] == '-';
  if (i == f.size()) return false;
  __int128 mag = 0;  // 比 long 宽得多，到上限后不再累加（结果已经超出任何 long 范围）
  const __int128 cap = static_cast<__int128>(1) << 100;
  for (; i < f.size(); ++i) {
    if (!digit(f[i])) return false;
    if (mag < cap) mag = mag * 10 + (f[i] - '0');
  }
  __int128 v = neg ? -mag : mag;
  if (v < lo || v > hi) return false;
  *out = static_cast<long long>(v);
  return true;
}

// ---------- parseInts ----------
void fuzzParseInts(const std::string& s, char sep, int maxCount) {
  // 参考：先按 sep 切成字段，再去掉两端填充（空格、制表符里不是 sep 的那些）
  auto pad = [sep](char c) { return (c == ' ' || c == '\t') && c != sep; };
  std::vector<std::string> fields;
  std::string cur;
  for (char c : s) {
    if (c == sep) {
      fields.push_back(cur);
      cur.clear();
    } else {
      cur += c;
    }
  }
  fields.push_back(cur);
  int want = 0;
  std::vector<int> wantVals;
  bool allPad = true;
  for (char c : s) allPad = allPad && pad(c);
  if (allPad) {
    want = 0;
  } else {
    for (std::string f : fields) {
      size_t b = 0, e = f.size();
      while (b < e && pad(f[b])) ++b;
      while (e > b && pad(f[e - 1])) --e;
      long long v;
      if (!refInteger(f.substr(b, e - b), INT_MIN, INT_MAX, &v)) {
        want = -1;
        break;
      }
      wantVals.push_back(static_cast<int>(v));
    }
    if (want == 0) want = static_cast<int>(wantVals.size()) > maxCount ? -1 : static_cast<int>(wantVals.size());
  }

  int got[8];
  int n = wyvern::parseInts(s.c_str(), got, maxCount, sep);
  CHECK(n == want);
  for (int i = 0; i < n; ++i) CHECK(got[i] == wantVals[i]);
}

// ---------- parseLongArg / parseFloatArg ----------
bool refFloatSyntax(const std::string& f) {
  size_t i = 0, digits = 0;
  if (i < f.size() && (f[i] == '+' || f[i] == '-')) ++i;
  while (i < f.size() && digit(f[i])) ++i, ++digits;
  if (i < f.size() && f[i] == '.') {
    ++i;
    while (i < f.size() && digit(f[i])) ++i, ++digits;
  }
  if (digits == 0) return false;
  if (i < f.size() && (f[i] == 'e' || f[i] == 'E')) {
    ++i;
    if (i < f.size() && (f[i] == '+' || f[i] == '-')) ++i;
    size_t exp = 0;
    while (i < f.size() && digit(f[i])) ++i, ++exp;
    if (exp == 0) return false;
  }
  return i == f.size();
}

void fuzzArgs(const std::string& s) {
  static const long ranges[][2] = {{-100, 100}, {0, 1}, {1, 2000}, {LONG_MIN, LONG_MAX}, {0, LONG_MAX}};
  for (const auto& r : ranges) {
    long got = 7;
    long long want = 0;
    bool ok = wyvern::parseLongArg(s.c_str(), r[0], r[1], &got);
    CHECK(ok == refInteger(s, r[0], r[1], &want));
    if (ok) CHECK(got == want);
  }
  static const float franges[][2] = {{-1000.0f, 1000.0f}, {0.0f, 1.0f}, {-INFINITY, INFINITY}};
  for (const auto& r : franges) {
    float got = 0.0f;
    bool ok = wyvern::parseFloatArg(s.c_str(), r[0], r[1], &got);
    bool syntax = refFloatSyntax(s);
    if (!syntax) CHECK(!ok);
    if (ok) {
      CHECK(isfinite(got));
      CHECK(got >= r[0] && got <= r[1]);
      double ref = strtod(s.c_str(), nullptr);
      CHECK(static_cast<float>(ref) == got);
    } else if (syntax) {
      double ref = strtod(s.c_str(), nullptr);
      CHECK(!(ref >= r[0] && ref <= r[1]) || !isfinite(static_cast<float>(ref)));
    }
  }
}

// ---------- CommandLine ----------
int gArgc = -1;
std::vector<std::string> gArgv;
void handler(int argc, char** argv) {
  gArgc = argc;
  gArgv.assign(argv, argv + argc);
}
const wyvern::Command kTable[] = {{"go", "go", handler}, {"stop", "stop", handler}, {"a", "a", handler}};

void fuzzDispatch(const std::string& s) {
  std::vector<std::string> tokens;
  std::string cur;
  for (char c : s) {
    if (c == ' ' || c == '\t') {
      if (!cur.empty()) tokens.push_back(cur);
      cur.clear();
    } else {
      cur += c;
    }
  }
  if (!cur.empty()) tokens.push_back(cur);

  wyvern::CommandLine cli(kTable, 3);
  std::vector<char> buf(s.begin(), s.end());
  buf.push_back('\0');
  gArgc = -1;
  wyvern::CommandLine::Result r = cli.dispatch(buf.data());
  if (tokens.empty()) {
    CHECK(r == wyvern::CommandLine::Empty);
  } else if (tokens.size() > wyvern::CommandLine::kMaxArgs) {
    CHECK(r == wyvern::CommandLine::TooManyArgs);
  } else if (tokens[0] != "go" && tokens[0] != "stop" && tokens[0] != "a") {
    CHECK(r == wyvern::CommandLine::Unknown);
  } else {
    CHECK(r == wyvern::CommandLine::Ok);
    CHECK(gArgc == static_cast<int>(tokens.size()));
    CHECK(gArgv == tokens);
    return;
  }
  CHECK(gArgc == -1);  // 没有调用处理函数
}

// ---------- LineReader ----------
template <size_t N>
void fuzzLineReader(const uint8_t* data, size_t size) {
  wyvern::LineReader<N> r;
  std::string segment;  // 自上一个换行以来收到的字节
  for (size_t i = 0; i < size; ++i) {
    char c = static_cast<char>(data[i]);
    bool got = r.feed(c);
    if (c == '\n' || c == '\r') {
      bool fits = !segment.empty() && segment.size() <= N - 1;
      CHECK(got == fits);
      if (got) CHECK(memcmp(r.line(), segment.data(), segment.size()) == 0 && r.line()[segment.size()] == '\0');
      if (!segment.empty()) CHECK(r.overflowed() == (segment.size() > N - 1));
      segment.clear();
    } else {
      CHECK(!got);
      segment += c;
    }
  }
}

// ---------- 设置记录 ----------
// 任意字节当作存储里读出的记录：解码不能越界；判为有效时，重新编码必须得到同样的字节
void fuzzSettings(const uint8_t* data, size_t size) {
  for (uint16_t payload : {0, 1, 4, 13}) {
    uint8_t out[13] = {0};
    uint16_t version = size > 4 ? static_cast<uint16_t>(data[4] | (data[5 % size] << 8)) : 1;
    wyvern::SettingsStatus st = wyvern::decodeSettings(data, size, version, out, payload);
    if (st == wyvern::SettingsStatus::Ok) {
      uint8_t again[13 + wyvern::kSettingsOverhead];
      size_t n = wyvern::encodeSettings(version, out, payload, again);
      CHECK(n == wyvern::settingsRecordSize(payload) && n <= size);
      CHECK(memcmp(again, data, n) == 0);
    }
  }
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  if (size < 2) return 0;
  static const char kSeps[] = {',', ' ', ';', '\t'};
  char sep = kSeps[data[0] & 3];
  int maxCount = 1 + ((data[0] >> 2) & 7);
  std::string s(reinterpret_cast<const char*>(data + 1), size - 1);
  s = s.substr(0, s.find('\0'));  // C 字符串在第一个 '\0' 处结束
  fuzzParseInts(s, sep, maxCount);
  fuzzArgs(s);
  fuzzDispatch(s);
  fuzzLineReader<2>(data + 1, size - 1);
  fuzzLineReader<16>(data + 1, size - 1);
  fuzzSettings(data + 1, size - 1);
  return 0;
}
