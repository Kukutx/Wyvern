#pragma once
// JSON 输出：在定长缓冲区里拼 JSON（JsonWriter / JsonBuffer），自动加逗号、转义字符串；
// 小数用 formatFixed 自己格式化，不靠 printf（AVR 的 printf 不支持 %f），NaN 和无穷写成 null。
// 不依赖 Arduino，不分配堆内存。
//
//   wyvern::JsonBuffer<256> j;
//   j.beginObject();
//   j.field("l", left).field("r", right);
//   j.field("d", distanceCm, 1);                         // 1 位小数
//   j.field("ip", ip);                                   // 字符串，自动转义
//   j.beginArray("odo").value(x, 1).value(y, 1).end();
//   j.end();
//   if (j.ok()) server.send(200, "application/json", j.c_str());
//
// 缓冲区不够、括号没配对、对象里缺键名时 ok() 返回 false，不会把半截 JSON 当成完整结果发出去；
// overflowed() 区分是不是缓冲区太小。字符串按字节原样写出（UTF-8 中文直接写），
// 只转义引号、反斜杠和控制字符，不检查 UTF-8 是否合法。char 和 uint8_t 按数字写。

#include <math.h>
#include <stddef.h>
#include <stdint.h>

#if defined(ARDUINO)
#include <Arduino.h>
#endif

