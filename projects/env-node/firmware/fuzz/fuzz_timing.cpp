// 重试退避和历史分桶的模糊测试（libFuzzer）：任意的时间步长（包括跨过 millis() 回绕、
// 隔一个月才调用一次）下，计时都不能卡住或错乱。
//
// 运行：python tools/native_fuzz.py projects/env-node/firmware -k timing --time 60

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "node_logic.h"

#define CHECK(cond)                                                       \
  do {                                                                    \
    if (!(cond)) {                                                        \
      fprintf(stderr, "%s:%d: 不变量不成立：%s\n", __FILE__, __LINE__, #cond); \
      abort();                                                            \
    }                                                                     \
  } while (0)

namespace {

const size_t kRing = 8;
const uint32_t kBucketMs = 60000;
const uint32_t kMinMs = 1000;
const uint32_t kMaxMs = 120000;

uint32_t take32(const uint8_t*& p, size_t& n) {
  uint32_t v = 0;
  for (int i = 0; i < 4 && n > 0; ++i, --n) v |= static_cast<uint32_t>(*p++) << (8 * i);
  return v;
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  const uint8_t* p = data;
  size_t n = size;
  uint32_t now = take32(p, n);  // 起点任意，包括快回绕的时候

  wyvern::Backoff retry(kMinMs, kMaxMs);
  env::Recorder<kRing> rec(kBucketMs);
  bool waiting = false;
  uint32_t failedAt = 0;
  uint32_t wait = 0;

  while (n > 0) {
    const uint8_t op = *p++;
    --n;
    // 时间步长：多数是几秒，偶尔很长（最长约 49 天，仍小于 2^32 毫秒）
    uint32_t dt = take32(p, n);
    switch (op % 4) {
      case 0: dt %= 10000U; break;
      case 1: dt %= 600000U; break;
      case 2: dt %= 0xFFFF0000U; break;
      default: dt = 0; break;
    }
    now += dt;

    // ---- Backoff ----
    const bool due = retry.due(now);
    if (!waiting) {
      CHECK(due);
    } else {
      CHECK(due == (now - failedAt >= wait));  // 只看经过了多久，和起点、回绕无关
    }
    if (op & 0x10) {
      retry.fail(now);
      CHECK(retry.waitMs() >= kMinMs && retry.waitMs() <= kMaxMs);
      CHECK(!retry.due(now));
      waiting = true;
      failedAt = now;
      wait = retry.waitMs();
    } else if (op & 0x20) {
      retry.reset();
      CHECK(retry.due(now) && retry.nextDelayMs() == kMinMs);
      waiting = false;
    }

    // ---- Recorder ----
    const size_t before = rec.ring().size();
    if (op & 0x40) {
      rec.add(now, env::Sample{20.0f + static_cast<float>(op & 0x0F), NAN, NAN});
    } else {
      rec.tick(now);
    }
    // 所有到期的桶都已关闭：最新关闭时刻离现在不到一个桶
    if (rec.ring().size() > 0) CHECK(now - rec.lastCloseMs() < kBucketMs);
    CHECK(rec.ring().size() <= kRing);
    CHECK(rec.ring().size() >= before);
  }
  return 0;
}
