// wyvern_text.h、wyvern_cli.h、wyvern_config.h、wyvern_settings.h（记录解码）、wyvern_json.h 的模糊测试（libFuzzer）：
// 任意字节都不能越界或触发未定义行为；解析的接受 / 拒绝结果和值要与一份按文法逐字符写的参考实现一致；
// JSON 输出要能被一个严格的 JSON 解析器读回，缓冲区小时输出是完整结果的前缀；
// 参数表写入成功时值在范围内、格式化后能原样读回，失败时一个字节都不改；
// LineReader 只在超长的行结束时报 TooLong，splitWords 拆出的词和参考实现一致。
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
#include "wyvern_config.h"
#include "wyvern_json.h"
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
      CHECK(!(ref >= static_cast<double>(r[0]) && ref <= static_cast<double>(r[1])) ||
            !isfinite(static_cast<float>(ref)));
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
    wyvern::LineResult res = r.push(c);
    bool got = res == wyvern::LineResult::Line;
    if (c == '\n' || c == '\r') {
      bool fits = !segment.empty() && segment.size() <= N - 1;
      CHECK(got == fits);
      CHECK((res == wyvern::LineResult::TooLong) == (segment.size() > N - 1));
      if (got) CHECK(memcmp(r.line(), segment.data(), segment.size()) == 0 && r.line()[segment.size()] == '\0');
      if (!segment.empty()) CHECK(r.overflowed() == (segment.size() > N - 1));
      segment.clear();
    } else {
      CHECK(res == wyvern::LineResult::None);
      segment += c;
    }
  }
}

