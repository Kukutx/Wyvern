#pragma once
// 节点的纯逻辑：重试退避、传感器健康、按时间桶记录历史、节点 ID、串口命令。
// 时间都由调用方传入（毫秒，可回绕），不依赖 Arduino，可在电脑上测试。
// 计时一律用“从某时刻起经过了多久”（now - since），不存绝对截止点：后者用有符号差值判断，
// 隔 24.8 天以上才检查时会把“早就到了”当成“还没到”。

#include <ctype.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "history.h"

namespace env {

// 指数退避：失败一次，下次尝试的间隔翻倍，直到上限；成功后复位
class Backoff {
 public:
  Backoff(uint32_t minMs, uint32_t maxMs) : min_(minMs), max_(maxMs), delay_(minMs) {}

  bool due(uint32_t now) const { return !waiting_ || now - since_ >= lastWait_; }

  void fail(uint32_t now) {
    since_ = now;
    waiting_ = true;
    lastWait_ = delay_;
    delay_ = delay_ > max_ / 2 ? max_ : delay_ * 2;
  }

  void reset() {
    delay_ = min_;
    waiting_ = false;
  }

  // 最近一次失败后要等的时间（用于日志）
  uint32_t waitMs() const { return lastWait_; }
  // 再失败一次时要等的时间
  uint32_t nextDelayMs() const { return delay_; }

 private:
  uint32_t min_;
  uint32_t max_;
  uint32_t delay_;
  uint32_t since_ = 0;
  uint32_t lastWait_ = 0;
  bool waiting_ = false;
};

// 连续失败 limit 次判为故障，一次成功即恢复
class Health {
 public:
  explicit Health(uint8_t limit) : limit_(limit) {}

  void success() { fails_ = 0; }

  void failure() {
    if (fails_ < 255) ++fails_;
    ++total_;
  }

  bool ok() const { return fails_ < limit_; }
  uint8_t consecutiveFailures() const { return fails_; }
  uint32_t totalFailures() const { return total_; }

 private:
  uint8_t limit_;
  uint8_t fails_ = 0;
  uint32_t total_ = 0;
};

// 把读数按固定时长分桶取平均，存进环形缓冲区。没有读数的桶记为缺失（图上是断点）。
template <size_t N>
class Recorder {
 public:
  explicit Recorder(uint32_t bucketMs) : bucketMs_(bucketMs) {}

  void add(uint32_t now, const Sample& s) {
    tick(now);
    acc_.add(s);
  }

  // 关闭所有已经到期的桶。长时间没调用时，中间缺的桶按缺失补上；
  // 缺的超过一整圈时，当前桶的读数已经比整段历史还旧，不再写入。
  void tick(uint32_t now) {
    if (!started_) {
      started_ = true;
      bucketStart_ = now;
      return;
    }
    const uint32_t due = (now - bucketStart_) / bucketMs_;  // 到期的桶数
    if (due == 0) return;
    if (due <= N) ring_.push(acc_.empty() ? pack(emptySample()) : pack(acc_.mean()));
    const uint32_t gaps = due <= N ? due - 1 : static_cast<uint32_t>(N);
    for (uint32_t i = 0; i < gaps; ++i) ring_.push(pack(emptySample()));
    acc_.reset();
    bucketStart_ += due * bucketMs_;
    lastCloseMs_ = bucketStart_;
  }

  const Ring<N>& ring() const { return ring_; }
  uint32_t bucketMs() const { return bucketMs_; }

  // 最新一个桶关闭时（桶的结束时刻）的时间戳；还没有桶时为 0
  uint32_t lastCloseMs() const { return lastCloseMs_; }

  // 当前桶里已有的读数平均值（还没进历史）
  Sample pending() const { return acc_.mean(); }

 private:
  uint32_t bucketMs_;
  Ring<N> ring_;
  Accumulator acc_;
  uint32_t bucketStart_ = 0;
  uint32_t lastCloseMs_ = 0;
  bool started_ = false;
};

// 找板子：收到指令后让状态灯长亮短灭一段时间，好认出哪一块是哪一个节点。再收到一次就重新计时。
class Identify {
 public:
  explicit Identify(uint32_t forMs) : forMs_(forMs) {}

  void start(uint32_t now) {
    since_ = now;
    active_ = true;
  }

  // loop() 每轮调用：到时间就结束。不能只在用到时比较，millis() 回绕后会又变成“没到时间”。
  void tick(uint32_t now) {
    if (active_ && now - since_ >= forMs_) active_ = false;
  }

  bool active() const { return active_; }

