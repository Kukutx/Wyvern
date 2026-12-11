#pragma once
// 链路层的纯逻辑：序号分配（重启后不回退）、网关的防重放和丢包统计、占空比限制。
// 不依赖 Arduino.h，可以在电脑上做单元测试。

#include <stddef.h>
#include <stdint.h>

namespace lora {

// ---------- 序号 ----------
// 网关只收序号比上次大的包，所以节点重启后序号不能从 0 重来。每发一包都写一次闪存太费，
// 这里一次预留 kBlock 个：开机时把“已预留到哪”往后推 kBlock 存起来，用完这一段再推。
// 断电最多浪费一段序号，闪存每 kBlock 包才写一次。
class SeqAllocator {
 public:
  static const uint32_t kBlock = 64;

  // stored：闪存里存的预留上限（没存过时传 0）。返回要立即写回闪存的新上限。
  uint32_t begin(uint32_t stored) {
    next_ = stored;
    reserved_ = stored + kBlock;
    return reserved_;
  }

  // 取下一个序号。persist 为 true 时，调用方要把 reserved() 写回闪存（在发出这一包之前）。
  uint32_t take(bool& persist) {
    persist = false;
    if (next_ >= reserved_) {
      reserved_ = next_ + kBlock;
      persist = true;
    }
    return next_++;
  }

  uint32_t peek() const { return next_; }
  uint32_t reserved() const { return reserved_; }

 private:
  uint32_t next_ = 0;
  uint32_t reserved_ = 0;
};

// ---------- 防重放 ----------
enum class Verdict : uint8_t { First, Ok, Duplicate, Old };

inline const char* verdictName(Verdict v) {
  switch (v) {
    case Verdict::First:
      return "first";
    case Verdict::Ok:
      return "ok";
    case Verdict::Duplicate:
      return "duplicate";
    case Verdict::Old:
    default:
      return "old";
  }
}

struct NodeStats {
  uint16_t node = 0;
  bool used = false;
  uint32_t lastSeq = 0;
  uint32_t received = 0;
  uint32_t lost = 0;      // 序号跳过的个数
  uint32_t rejected = 0;  // 重复或过期
  uint32_t lastSeenMs = 0;
  float lastRssi = 0.0f;
  float lastSnr = 0.0f;
};

// 记住最多 N 个节点的最后序号。序号必须严格递增：等于是重复（多径或重发），小于是重放或节点存储坏了。
// 表满时挤掉最久没出现的节点。
template <size_t N>
class ReplayGuard {
 public:
  // 只有 First 和 Ok 才应该接受这个包。lostOut 是这次发现的丢包数。
  Verdict check(uint16_t node, uint32_t seq, uint32_t nowMs, uint32_t& lostOut) {
    lostOut = 0;
    NodeStats* s = find(node);
    if (s == nullptr) {
      s = slotFor(nowMs);
      *s = NodeStats();
      s->used = true;
      s->node = node;
      s->lastSeq = seq;
      s->received = 1;
      s->lastSeenMs = nowMs;
      return Verdict::First;
    }
    if (seq == s->lastSeq) {
      ++s->rejected;
      return Verdict::Duplicate;
    }
    if (seq < s->lastSeq) {
      ++s->rejected;
      return Verdict::Old;
    }
    lostOut = seq - s->lastSeq - 1;
    s->lost += lostOut;
    s->lastSeq = seq;
    ++s->received;
    s->lastSeenMs = nowMs;
    return Verdict::Ok;
  }

  void noteSignal(uint16_t node, float rssi, float snr) {
    NodeStats* s = find(node);
    if (s != nullptr) {
      s->lastRssi = rssi;
      s->lastSnr = snr;
    }
  }

  // 忘掉一个节点（节点换了或闪存被清过，序号从头开始时用）。没有这个节点返回 false。
  bool forget(uint16_t node) {
    NodeStats* s = find(node);
    if (s == nullptr) return false;
    *s = NodeStats();
    return true;
  }

  NodeStats* find(uint16_t node) {
    for (size_t i = 0; i < N; ++i) {
      if (table_[i].used && table_[i].node == node) return &table_[i];
    }
    return nullptr;
  }

  const NodeStats& at(size_t i) const { return table_[i]; }
  static size_t capacity() { return N; }

 private:
  NodeStats* slotFor(uint32_t nowMs) {
    NodeStats* oldest = &table_[0];
    for (size_t i = 0; i < N; ++i) {
      if (!table_[i].used) return &table_[i];
      if (nowMs - table_[i].lastSeenMs > nowMs - oldest->lastSeenMs) oldest = &table_[i];
    }
    return oldest;
  }

  NodeStats table_[N];
};

// ---------- 占空比 ----------
// 欧盟 868 MHz 的 g1 子频段（868.0–868.6 MHz）要求发射时间不超过 1%。做法和 LoRaWAN 一样：
// 发一包占用 t 毫秒，之后至少静默 t × (100 / 百分比 − 1) 毫秒。percent 为 0 表示不限（比如美国 915 MHz）。
class DutyCycle {
 public:
  explicit DutyCycle(uint8_t percent) : percent_(percent) {}

  void onSent(uint32_t now, uint32_t airtimeMs) {
    sinceMs_ = now;
    // 从开始发送算起要等 t × 100 / 百分比（向上取整）
    waitMs_ = percent_ == 0 || percent_ >= 100 ? 0 : (airtimeMs * 100U + percent_ - 1U) / percent_;
    used_ = true;
  }

  bool ready(uint32_t now) const { return !used_ || now - sinceMs_ >= waitMs_; }

  // 还要等多少毫秒
  uint32_t waitLeft(uint32_t now) const {
    if (ready(now)) return 0;
    return waitMs_ - (now - sinceMs_);
  }

 private:
  uint8_t percent_;
  bool used_ = false;
  uint32_t sinceMs_ = 0;
  uint32_t waitMs_ = 0;  // 从开始发送算起，到下一次可以发送
};

}  // namespace lora
