// lora_link.h 的模糊测试（libFuzzer）：随机的开机、发送、收包、时间推进下，
// 序号永不回退、网关只接受严格递增的序号、占空比在任何一小时窗口里都不超过上限。
//
// 运行：python tools/native_fuzz.py projects/lora-link/firmware -k link --time 60

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "lora_link.h"

#define CHECK(cond)                                                       \
  do {                                                                    \
    if (!(cond)) {                                                        \
      fprintf(stderr, "%s:%d: 不变量不成立：%s\n", __FILE__, __LINE__, #cond); \
      abort();                                                            \
    }                                                                     \
  } while (0)

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  // 1. 序号：随机地“发一包”或“断电重启”，发出的序号严格递增，且都在闪存记录的预留范围内
  uint32_t flash = 0;
  lora::SeqAllocator seq;
  flash = seq.begin(flash);
  bool any = false;
  uint32_t last = 0;
  for (size_t i = 0; i < size && i < 4000; ++i) {
    if (data[i] == 0xFF) {
      flash = seq.begin(flash);  // 重启
      continue;
    }
    bool persist = false;
    const uint32_t s = seq.take(persist);
    if (persist) flash = seq.reserved();
    CHECK(!any || s > last);
    CHECK(s < flash);
    any = true;
    last = s;
  }

  // 2. 防重放：每个节点被接受的序号严格递增；丢包数等于跳过的序号数
  lora::ReplayGuard<4> guard;
  uint32_t accepted[8] = {};
  bool seen[8] = {};
  uint32_t now = 0xFFFF0000u;
  for (size_t i = 0; i + 2 < size; i += 3) {
    const uint16_t node = data[i] & 7;
    const uint32_t s = static_cast<uint32_t>(data[i + 1]) | (static_cast<uint32_t>(data[i + 2] & 0x0F) << 8);
    now += static_cast<uint32_t>(data[i + 2]) * 1000u;
    if ((data[i + 2] & 0xF0) == 0xF0) {
      guard.forget(node);
      seen[node] = false;
      continue;
    }
    const bool known = guard.find(node) != nullptr;
    uint32_t lost = 0;
    const lora::Verdict v = guard.check(node, s, now, lost);
    if (v == lora::Verdict::First) {
      CHECK(!known);
    } else {
      CHECK(known);
    }
    if (v == lora::Verdict::Ok) {
      CHECK(seen[node] ? s > accepted[node] : true);
      if (seen[node]) CHECK(lost == s - accepted[node] - 1);
    }
    if (v == lora::Verdict::First || v == lora::Verdict::Ok) {
      accepted[node] = s;
      seen[node] = true;
    }
    if (v == lora::Verdict::Duplicate) CHECK(seen[node] && s == accepted[node]);
    if (v == lora::Verdict::Old) CHECK(seen[node] && s < accepted[node]);
    // 被挤出表的节点，这里也要忘掉
    for (uint16_t k = 0; k < 8; ++k) {
      if (guard.find(k) == nullptr) seen[k] = false;
    }
  }

  // 3. 占空比：只要 ready 才发，任何以发送开始为起点的一小时里，总空中时间不超过 1% + 一包
  if (size < 2) return 0;
  const uint8_t percent = static_cast<uint8_t>(1 + data[0] % 10);
  lora::DutyCycle duty(percent);
  struct Tx {
    uint32_t at;
    uint32_t air;
  };
  static Tx log[512];
  size_t count = 0;
  uint32_t t = 0xFFF00000u + static_cast<uint32_t>(data[1]) * 4096u;
  for (size_t i = 2; i + 1 < size && count < 512; i += 2) {
    t += static_cast<uint32_t>(data[i]) * 50u;
    if (!duty.ready(t)) continue;
    const uint32_t air = 20u + static_cast<uint32_t>(data[i + 1]) * 10u;  // 20 ms 到 2.57 s
    duty.onSent(t, air);
    log[count++] = {t, air};
  }
  for (size_t a = 0; a < count; ++a) {
    uint64_t sum = 0;
    uint32_t maxAir = 0;
    for (size_t b = a; b < count && log[b].at - log[a].at < 3600000u; ++b) {
      sum += log[b].air;
      if (log[b].air > maxAir) maxAir = log[b].air;
    }
    CHECK(sum <= 3600000ULL * percent / 100ULL + maxAir);
  }
  return 0;
}
