#pragma once
// 纯逻辑：不依赖 Arduino.h，可以在电脑上做单元测试（pio test -e native）。
// 和硬件打交道的代码放在 .ino 里，能抽出来的判断、计算、解析都放到这类头文件。

#include <stddef.h>
#include <stdint.h>

namespace app {

enum class Cmd : uint8_t {
  None,
  Help,
  Status,
  Nodes,        // 网关：列出收到过的节点
  RoleNode,     // role node
  RoleGateway,  // role gateway
  SetId,        // id 1..65534
  Forget,       // forget 1..65534：网关忘掉某个节点的序号
  Send,         // 节点：立即发一包（仍受占空比限制）
  Replay,       // 节点：把上一包原样再发一次，用来检查网关的防重放
  BadArgs,      // 命令认识，参数不对
  Unknown,
};

struct Command {
  Cmd cmd;
  uint16_t value;  // SetId、Forget 的节点号
};

const uint16_t kMaxNodeId = 65534;

inline char lower(char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; }

inline bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

// 比较 s[0..n) 和 word（大小写不敏感，word 为小写）
inline bool equalsWord(const char* s, size_t n, const char* word) {
  size_t i = 0;
  for (; i < n && word[i] != '\0'; ++i) {
    if (lower(s[i]) != word[i]) return false;
  }
  return i == n && word[i] == '\0';
}

// s[0..n) 是 1..max 之间的十进制整数（最多 5 位，不带符号）
inline bool parseUnsigned(const char* s, size_t n, uint32_t max, uint32_t& out) {
  if (n == 0 || n > 5) return false;
  uint32_t v = 0;
  for (size_t i = 0; i < n; ++i) {
    if (s[i] < '0' || s[i] > '9') return false;
    v = v * 10 + static_cast<uint32_t>(s[i] - '0');
  }
  if (v == 0 || v > max) return false;
  out = v;
  return true;
}

// 把一行串口输入解析成命令：大小写不敏感，多余空白忽略。空行返回 None。
inline Command parseCommand(const char* line) {
  const char* words[3] = {nullptr, nullptr, nullptr};
  size_t lens[3] = {0, 0, 0};
  size_t count = 0;
  Command r = {Cmd::None, 0};
  const char* p = line;
  while (*p != '\0') {
    while (isSpace(*p)) ++p;
    if (*p == '\0') break;
    if (count == 3) {
      r.cmd = Cmd::Unknown;  // 参数太多
      return r;
    }
    words[count] = p;
    while (*p != '\0' && !isSpace(*p)) ++p;
    lens[count] = static_cast<size_t>(p - words[count]);
    ++count;
  }
  if (count == 0) return r;
  const char* w = words[0];
  const size_t n = lens[0];
  struct Simple {
    const char* word;
    Cmd cmd;
  };
  static const Simple kSimple[] = {{"help", Cmd::Help}, {"?", Cmd::Help}, {"status", Cmd::Status},
                                   {"nodes", Cmd::Nodes}, {"send", Cmd::Send}, {"replay", Cmd::Replay}};
  for (const Simple& s : kSimple) {
    if (equalsWord(w, n, s.word)) {
      r.cmd = count == 1 ? s.cmd : Cmd::BadArgs;
      return r;
    }
  }
  if (equalsWord(w, n, "role")) {
    r.cmd = Cmd::BadArgs;
    if (count == 2 && equalsWord(words[1], lens[1], "node")) r.cmd = Cmd::RoleNode;
    if (count == 2 && equalsWord(words[1], lens[1], "gateway")) r.cmd = Cmd::RoleGateway;
    return r;
  }
  const bool isId = equalsWord(w, n, "id");
  if (isId || equalsWord(w, n, "forget")) {
    uint32_t v = 0;
    r.cmd = Cmd::BadArgs;
    if (count == 2 && parseUnsigned(words[1], lens[1], kMaxNodeId, v)) {
      r.cmd = isId ? Cmd::SetId : Cmd::Forget;
      r.value = static_cast<uint16_t>(v);
    }
    return r;
  }
  r.cmd = Cmd::Unknown;
  return r;
}

// 行缓冲：逐字节喂入，遇到 \n 或 \r 时返回 true，此时 line() 是完整的一行。
// 超过 N-1 个字符的行整行丢弃，避免把半截命令当成完整命令执行。
template <size_t N>
class LineBuffer {
  static_assert(N >= 2, "LineBuffer 至少要能放下一个字符和结尾的 \\0");

 public:
  bool feed(char c) {
    if (c == '\n' || c == '\r') {
      if (len_ == 0 && !overflow_) return false;  // 空行，或 \r\n 的第二个字符：保留上一行内容
      const bool complete = !overflow_;
      buf_[len_] = '\0';
      len_ = 0;
      overflow_ = false;
      return complete;
    }
    if (len_ < N - 1) {
      buf_[len_++] = c;
    } else {
      overflow_ = true;
    }
    return false;
  }

  const char* line() const { return buf_; }

 private:
  char buf_[N] = {};
  size_t len_ = 0;
  bool overflow_ = false;
};

// 状态灯：正常时每 period 毫秒短闪一次（心跳）；activity 为 true 时常亮（正在收发）。
inline bool ledOn(uint32_t now, bool activity, uint32_t period, uint32_t onTime) {
  if (activity) return true;
  return period > 0 && (now % period) < onTime;
}

// 开机以来的秒数。millis() 约 49.7 天回绕一次，直接除以 1000 会归零；这里按整秒累加，
// 只要每 49 天内至少调用一次 update()（在 loop 里每圈调用）就一直正确。
class Uptime {
 public:
  uint32_t update(uint32_t now) {
    const uint32_t kSecond = 1000;
    const uint32_t d = now - last_;
    if (d >= kSecond) {  // 满 1 秒才做一次除法，余下的毫秒留到下次
      const uint32_t k = d / kSecond;
      seconds_ += k;
      last_ += k * kSecond;
    }
    return seconds_;
  }
  uint32_t seconds() const { return seconds_; }

 private:
  uint32_t last_ = 0;
  uint32_t seconds_ = 0;
};

}  // namespace app
