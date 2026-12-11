#pragma once
// 带缓冲的文本输出：JSON、CSV、Prometheus 指标都用它拼。
// Sink 只需提供 write(const char*, size_t)；网页接口用分块发送，MQTT 用定长缓冲区。
// 不依赖 Arduino 和 printf（各平台对 %f 的支持不一致），可在电脑上测试。

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace env {

// 定点格式化浮点数，返回写入的字符数。out 至少 24 字节。超出 ±1e12 的值按 0 处理。
inline size_t formatFixed(char* out, float x, uint8_t decimals) {
  static const uint32_t kPow10[] = {1, 10, 100, 1000, 10000};
  if (decimals > 4) decimals = 4;
  double v = x;
  if (!(v > -1e12 && v < 1e12)) v = 0;
  const bool neg = v < 0;
  if (neg) v = -v;
  const uint64_t scaled = static_cast<uint64_t>(v * kPow10[decimals] + 0.5);
  uint64_t ip = scaled / kPow10[decimals];
  uint32_t fp = static_cast<uint32_t>(scaled % kPow10[decimals]);

  char tmp[24];
  size_t n = 0;
  do {
    tmp[n++] = static_cast<char>('0' + ip % 10);
    ip /= 10;
  } while (ip > 0);

  size_t len = 0;
  if (neg && scaled != 0) out[len++] = '-';  // 不输出 "-0.0"
  while (n > 0) out[len++] = tmp[--n];
  if (decimals > 0) {
    out[len++] = '.';
    for (int i = decimals - 1; i >= 0; --i) {
      out[len + i] = static_cast<char>('0' + fp % 10);
      fp /= 10;
    }
    len += decimals;
  }
  out[len] = '\0';
  return len;
}

template <class Sink>
class TextOut {
 public:
  explicit TextOut(Sink& sink) : sink_(sink) {}
  ~TextOut() { flush(); }
  TextOut(const TextOut&) = delete;
  TextOut& operator=(const TextOut&) = delete;

  TextOut& raw(const char* s) { return raw(s, strlen(s)); }

  TextOut& raw(const char* s, size_t n) {
    while (n > 0) {
      if (len_ == sizeof(buf_)) flush();
      const size_t room = sizeof(buf_) - len_;
      const size_t take = n < room ? n : room;
      memcpy(buf_ + len_, s, take);
      len_ += take;
      s += take;
      n -= take;
    }
    return *this;
  }

  TextOut& ch(char c) { return raw(&c, 1); }

  TextOut& u32(uint32_t v) {
    char tmp[12];
    size_t n = 0;
    do {
      tmp[n++] = static_cast<char>('0' + v % 10);
      v /= 10;
    } while (v > 0);
    char out[12];
    for (size_t i = 0; i < n; ++i) out[i] = tmp[n - 1 - i];
    return raw(out, n);
  }

  TextOut& i32(int32_t v) {
    if (v < 0) {
      ch('-');
      return u32(static_cast<uint32_t>(-(static_cast<int64_t>(v))));
    }
    return u32(static_cast<uint32_t>(v));
  }

  // 数值；NAN 输出 missing（JSON 用 "null"，CSV 用 ""）
  TextOut& num(float x, uint8_t decimals, const char* missing = "null") {
    if (isnan(x)) return raw(missing);
    char tmp[24];
    return raw(tmp, formatFixed(tmp, x, decimals));
  }

  // 带引号的 JSON 字符串，转义引号、反斜杠和控制字符
  TextOut& str(const char* s) {
    ch('"');
    for (; *s; ++s) {
      const unsigned char c = static_cast<unsigned char>(*s);
      if (c == '"' || c == '\\') {
        ch('\\');
        ch(static_cast<char>(c));
      } else if (c < 0x20) {
        static const char kHex[] = "0123456789abcdef";
        const char esc[6] = {'\\', 'u', '0', '0', kHex[c >> 4], kHex[c & 0xF]};
        raw(esc, sizeof(esc));
      } else {
        ch(static_cast<char>(c));
      }
    }
    return ch('"');
  }

  // JSON 对象里的 "key":
  TextOut& key(const char* k) {
    str(k);
    return ch(':');
  }

  void flush() {
    if (len_ > 0) sink_.write(buf_, len_);
    len_ = 0;
  }

 private:
  Sink& sink_;
  char buf_[256];
  size_t len_ = 0;
};

// 写进定长 char 数组；写不下时记 overflow，内容截断但始终以 '\0' 结尾
struct BufferSink {
  BufferSink(char* b, size_t c) : buf(b), cap(c) {
    if (cap > 0) buf[0] = '\0';
  }
  void write(const char* s, size_t n) {
    if (cap == 0) {
      overflow = overflow || n > 0;
      return;
    }
    const size_t room = cap - 1 - len;
    const size_t take = n < room ? n : room;
    memcpy(buf + len, s, take);
    len += take;
    buf[len] = '\0';
    if (take < n) overflow = true;
  }
  char* buf;
  size_t cap;
  size_t len = 0;
  bool overflow = false;
};

}  // namespace env
