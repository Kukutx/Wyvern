#pragma once
// 分级日志与限频。不依赖 Arduino：输出对象只要有 print(const char*)（Serial、WiFiClient、测试里的假对象都行）。
//
//   wyvern::Logger<Print> logger(Serial, wyvern::LogLevel::Info);  // Arduino 下默认用 millis() 打时间戳
//   logger.info("wifi", "已连接，IP %s", ip);       // [  12.345] I wifi: 已连接，IP 192.168.1.8
//   logger.debug("pid", "err=%d", err);              // 级别低于 Info，不输出，也不做格式化
//
// 格式化用 vsnprintf，单条超过缓冲区（默认 128 字节）的部分截掉。AVR（Uno 等）的 printf 不支持 %f，
// 浮点数先用 formatFixed（wyvern_json.h）转成文本，再用 %s 打。
//
// Arduino 下格式串可以写成 F("...")：AVR、ESP8266 上字符串留在闪存里，不占 RAM（Uno 只有 2KB，
// 一句中文日志就是几十字节）。代价是编译器不再检查这种格式串和参数是否匹配。
//   logger.warn("cfg", F("没有可用的存储，设置不会保存"));
//
// RateLimiter 用来压住刷屏的消息：同一类消息每 periodMs 最多放行一次，并记下中间省略了多少条。

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#if defined(ARDUINO)
#include <Arduino.h>
#endif

// 让编译器检查 printf 格式串和参数是否匹配。用在成员函数上时隐含的 this 算第 1 个参数
#if defined(__GNUC__)
#define WYVERN_PRINTF_FMT(fmtIndex, firstArg) __attribute__((format(printf, fmtIndex, firstArg)))
#else
#define WYVERN_PRINTF_FMT(fmtIndex, firstArg)
#endif

namespace wyvern {

typedef uint32_t (*ClockMsFn)();

#if defined(ARDUINO)
// 各核心 millis() 的返回类型不一样（unsigned long / uint32_t，ESP32 2.x 上两者还不是同一类型），
// 函数指针不能混用，统一包一层
inline uint32_t clockMs() { return static_cast<uint32_t>(millis()); }
inline ClockMsFn defaultLogClock() { return clockMs; }
#else
inline ClockMsFn defaultLogClock() { return nullptr; }
#endif

enum class LogLevel : uint8_t { Error, Warn, Info, Debug, Off };

inline char logLevelLetter(LogLevel l) {
  switch (l) {
    case LogLevel::Error:
      return 'E';
    case LogLevel::Warn:
      return 'W';
    case LogLevel::Info:
      return 'I';
    case LogLevel::Debug:
      return 'D';
    default:
      return '?';
  }
}

// 分级日志。Out：输出对象类型（Arduino 上用 Print，Serial、WiFiClient 都是它的子类）；N：单条缓冲区字节数（栈上）
template <class Out, size_t N = 128>
class Logger {
  static_assert(N >= 32, "日志缓冲区至少 32 字节");

 public:
  // clock：返回毫秒数的函数，用于时间戳。Arduino 下默认是 wyvern::clockMs（即 millis()），电脑上默认不打；
  // 传 nullptr 不打时间戳
  explicit Logger(Out& out, LogLevel level = LogLevel::Info, ClockMsFn clock = defaultLogClock())
      : out_(out), level_(level), clock_(clock) {}

  void setLevel(LogLevel level) { level_ = level; }
  LogLevel level() const { return level_; }
  bool enabled(LogLevel l) const { return level_ != LogLevel::Off && l <= level_; }

  // 按 printf 格式写一条日志，自动加时间戳、级别字母、tag 和换行；级别不够时直接返回，不做格式化
  WYVERN_PRINTF_FMT(3, 4) void error(const char* tag, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vlog(LogLevel::Error, tag, fmt, ap);
    va_end(ap);
  }
  WYVERN_PRINTF_FMT(3, 4) void warn(const char* tag, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vlog(LogLevel::Warn, tag, fmt, ap);
    va_end(ap);
  }
  WYVERN_PRINTF_FMT(3, 4) void info(const char* tag, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vlog(LogLevel::Info, tag, fmt, ap);
    va_end(ap);
  }
  WYVERN_PRINTF_FMT(3, 4) void debug(const char* tag, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vlog(LogLevel::Debug, tag, fmt, ap);
    va_end(ap);
  }