// ---------- splitWords ----------
// 参考：按空白切开，比较时把两边都转成小写
void fuzzSplitWords(const std::string& s, size_t maxWords) {
  std::vector<std::string> tokens;
  std::string cur;
  for (char c : s) {
    if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
      if (!cur.empty()) tokens.push_back(cur);
      cur.clear();
    } else {
      cur += c;
    }
  }
  if (!cur.empty()) tokens.push_back(cur);

  wyvern::Word w[8];
  size_t n = wyvern::splitWords(s.c_str(), w, maxWords);
  CHECK(n == (tokens.size() > maxWords ? maxWords + 1 : tokens.size()));
  for (size_t i = 0; i < n && i < maxWords; ++i) {
    CHECK(w[i].p >= s.c_str() && w[i].p + w[i].n <= s.c_str() + s.size());
    CHECK(std::string(w[i].p, w[i].n) == tokens[i]);
    std::string lower = tokens[i];
    for (char& ch : lower) {
      if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    CHECK(w[i].is(lower.c_str()));
    CHECK(!w[i].is((lower + "x").c_str()));                      // 更长不算
    CHECK(!w[i].is(lower.substr(0, lower.size() - 1).c_str()));  // 前缀不算
    CHECK(w[i].is(tokens[0].c_str()) == (lower == tokens[0]));   // 比较对象原样当作小写词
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

// ---------- JSON 输出 ----------
// 严格的 JSON 解析（RFC 8259），只用来检查输出；字符串解码后放进 strings
struct JsonChecker {
  const char* p;
  std::vector<std::string> strings;

  bool lit(const char* w) {
    size_t n = strlen(w);
    if (strncmp(p, w, n) != 0) return false;
    p += n;
    return true;
  }
  static int hex(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
  }
  bool str() {
    if (*p++ != '"') return false;
    std::string out;
    for (;;) {
      unsigned char c = static_cast<unsigned char>(*p++);
      if (c == '"') break;
      if (c < 0x20) return false;  // 包括提前遇到 '\0'
      if (c != '\\') {
        out += static_cast<char>(c);
        continue;
      }
      char e = *p++;
      switch (e) {
        case '"':
        case '\\':
        case '/':
          out += e;
          break;
        case 'b':
          out += '\b';
          break;
        case 'f':
          out += '\f';
          break;
        case 'n':
          out += '\n';
          break;
        case 'r':
          out += '\r';
          break;
        case 't':
          out += '\t';
          break;
        case 'u': {
          int v = 0;
          for (int i = 0; i < 4; ++i) {
            int h = hex(*p++);
            if (h < 0) return false;
            v = v * 16 + h;
          }
          if (v >= 0x80) return false;  // 本库只会把控制字符写成 \u00XX
          out += static_cast<char>(v);
          break;
        }
        default:
          return false;
      }
    }
    strings.push_back(out);
    return true;
  }
  bool num() {
    lit("-");
    if (*p == '0') {
      ++p;
    } else if (*p >= '1' && *p <= '9') {
      while (digit(*p)) ++p;
    } else {
      return false;
    }
    if (*p == '.') {
      ++p;
      if (!digit(*p)) return false;
      while (digit(*p)) ++p;
    }
    if (*p == 'e' || *p == 'E') {
      ++p;
      if (*p == '+' || *p == '-') ++p;
      if (!digit(*p)) return false;
      while (digit(*p)) ++p;
    }
    return true;
  }
  bool value(int depth) {
    if (depth > wyvern::JsonWriter::kMaxDepth) return false;
    switch (*p) {
      case '{':
        ++p;
        if (lit("}")) return true;
        do {
          if (!str() || !lit(":") || !value(depth + 1)) return false;
        } while (lit(","));
        return lit("}");
      case '[':
        ++p;
        if (lit("]")) return true;
        do {
          if (!value(depth + 1)) return false;
        } while (lit(","));
        return lit("]");
      case '"':
        return str();
      case 't':
        return lit("true");
      case 'f':
        return lit("false");
      case 'n':
        return lit("null");
      default:
        return num();
    }
  }
  bool document(const char* s) {
    p = s;
    return value(0) && *p == '\0';
  }
};

double doubleFrom(const uint8_t* b) {
  uint64_t bits = 0;
  for (int i = 0; i < 8; ++i) bits = (bits << 8) | b[i];
  double d;
  memcpy(&d, &bits, sizeof(d));
  return d;
}

// formatFixed：有限值的结果符合数字文法，读回来误差在最后一位的半个单位内（科学计数法按相对误差）
void checkFixed(double v, uint8_t decimals) {
  char buf[48];
  size_t n = wyvern::formatFixed(buf, sizeof(buf), v, decimals);
  if (!isfinite(v)) {
    CHECK(n == 0);
    return;
  }
  CHECK(n > 0 && n == strlen(buf));
  JsonChecker c;
  CHECK(c.document(buf));
  const char* dot = strchr(buf, '.');
  const char* e = strchr(buf, 'e');
  uint8_t d = decimals > 9 ? 9 : decimals;
  if (e == nullptr) {
    CHECK(d == 0 ? dot == nullptr : (dot != nullptr && strlen(dot + 1) == d));
    double back = strtod(buf, nullptr);
    CHECK(fabs(back - v) <= 0.5 * pow(10.0, -d) * 1.000001 + fabs(v) * 1e-15);
  } else {
    double back = strtod(buf, nullptr);
    if (isfinite(back)) CHECK(fabs(back - v) <= fabs(v) * 0.5 * pow(10.0, -(d > 8 ? 8 : d)) * 1.000001);
  }
  // 放不下时返回 0、不写缓冲区
  char small[48];
  memset(small, 'x', sizeof(small));
  CHECK(wyvern::formatFixed(small, n, v, decimals) == 0);
  CHECK(small[0] == 'x');
}

// 一串操作同时写进一个小缓冲区和一个足够大的缓冲区：
// 小的没溢出时两者结果完全一样，溢出时小的是大的前缀；完整的输出能被严格解析器读回，写进去的字符串原样读出
void fuzzJson(const uint8_t* data, size_t size) {
  if (size < 1) return;
  static char big[1 << 16];
  static char small[300];
  size_t cap = 1 + data[0] % sizeof(small);
  wyvern::JsonWriter a(big, sizeof(big));
  wyvern::JsonWriter b(small, cap);
  std::vector<std::string> written;
  size_t i = 1;
  auto takeString = [&]() {
    size_t len = i < size ? data[i++] % 12 : 0;
    std::string str;
    for (; len > 0 && i < size; --len) {
      char ch = static_cast<char>(data[i++]);
      if (ch == '\0') ch = '0';  // C 字符串里不能有 '\0'
      str += ch;
    }
    return str;
  };
  while (i < size) {
    uint8_t op = data[i++];
    switch (op % 10) {
      case 0:
        a.beginObject();
        b.beginObject();
        break;
      case 1:
        a.beginArray();
        b.beginArray();
        break;
      case 2:
        a.end();
        b.end();
        break;
      case 3: {
        std::string k = takeString();
        if (!a.failed()) written.push_back(k);
        a.key(k.c_str());
        b.key(k.c_str());
        break;
      }
      case 4: {
        std::string v = takeString();
        if (!a.failed()) written.push_back(v);
        a.value(v.c_str());
        b.value(v.c_str());
        break;
      }
      case 5: {
        long long v = 0;
        for (int k = 0; k < 8 && i < size; ++k)
          v = static_cast<long long>((static_cast<unsigned long long>(v) << 8) | data[i++]);
        if (op & 0x80) {
          a.value(static_cast<unsigned long long>(v));
          b.value(static_cast<unsigned long long>(v));
        } else if (op & 0x40) {
          a.value(static_cast<int>(v));
          b.value(static_cast<int>(v));
        } else {
          a.value(v);
          b.value(v);
        }
        break;
      }
      case 6: {
        if (i + 9 > size) return;
        double v = doubleFrom(data + i);
        uint8_t decimals = data[i + 8] % 12;
        i += 9;
        checkFixed(v, decimals);
        a.value(v, decimals);
        b.value(v, decimals);
        break;
      }
      case 7:
        a.null();
        b.null();
        break;
      case 8:
        a.value((op & 0x80) != 0);
        b.value((op & 0x80) != 0);
        break;
      default:
        a.value(static_cast<const char*>(nullptr));
        b.value(static_cast<const char*>(nullptr));
    }
    CHECK(a.failed() == (b.failed() && !b.overflowed()) || b.overflowed());
  }
  CHECK(!a.overflowed());
  CHECK(strlen(a.c_str()) == a.length() && strlen(b.c_str()) == b.length());
  CHECK(b.length() <= b.capacity() && b.capacity() == cap - 1);
  if (b.overflowed()) {
    CHECK(strncmp(a.c_str(), b.c_str(), b.length()) == 0);
  } else {
    CHECK(strcmp(a.c_str(), b.c_str()) == 0);
    CHECK(a.ok() == b.ok());
  }
  if (a.ok()) {
    JsonChecker c;
    CHECK(c.document(a.c_str()));
    CHECK(c.strings == written);
  }
}

struct Tuned {
  int8_t small;
  uint16_t period;
  long big;
  unsigned long count;
  float gain;
  bool flag;
  char name[8];
};

struct NullOut {
  size_t chars = 0;
  void print(const char* t) { chars += strlen(t); }
};

void fuzzConfig(const std::string& s) {
  Tuned v = {-3, 500, 7, 9, 1.5f, true, "abc"};
  const wyvern::ConfigField fields[] = {
      wyvern::intField("small", v.small, -1000, 1000),  // 范围比 int8_t 宽：靠类型检查拦住
      wyvern::intField("period", v.period, 20, 10000),
      wyvern::intField("big", v.big, LONG_MIN, LONG_MAX),
      wyvern::intField("count", v.count, -5, 4000000000L > LONG_MAX ? LONG_MAX : 4000000000L),
      wyvern::floatField("gain", v.gain, -2.5f, 10.0f, 3),
      wyvern::boolField("flag", v.flag),
      wyvern::textField("name", v.name),
  };
  wyvern::ConfigTable table(fields, sizeof(fields) / sizeof(fields[0]));
  for (uint8_t i = 0; i < table.count(); i++) {
    const wyvern::ConfigField& f = table.at(i);
    Tuned before = v;
    wyvern::ConfigStatus st = wyvern::ConfigTable::set(f, s.c_str());
    if (st != wyvern::ConfigStatus::Ok) {
      CHECK(memcmp(&before, &v, sizeof(v)) == 0);
      continue;
    }
    char buf[24];
    CHECK(wyvern::ConfigTable::format(f, buf, sizeof(buf)));
    switch (f.type) {
      case wyvern::ConfigType::Int: {
        long got = f.readInt(f.value);
        CHECK(got >= f.range.i.lo && got <= f.range.i.hi);
        long parsed;
        CHECK(wyvern::parseLongArg(s.c_str(), LONG_MIN, LONG_MAX, &parsed) && parsed == got);
        CHECK(wyvern::ConfigTable::set(f, buf) == wyvern::ConfigStatus::Ok && f.readInt(f.value) == got);
        break;
      }
      case wyvern::ConfigType::Float:
        CHECK(isfinite(v.gain) && v.gain >= -2.5f && v.gain <= 10.0f);
        CHECK(wyvern::ConfigTable::set(f, buf) == wyvern::ConfigStatus::Ok);  // 三位小数的写法也在范围内
        break;
      case wyvern::ConfigType::Bool:
        CHECK(strcmp(buf, v.flag ? "1" : "0") == 0);
        break;
      case wyvern::ConfigType::Text:
        CHECK(s.size() < sizeof(v.name) && strcmp(v.name, s.c_str()) == 0 && strcmp(buf, s.c_str()) == 0);
        break;
    }
  }
  // 当作一行串口命令：按空格拆开交给 command()
  std::vector<char> line(s.begin(), s.end());
  line.push_back('\0');
  char* argv[6];
  int argc = 0;
  for (char* p = strtok(line.data(), " "); p && argc < 6; p = strtok(nullptr, " ")) argv[argc++] = p;
  NullOut out;
  bool ok = table.command(argc, argv, out);
  CHECK(!ok || (argc >= 1 && argc <= 3));
  wyvern::JsonBuffer<256> j;
  j.beginObject();
  table.toJson(j);
  j.end();
  CHECK(j.ok());
  JsonChecker c;
  CHECK(c.document(j.c_str()));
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
  fuzzConfig(s);
  fuzzSplitWords(s, maxCount - 1);
  fuzzLineReader<2>(data + 1, size - 1);
  fuzzLineReader<16>(data + 1, size - 1);
  fuzzSettings(data + 1, size - 1);
  fuzzJson(data + 1, size - 1);
  return 0;
}