 private:
  uint32_t forMs_;
  uint32_t since_ = 0;
  bool active_ = false;
};

// MQTT 指令的内容只认逐字节相同的一种写法。payload 不以 '\0' 结尾，长度由调用方给。
inline bool payloadIs(const uint8_t* payload, size_t n, const char* expected) {
  return n == strlen(expected) && memcmp(payload, expected, n) == 0;
}

// 状态灯：找板子时长亮短灭（每秒一次），优先于其他状态；传感器故障时均匀快闪（每秒 4 次）；
// 正常时短闪一下，已联网每 2 秒一次，未联网每 0.5 秒一次
inline bool statusLed(uint32_t now, bool sensorOk, bool online, bool identify = false) {
  if (identify) return now % 1000U < 800U;
  if (!sensorOk) return (now / 125U) % 2U == 0;
  const uint32_t period = online ? 2000U : 500U;
  return now % period < 60U;
}

// 节点 ID：名字转成小写字母、数字和连字符，再接 MAC 后 3 字节，如 "env-node-a1b2c3"。
// 用于 MQTT 主题、Home Assistant unique_id 和 mDNS 主机名。
inline void makeNodeId(char* out, size_t cap, const char* name, const uint8_t mac[6]) {
  if (cap == 0) return;
  static const char kHex[] = "0123456789abcdef";
  const size_t suffix = 7;  // "-" + 6 位十六进制
  size_t len = 0;
  bool lastDash = true;  // 去掉开头的连字符
  for (const char* p = name; *p && len + suffix + 1 < cap; ++p) {
    const char c = static_cast<char>(tolower(static_cast<unsigned char>(*p)));
    if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
      out[len++] = c;
      lastDash = false;
    } else if (!lastDash) {
      out[len++] = '-';
      lastDash = true;
    }
  }
  if (len > 0 && out[len - 1] == '-') --len;
  if (len == 0) {
    const char* fallback = "node";
    while (*fallback && len + suffix + 1 < cap) out[len++] = *fallback++;
  }
  const bool dash = len > 0;  // 名字一个字符都放不下时只留 MAC 后缀，不以连字符开头
  if (len + (dash ? suffix : suffix - 1) + 1 <= cap) {
    if (dash) out[len++] = '-';
    for (int i = 3; i < 6; ++i) {
      out[len++] = kHex[mac[i] >> 4];
      out[len++] = kHex[mac[i] & 0xF];
    }
  }
  out[len] = '\0';
}

// ---- 串口命令 ----

enum class Cmd : uint8_t { None, Help, Status, History, Net, Identify, Setup, Forget, Reboot, Unknown };

struct Command {
  Cmd cmd;
  long arg;  // history 的条数，没有写时为 -1
};

inline bool isBlank(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

// 解析一行命令，忽略大小写和首尾空白
inline Command parseCommand(const char* line) {
  while (isBlank(*line)) ++line;
  char word[12];
  size_t n = 0;
  while (*line && !isBlank(*line) && n + 1 < sizeof(word)) {
    word[n++] = static_cast<char>(tolower(static_cast<unsigned char>(*line++)));
  }
  word[n] = '\0';
  if (*line && !isBlank(*line)) return Command{Cmd::Unknown, -1};  // 单词太长
  while (isBlank(*line)) ++line;

  long arg = -1;
  if (*line) {
    char* end = nullptr;
    arg = strtol(line, &end, 10);
    if (end == line || arg < 0) return Command{Cmd::Unknown, -1};
    while (isBlank(*end)) ++end;
    if (*end) return Command{Cmd::Unknown, -1};
  }

  if (n == 0) return Command{Cmd::None, -1};
  if (strcmp(word, "help") == 0 || strcmp(word, "?") == 0) {
    return Command{arg < 0 ? Cmd::Help : Cmd::Unknown, -1};
  }
  if (strcmp(word, "history") == 0) return Command{Cmd::History, arg};
  if (arg >= 0) return Command{Cmd::Unknown, -1};
  if (strcmp(word, "status") == 0) return Command{Cmd::Status, -1};
  if (strcmp(word, "net") == 0 || strcmp(word, "wifi") == 0) return Command{Cmd::Net, -1};
  if (strcmp(word, "identify") == 0) return Command{Cmd::Identify, -1};
  if (strcmp(word, "setup") == 0) return Command{Cmd::Setup, -1};
  if (strcmp(word, "forget") == 0) return Command{Cmd::Forget, -1};
  if (strcmp(word, "reboot") == 0) return Command{Cmd::Reboot, -1};
  return Command{Cmd::Unknown, -1};
}

// 从串口逐字节拼一行。收到 \r 或 \n 时 feed() 返回 true，line() 是这一行。
// 超长的行整行丢弃（返回 true 但 overflowed() 为 true）。
template <size_t N>
class LineBuffer {
  static_assert(N >= 2, "LineBuffer 至少要 2 字节");

 public:
  bool feed(char c) {
    if (c == '\r' || c == '\n') {
      if (len_ == 0 && !overflow_) return false;  // 空行，或 \r\n 的第二个字符
      buf_[len_] = '\0';
      done_overflow_ = overflow_;
      len_ = 0;
      overflow_ = false;
      return true;
    }
    if (len_ + 1 < N) {
      buf_[len_++] = c;
    } else {
      overflow_ = true;
    }
    return false;
  }

  const char* line() const { return buf_; }
  bool overflowed() const { return done_overflow_; }

 private:
  char buf_[N] = {0};
  size_t len_ = 0;
  bool overflow_ = false;
  bool done_overflow_ = false;
};

}  // namespace env