namespace wyvern {

namespace detail {

// 把 v 的十进制数字写到 out（至少 1 位，不写结尾的 0），返回位数；out 至少 20 字节
template <typename U>
inline size_t writeDecimal(char* out, U v) {
  char tmp[20];
  size_t n = 0;
  do {
    tmp[n++] = static_cast<char>('0' + static_cast<int>(v % 10u));
    v = static_cast<U>(v / 10u);
  } while (v != 0);
  for (size_t i = 0; i < n; ++i) out[i] = tmp[n - 1 - i];
  return n;
}

// 定点格式化的核心：U 是放得下 scaled 的无符号整数类型
template <typename U, typename Real>
inline size_t writeFixed(char* out, bool neg, Real scaled, uint32_t pow10, uint8_t decimals) {
  U q = static_cast<U>(scaled);
  size_t n = 0;
  if (neg && q != 0) out[n++] = '-';  // 舍入成 0 的负数写 0，不写 -0
  n += writeDecimal(out + n, static_cast<U>(q / pow10));
  if (decimals > 0) {
    out[n++] = '.';
    U frac = static_cast<U>(q % pow10);
    for (uint8_t i = decimals; i > 0; --i) {
      out[n + i - 1] = static_cast<char>('0' + static_cast<int>(frac % 10u));
      frac = static_cast<U>(frac / 10u);
    }
    n += decimals;
  }
  return n;
}

// formatFixed 的实现。Real 是 32 位（AVR 的 double 就是 32 位）时精度本来就不到 8 位，整数部分只用 32 位；
// 单元测试用 float 实例化来覆盖这条路径
template <typename Real>
inline size_t formatFixedImpl(char* out, size_t cap, Real v, uint8_t decimals) {
  if (!isfinite(v)) return 0;
  if (decimals > 9) decimals = 9;
  uint32_t pow10 = 1;
  for (uint8_t i = 0; i < decimals; ++i) pow10 *= 10u;

  const bool wide = sizeof(Real) > 4;
  const Real limit = static_cast<Real>(wide ? 1.8e19 : 4.2e9);
  const Real half = static_cast<Real>(0.5);
  const bool neg = v < 0;
  const Real a = neg ? -v : v;

  char tmp[40];
  size_t n = 0;
  Real scaled = a * static_cast<Real>(pow10) + half;
  if (scaled < limit) {
    n = wide ? writeFixed<uint64_t>(tmp, neg, scaled, pow10, decimals)
             : writeFixed<uint32_t>(tmp, neg, scaled, pow10, decimals);
  } else {
    int exp10 = static_cast<int>(floor(log10(static_cast<double>(a))));
    Real m = static_cast<Real>(static_cast<double>(a) / pow(10.0, exp10));
    if (m >= static_cast<Real>(10)) {
      m /= static_cast<Real>(10);
      ++exp10;
    } else if (m < static_cast<Real>(1)) {
      m *= static_cast<Real>(10);
      --exp10;
    }
    // 尾数最多 8 位小数，10 × 10^8 仍放得进 32 位
    const uint8_t md = decimals > 8 ? 8 : decimals;
    const uint32_t mp = decimals > 8 ? pow10 / 10u : pow10;
    scaled = m * static_cast<Real>(mp) + half;
    if (scaled >= static_cast<Real>(10) * static_cast<Real>(mp)) {  // 9.999… 进位成 10
      scaled = static_cast<Real>(mp) + half;
      ++exp10;
    }
    n = writeFixed<uint32_t>(tmp, neg, scaled, mp, md);
    tmp[n++] = 'e';
    if (exp10 < 0) {
      tmp[n++] = '-';
      exp10 = -exp10;
    }
    n += writeDecimal(tmp + n, static_cast<unsigned>(exp10));
  }
  if (n + 1 > cap) return 0;
  for (size_t i = 0; i < n; ++i) out[i] = tmp[i];
  out[n] = '\0';
  return n;
}

}  // namespace detail

// 把 v 写成 decimals 位小数的十进制文本（四舍五入，最多 9 位小数），写结尾 '\0'，返回长度（不含 '\0'）。
// v 是 NaN 或无穷、或 cap 放不下时返回 0，out 不变。不用 printf，AVR 上也能用（那里的 printf 不支持 %f）。
// 乘上 10^decimals 后放不进 64 位整数（double 只有 32 位的平台如 AVR 是 32 位）时改用科学计数法，
// 如 3.40e38（尾数最多 8 位小数）。
inline size_t formatFixed(char* out, size_t cap, double v, uint8_t decimals) {
  return detail::formatFixedImpl(out, cap, v, decimals);
}

namespace detail {
template <bool B, class T>
struct EnableIf {};
template <class T>
struct EnableIf<true, T> {
  typedef T type;
};
template <class T>
struct IsFloat {
  static const bool value = false;
};
template <>
struct IsFloat<float> {
  static const bool value = true;
};
// 只接受 float 的重载：在库里显式转成 double，结果和传 double 完全一样。没有它，传 float 时调用处会有
// 隐式的 float → double 提升，开了 -Wdouble-promotion（单精度 FPU 的芯片上常用来抓意外的双精度运算）就报警告
template <class F, class R>
using IfFloat = typename EnableIf<IsFloat<F>::value, R>::type;
}  // namespace detail

// 传 float 时用这个重载，结果和传 double 相同
template <class F>
inline detail::IfFloat<F, size_t> formatFixed(char* out, size_t cap, F v, uint8_t decimals) {
  return formatFixed(out, cap, static_cast<double>(v), decimals);
}

// 往调用方给的缓冲区里写 JSON。所有写入函数返回 *this，可以连着写。
// 出错（缓冲区满、结构不对）之后的写入一律忽略，最后看 ok()。
class JsonWriter {
 public:
  static const uint8_t kMaxDepth = 16;

  JsonWriter(char* buf, size_t cap) : buf_(buf), cap_(cap) { reset(); }

  // 清空，重新开始写
  void reset() {
    len_ = 0;
    depth_ = 0;
    arrays_ = 0;
    items_ = 0;
    afterKey_ = false;
    rootDone_ = false;
    overflow_ = cap_ == 0;
    misuse_ = false;
    if (cap_ > 0) buf_[0] = '\0';
  }

  JsonWriter& beginObject() { return open('{', false); }
  JsonWriter& beginArray() { return open('[', true); }
  JsonWriter& beginObject(const char* k) { return key(k).beginObject(); }
  JsonWriter& beginArray(const char* k) { return key(k).beginArray(); }

  // 结束最内层的对象或数组
  JsonWriter& end() {
    if (failed()) return *this;
    if (depth_ == 0 || afterKey_) return misuse();
    --depth_;
    put(isArray(depth_) ? ']' : '}');
    return afterValue();
  }