  // 已有 va_list 时用它（例如自己再包一层可变参数函数）
  void vlog(LogLevel l, const char* tag, const char* fmt, va_list ap) {
    if (!enabled(l)) return;
    char buf[N];
    size_t n = prefix(buf, l, tag);
    advance(n, vsnprintf(buf + n, N - n, fmt, ap));
    out_.print(buf);
    out_.print("\r\n");
  }

#if defined(ARDUINO)
  // 格式串放在闪存里的版本：logger.info("tag", F("...%d"), v)
  void error(const char* tag, const __FlashStringHelper* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vlog(LogLevel::Error, tag, fmt, ap);
    va_end(ap);
  }
  void warn(const char* tag, const __FlashStringHelper* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vlog(LogLevel::Warn, tag, fmt, ap);
    va_end(ap);
  }
  void info(const char* tag, const __FlashStringHelper* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vlog(LogLevel::Info, tag, fmt, ap);
    va_end(ap);
  }
  void debug(const char* tag, const __FlashStringHelper* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vlog(LogLevel::Debug, tag, fmt, ap);
    va_end(ap);
  }

  void vlog(LogLevel l, const char* tag, const __FlashStringHelper* fmt, va_list ap) {
    if (!enabled(l)) return;
    char buf[N];
    size_t n = prefix(buf, l, tag);
    const char* f = reinterpret_cast<const char*>(fmt);
#if defined(__AVR__) || defined(ARDUINO_ARCH_ESP8266)
    advance(n, vsnprintf_P(buf + n, N - n, f, ap));  // 闪存要按专门的方式读
#else
    advance(n, vsnprintf(buf + n, N - n, f, ap));  // 其他平台的闪存直接映射在地址空间里
#endif
    out_.print(buf);
    out_.print("\r\n");
  }
#endif

 private:
  // 时间戳、级别字母和 tag，返回写了多少字节
  size_t prefix(char* buf, LogLevel l, const char* tag) const {
    size_t n = 0;
    if (clock_ != nullptr) {
      uint32_t ms = clock_();
      n = advance(n, snprintf(buf, N, "[%5lu.%03u] ", static_cast<unsigned long>(ms / 1000u),
                              static_cast<unsigned>(ms % 1000u)));
    }
    return advance(n, snprintf(buf + n, N - n, "%c %s: ", logLevelLetter(l), tag ? tag : "-"));
  }

  // snprintf 返回“本该写入”的长度，可能超过剩余空间；这里截到缓冲区末尾
  static size_t advance(size_t n, int written) {
    if (written <= 0) return n;
    size_t end = n + static_cast<size_t>(written);
    return end < N ? end : N - 1;
  }

  Out& out_;
  LogLevel level_;
  ClockMsFn clock_;
};

// 限频：同一类消息每 periodMs 最多放行一次
class RateLimiter {
 public:
  explicit RateLimiter(uint32_t periodMs) : period_(periodMs) {}

  // 放行时返回 true；被压住的次数累计到 suppressed()，放行后清零前可以先读出来打印
  bool allow(uint32_t now) {
    if (started_ && now - last_ < period_) {
      if (suppressed_ < 0xFFFFu) suppressed_++;
      return false;
    }
    started_ = true;
    last_ = now;
    lastSuppressed_ = suppressed_;
    suppressed_ = 0;
    return true;
  }

  // 上一次放行之前被压住了多少条
  uint16_t suppressed() const { return lastSuppressed_; }

 private:
  uint32_t period_;
  uint32_t last_ = 0;
  uint16_t suppressed_ = 0;
  uint16_t lastSuppressed_ = 0;
  bool started_ = false;
};

}  // namespace wyvern
