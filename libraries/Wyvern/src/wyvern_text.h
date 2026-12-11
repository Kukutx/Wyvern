#pragma once
// 文本指令：按行读取串口等字符流（LineReader），解析逗号分隔的整数（parseInts）。
// 不依赖 Arduino：LineReader::poll 接受任何有 available()/read() 的对象（Serial、WiFiClient……）。

#include <errno.h>
#include <limits.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

namespace wyvern {

// 定长缓冲区按行读取，不用 String，不分配堆内存。
// 支持 \n、\r、\r\n 结尾；超长的行整行丢弃并置 overflowed()，不会把半截当成指令。
template <size_t N>
class LineReader {
  static_assert(N >= 2, "LineReader 缓冲区至少 2 字节");

 public:
  // 喂一个字符；凑满一行时返回 true，此时用 line() 取（不含换行）
  bool feed(char c) {
    if (c == '\n' || c == '\r') {
      bool complete = len_ > 0 && !overflow_;
      buf_[complete ? len_ : 0] = '\0';
      if (len_ > 0 || overflow_) lastOverflow_ = overflow_;  // "\r\n" 的第二个换行不覆盖标志
      len_ = 0;
      overflow_ = false;
      return complete;
    }
    if (overflow_) return false;
    if (len_ < N - 1) {
      buf_[len_++] = c;
    } else {
      overflow_ = true;
    }
    return false;
  }

  // 读到一整行就返回 true（其余字符留给下次）；没有完整的行返回 false
  template <class Stream>
  bool poll(Stream& s) {
    while (s.available() > 0) {
      int c = s.read();
      if (c < 0) break;
      if (feed(static_cast<char>(c))) return true;
    }
    return false;
  }

  const char* line() const { return buf_; }
  // 可写版本：下一次 feed / poll 之前有效，CommandLine::dispatch 可以直接在上面就地拆分
  char* line() { return buf_; }
  // 上一行是否因超长被丢弃
  bool overflowed() const { return lastOverflow_; }

 private:
  char buf_[N] = {};
  size_t len_ = 0;
  bool overflow_ = false;
  bool lastOverflow_ = false;
};

// 解析 "0, 100,70,1" 这类以 sep 分隔的十进制整数，写入 out。
// 返回解析到的个数；格式不对（空字段、非数字、超过 maxCount 个、数值超出 int 范围）返回 -1。
inline int parseInts(const char* s, int* out, int maxCount, char sep = ',') {
  if (s == NULL || out == NULL || maxCount <= 0) return -1;
  int n = 0;
  for (;;) {
    while ((*s == ' ' || *s == '\t') && *s != sep) s++;
    if (*s == '\0' && n == 0) return 0;
    char* end = NULL;
    errno = 0;
    long v = strtol(s, &end, 10);
    if (end == s || errno == ERANGE) return -1;
#if LONG_MAX > INT_MAX
    if (v > INT_MAX || v < INT_MIN) return -1;
#endif
    if (n >= maxCount) return -1;
    out[n++] = static_cast<int>(v);
    s = end;
    while ((*s == ' ' || *s == '\t') && *s != sep) s++;  // 分隔符本身是空格时不当作填充跳过
    if (*s == '\0') return n;
    if (*s != sep) return -1;
    s++;
  }
}

}  // namespace wyvern
