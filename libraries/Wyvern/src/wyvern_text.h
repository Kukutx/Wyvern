#pragma once
// 文本指令：按行读取串口等字符流（LineReader），把一行拆成词（splitWords），
// 解析逗号分隔的整数（parseInts）。
// 不依赖 Arduino：LineReader::poll 接受任何有 available()/read() 的对象（Serial、WiFiClient……）。
//
//   wyvern::LineReader<48> reader;
//   while (Serial.available() > 0) {
//     switch (reader.push(static_cast<char>(Serial.read()))) {
//       case wyvern::LineResult::Line: handle(reader.line()); break;
//       case wyvern::LineResult::TooLong: Serial.println(F("ERR line too long")); break;
//       default: break;
//     }
//   }
//
//   wyvern::Word w[3];                                // 指向原串，不复制
//   size_t n = wyvern::splitWords(line, w, 3);        // 多于 3 个词时返回 4
//   if (n == 2 && w[0].is("led") && w[1].is("on")) ...  // 忽略大小写

#include <errno.h>
#include <limits.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

namespace wyvern {

// LineReader::push 的结果
enum class LineResult : uint8_t {
  None,     // 这一行还没完（空行、"\r\n" 的第二个换行也是 None）
  Line,     // 凑满一行，用 line() 取
  TooLong,  // 一行结束了，但超过缓冲区，整行丢弃。可以借此回一句“太长”
};

// 定长缓冲区按行读取，不用 String，不分配堆内存。
// 支持 \n、\r、\r\n 结尾；超长的行整行丢弃并置 overflowed()，不会把半截当成指令。
template <size_t N>
class LineReader {
  static_assert(N >= 2, "LineReader 缓冲区至少 2 字节");

 public:
  // 喂一个字符，报告这一行是否结束、是否超长
  LineResult push(char c) {
    if (c == '\n' || c == '\r') {
      bool tooLong = overflow_;
      buf_[tooLong ? 0 : len_] = '\0';
      if (len_ == 0 && !tooLong) return LineResult::None;  // 空行，或 "\r\n" 的第二个换行：不覆盖标志
      lastOverflow_ = tooLong;
      len_ = 0;
      overflow_ = false;
      return tooLong ? LineResult::TooLong : LineResult::Line;
    }
    if (overflow_) return LineResult::None;
    if (len_ < N - 1) {
      buf_[len_++] = c;
    } else {
      overflow_ = true;
    }
    return LineResult::None;
  }

  // 喂一个字符；凑满一行时返回 true，此时用 line() 取（不含换行）。超长的行返回 false
  bool feed(char c) { return push(c) == LineResult::Line; }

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

namespace detail {

inline bool isDecimalDigit(char c) { return c >= '0' && c <= '9'; }

inline char asciiLower(char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; }

// splitWords 的分隔符：空格、制表符和换行（一行末尾残留的 \r 也当空白）
inline bool isWordSpace(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

// s 是否以十进制整数开头：可选正负号后紧跟数字。strtol 会自己跳过各种空白（含 \v、\f），
// 解析前先用它把关，空白在哪里算填充由调用方决定
inline bool startsWithInteger(const char* s) {
  if (*s == '+' || *s == '-') s++;
  return isDecimalDigit(*s);
}

// 整串是不是一个十进制数：[+-]数字，allowFraction 时还可以有小数和指数（1.5、.5、2.、1e-3）。
// 不接受空白、十六进制、inf、nan：各平台 strtod 对这些的支持不一致，先按文法检查，结果才一致
inline bool isDecimalNumber(const char* s, bool allowFraction) {
  if (*s == '+' || *s == '-') s++;
  bool digits = false;
  while (isDecimalDigit(*s)) {
    s++;
    digits = true;
  }
  if (allowFraction) {
    if (*s == '.') {
      s++;
      while (isDecimalDigit(*s)) {
        s++;
        digits = true;
      }
    }
    if (digits && (*s == 'e' || *s == 'E')) {
      s++;
      if (*s == '+' || *s == '-') s++;
      if (!isDecimalDigit(*s)) return false;
      while (isDecimalDigit(*s)) s++;
    }
  }
  return digits && *s == '\0';
}

}  // namespace detail

// 一行文字里的一个词：指向原串中的一段，不复制，也不以 '\0' 结尾（用 n 取长度）
struct Word {
  const char* p;
  size_t n;

  // 和 lowerWord 比较，忽略大小写（只认 ASCII 字母）。lowerWord 要全写成小写，否则永远不相等
  bool is(const char* lowerWord) const {
    size_t i = 0;
    for (; i < n && lowerWord[i] != '\0'; i++) {
      if (detail::asciiLower(p[i]) != lowerWord[i]) return false;
    }
    return i == n && lowerWord[i] == '\0';
  }
};

// 把 line 按空白（空格、制表符、\r、\n）拆成词，前 maxWords 个写入 out，不改动 line。
// 返回词数；词数超过 maxWords 时返回 maxWords + 1（out 里仍是前 maxWords 个），
// 调用方据此回“参数太多”，也能看第一个词决定报哪条命令的用法
inline size_t splitWords(const char* line, Word* out, size_t maxWords) {
  size_t count = 0;
  const char* s = line;
  while (*s != '\0') {
    while (detail::isWordSpace(*s)) s++;
    if (*s == '\0') break;
    if (count == maxWords) return maxWords + 1;
    out[count].p = s;
    while (*s != '\0' && !detail::isWordSpace(*s)) s++;
    out[count].n = static_cast<size_t>(s - out[count].p);
    count++;
  }
  return count;
}

// 解析 "0, 100,70,1" 这类以 sep 分隔的十进制整数，写入 out。
// 字段前后可以有空格或制表符（sep 本身是空格或制表符时，它只当分隔符）。
// 返回解析到的个数；格式不对（空字段、非数字、超过 maxCount 个、数值超出 int 范围）返回 -1。
inline int parseInts(const char* s, int* out, int maxCount, char sep = ',') {
  if (s == NULL || out == NULL || maxCount <= 0) return -1;
  int n = 0;
  for (;;) {
    while ((*s == ' ' || *s == '\t') && *s != sep) s++;
    if (*s == '\0' && n == 0) return 0;
    if (!detail::startsWithInteger(s)) return -1;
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