  // 对象里的键名；下一个写入的值属于它
  JsonWriter& key(const char* k) {
    if (failed()) return *this;
    if (depth_ == 0 || isArray(static_cast<uint8_t>(depth_ - 1)) || afterKey_ || k == nullptr) return misuse();
    separator();
    putString(k);
    put(':');
    afterKey_ = true;
    return *this;
  }

  // 字符串；nullptr 写 null
  JsonWriter& value(const char* s) {
    if (!beforeValue()) return *this;
    if (s == nullptr) {
      putRaw("null", 4);
    } else {
      putString(s);
    }
    return afterValue();
  }
#if defined(ARDUINO)
  // Arduino 的 String。没有这个重载时，String 会经由它给 if (str) 用的转换悄悄匹配到 value(bool)，写出 true
  JsonWriter& value(const String& s) { return value(s.c_str()); }
#endif
  JsonWriter& value(bool b) {
    if (!beforeValue()) return *this;
    if (b) {
      putRaw("true", 4);
    } else {
      putRaw("false", 5);
    }
    return afterValue();
  }
  JsonWriter& value(int v) { return signedValue<long, unsigned long>(v); }
  JsonWriter& value(long v) { return signedValue<long, unsigned long>(v); }
  JsonWriter& value(long long v) { return signedValue<long long, unsigned long long>(v); }
  JsonWriter& value(unsigned v) { return unsignedValue<unsigned long>(v); }
  JsonWriter& value(unsigned long v) { return unsignedValue<unsigned long>(v); }
  JsonWriter& value(unsigned long long v) { return unsignedValue<unsigned long long>(v); }
  // 小数，decimals 位（最多 9）；NaN、无穷写 null
  JsonWriter& value(double v, uint8_t decimals = 2) {
    if (!beforeValue()) return *this;
    char tmp[40];
    size_t n = formatFixed(tmp, sizeof(tmp), v, decimals);
    if (n == 0) {
      putRaw("null", 4);
    } else {
      putRaw(tmp, n);
    }
    return afterValue();
  }
  // float 版本，结果和 double 版本相同
  template <class F>
  detail::IfFloat<F, JsonWriter&> value(F v, uint8_t decimals = 2) {
    value(static_cast<double>(v), decimals);
    return *this;
  }
  JsonWriter& null() {
    if (!beforeValue()) return *this;
    putRaw("null", 4);
    return afterValue();
  }

  // key(k).value(v) 的简写
  template <typename T>
  JsonWriter& field(const char* k, T v) {
    // 这几个函数都分两步写、单独 return *this：写成 return key(k).value(v) 时，cppcheck 推不出
    // 模板重载的返回类型，会误报“返回临时对象的引用”
    key(k).value(v);
    return *this;
  }
  JsonWriter& field(const char* k, double v, uint8_t decimals) {
    key(k).value(v, decimals);
    return *this;
  }
  // float 版本，结果和 double 版本相同
  template <class F>
  detail::IfFloat<F, JsonWriter&> field(const char* k, F v, uint8_t decimals) {
    key(k).value(static_cast<double>(v), decimals);
    return *this;
  }

  // 写完一个完整的 JSON 值、中途没有出错
  bool ok() const { return !failed() && depth_ == 0 && rootDone_; }
  // 缓冲区不够（结果被截断）
  bool overflowed() const { return overflow_; }
  // 出错了：缓冲区不够或用法不对（之后的写入都被忽略）
  bool failed() const { return overflow_ || misuse_; }

  // 始终以 '\0' 结尾；出错时是截断的半截，不要当 JSON 用
  const char* c_str() const { return cap_ > 0 ? buf_ : ""; }
  size_t length() const { return len_; }
  size_t capacity() const { return cap_ > 0 ? cap_ - 1 : 0; }

 private:
  bool isArray(uint8_t level) const { return (arrays_ >> level) & 1u; }

  JsonWriter& misuse() {
    misuse_ = true;
    return *this;
  }

