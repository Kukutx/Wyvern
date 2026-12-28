#pragma once
// 纯逻辑：不依赖 Arduino.h，可以在电脑上做单元测试（pio test -e native）。
// 和硬件打交道的代码放在 .ino 里，能抽出来的判断、计算、解析都放到这类头文件。
// 按行读串口、拆词、开机秒数用共享库 libraries/Wyvern 里的。

#include <stddef.h>
#include <stdint.h>
#include <wyvern_text.h>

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
  wyvern::Word w[3];
  const size_t count = wyvern::splitWords(line, w, 3);
  Command r = {Cmd::None, 0};
  if (count > 3) {
    r.cmd = Cmd::Unknown;  // 参数太多
    return r;
  }
  if (count == 0) return r;
  struct Simple {
    const char* word;
    Cmd cmd;
  };
  static const Simple kSimple[] = {{"help", Cmd::Help}, {"?", Cmd::Help}, {"status", Cmd::Status},
                                   {"nodes", Cmd::Nodes}, {"send", Cmd::Send}, {"replay", Cmd::Replay}};
  for (const Simple& s : kSimple) {
    if (w[0].is(s.word)) {
      r.cmd = count == 1 ? s.cmd : Cmd::BadArgs;
      return r;
    }
  }
  if (w[0].is("role")) {
    r.cmd = Cmd::BadArgs;
    if (count == 2 && w[1].is("node")) r.cmd = Cmd::RoleNode;
    if (count == 2 && w[1].is("gateway")) r.cmd = Cmd::RoleGateway;
    return r;
  }
  const bool isId = w[0].is("id");
  if (isId || w[0].is("forget")) {
    uint32_t v = 0;
    r.cmd = Cmd::BadArgs;
    if (count == 2 && parseUnsigned(w[1].p, w[1].n, kMaxNodeId, v)) {
      r.cmd = isId ? Cmd::SetId : Cmd::Forget;
      r.value = static_cast<uint16_t>(v);
    }
    return r;
  }
  r.cmd = Cmd::Unknown;
  return r;
}

// 状态灯：正常时每 period 毫秒短闪一次（心跳）；activity 为 true 时常亮（正在收发）。
inline bool ledOn(uint32_t now, bool activity, uint32_t period, uint32_t onTime) {
  if (activity) return true;
  return period > 0 && (now % period) < onTime;
}

}  // namespace app