  // 同一层第二个起的元素前面加逗号
  void separator() {
    const uint16_t bit = static_cast<uint16_t>(1u << (depth_ - 1));
    if (items_ & bit) put(',');
    items_ = static_cast<uint16_t>(items_ | bit);
  }

  bool beforeValue() {
    if (failed()) return false;
    if (depth_ == 0) {
      if (rootDone_) {
        misuse_ = true;
        return false;
      }
      return true;
    }
    if (!isArray(static_cast<uint8_t>(depth_ - 1))) {
      if (!afterKey_) {
        misuse_ = true;
        return false;
      }
      afterKey_ = false;  // 逗号在 key() 里已经写过
      return true;
    }
    separator();
    return true;
  }

  JsonWriter& afterValue() {
    if (depth_ == 0) rootDone_ = true;
    return *this;
  }

  JsonWriter& open(char c, bool array) {
    if (!beforeValue()) return *this;
    if (depth_ >= kMaxDepth) return misuse();
    put(c);
    const uint16_t bit = static_cast<uint16_t>(1u << depth_);
    arrays_ = static_cast<uint16_t>(array ? (arrays_ | bit) : (arrays_ & ~bit));
    items_ = static_cast<uint16_t>(items_ & ~bit);
    ++depth_;
    return *this;
  }

  template <typename S, typename U>
  JsonWriter& signedValue(S v) {
    if (!beforeValue()) return *this;
    char tmp[21];
    size_t n = 0;
    U mag = static_cast<U>(v);
    if (v < 0) {
      tmp[n++] = '-';
      mag = static_cast<U>(static_cast<U>(0) - mag);
    }
    n += detail::writeDecimal(tmp + n, mag);
    putRaw(tmp, n);
    return afterValue();
  }

  template <typename U>
  JsonWriter& unsignedValue(U v) {
    if (!beforeValue()) return *this;
    char tmp[20];
    putRaw(tmp, detail::writeDecimal(tmp, v));
    return afterValue();
  }

  void put(char c) {
    if (overflow_) return;
    if (len_ + 1 >= cap_) {
      overflow_ = true;
      return;
    }
    buf_[len_++] = c;
    buf_[len_] = '\0';
  }

  void putRaw(const char* s, size_t n) {
    for (size_t i = 0; i < n; ++i) put(s[i]);
  }

  void putString(const char* s) {
    static const char kHex[] = "0123456789abcdef";
    put('"');
    for (; *s != '\0'; ++s) {
      const unsigned char c = static_cast<unsigned char>(*s);
      switch (c) {
        case '"':
          putRaw("\\\"", 2);
          break;
        case '\\':
          putRaw("\\\\", 2);
          break;
        case '\n':
          putRaw("\\n", 2);
          break;
        case '\r':
          putRaw("\\r", 2);
          break;
        case '\t':
          putRaw("\\t", 2);
          break;
        default:
          if (c < 0x20) {
            putRaw("\\u00", 4);
            put(kHex[c >> 4]);
            put(kHex[c & 0x0F]);
          } else {
            put(static_cast<char>(c));
          }
      }
    }
    put('"');
  }

  char* buf_;
  size_t cap_;
  size_t len_ = 0;
  uint8_t depth_ = 0;
  uint16_t arrays_ = 0;  // 第 i 位：第 i 层是数组
  uint16_t items_ = 0;   // 第 i 位：第 i 层已经有元素
  bool afterKey_ = false;
  bool rootDone_ = false;
  bool overflow_ = false;
  bool misuse_ = false;
};

// 自带 N 字节缓冲区的 JsonWriter（含结尾 '\0'，最多写 N-1 个字符）。不能复制：复制出来的对象会指向原来的缓冲区。
template <size_t N>
class JsonBuffer : public JsonWriter {
  static_assert(N >= 2, "JsonBuffer 缓冲区至少 2 字节");

 public:
  JsonBuffer() : JsonWriter(storage_, N) {}
  JsonBuffer(const JsonBuffer&) = delete;
  JsonBuffer& operator=(const JsonBuffer&) = delete;

 private:
  char storage_[N];
};

}  // namespace wyvern
