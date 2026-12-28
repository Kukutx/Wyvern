// wyvern_ota.h 纯逻辑的模糊测试（libFuzzer）：口令错误退避和端口开关，在任意操作序列和任意时间
// （含 millis() 溢出回绕）下都要满足几条直观的性质。
//
// 输入格式：第 1 字节决定起始时间（一半用例从快要回绕的时刻开始），之后每个字节是一步操作。

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "wyvern_ota.h"

#define CHECK(cond)                                                            \
  do {                                                                         \
    if (!(cond)) {                                                             \
      fprintf(stderr, "%s:%d: 不变量不成立：%s\n", __FILE__, __LINE__, #cond); \
      abort();                                                                 \
    }                                                                          \
  } while (0)

namespace {

bool validLockMs(uint32_t ms) {
  if (ms == 0 || ms == wyvern::ota::kMaxLockMs) return true;
  for (uint32_t v = wyvern::ota::kBaseLockMs; v < wyvern::ota::kMaxLockMs; v *= 2) {
    if (v == ms) return true;
  }
  return false;
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  if (size == 0) return 0;
  uint32_t now = (data[0] & 1) ? 0xFFFFF000u : uint32_t(data[0]) * 1000u;
  wyvern::ota::AuthBackoff backoff;
  wyvern::ota::Gate gate;

  // 参考状态
  bool lockActive = false;  // 最近一次锁定已开始，且还没被“过期后的 tick”或 success 清掉
  uint32_t lockStart = 0;   // 最近一次开始锁定的时刻
  unsigned streak = 0;      // 未锁定时连续失败的次数
  bool idleStreak = false;  // 上一轮主循环是“空闲且未锁定”
  bool known = true;  // 参考模型的空闲计时和门的计时起点一致（空闲途中跳过主循环后就不一致了）
  uint64_t idleFor = 0;  // 连续空闲的时长，64 位不怕回绕

  for (size_t i = 1; i < size; ++i) {
    const uint8_t op = data[i];
    const uint32_t arg = op >> 3;  // 0..31
    switch (op & 7) {
      case 0:  // 时间跳过一大段且主循环没跑到这里（31 = 跳四分之一圈，四次即回绕一整圈）
        now += arg == 31 ? 0x40000000u : arg * 1500u;
        if (idleStreak) known = false;
        break;
      case 1:                            // 主循环一轮，设备空闲
      case 2: {                          // 主循环一轮，设备忙
        const uint32_t dt = arg * 130u;  // 每轮最多约 4 秒，足以跨过 kIdleOpenMs
        now += dt;
        backoff.tick(now);
        if (!backoff.locked(now)) lockActive = false;
        const bool idle = (op & 7) == 1;
        const bool locked = backoff.locked(now);
        const bool open = gate.update(idle, locked, now);
        if (!idle || locked) {
          CHECK(!open);  // 忙或被锁定时端口必须关
          idleStreak = false;
          known = true;  // 门已复位，计时重新对齐
        } else {
          idleFor = idleStreak ? idleFor + dt : 0;
          idleStreak = true;
          // 连续空闲满 kIdleOpenMs 才打开，满了就必须打开
          if (known) CHECK(open == (idleFor >= wyvern::ota::kIdleOpenMs));
        }
        break;
      }
      case 3:
      case 4: {  // 口令错误
        const bool wasLocked = backoff.locked(now);
        const uint32_t before = backoff.lockMs();
        const bool started = backoff.fail(now);
        if (wasLocked) {
          CHECK(!started);
          CHECK(backoff.lockMs() == before);  // 锁定期间的失败不延长锁定
        } else {
          ++streak;
          CHECK(started == (streak >= wyvern::ota::kMaxAuthFails));
          if (started) {
            streak = 0;
            lockActive = true;
            lockStart = now;
          }
        }
        break;
      }
      case 5:  // 口令正确
        backoff.success();
        streak = 0;
        lockActive = false;
        CHECK(backoff.lockMs() == 0);
        break;
      default:  // 只查询
        break;
    }
    CHECK(validLockMs(backoff.lockMs()));
    // 锁定时：一定处在最近一次锁定的 lockMs 之内，而且过期后调过 tick 的锁不会“复活”
    if (backoff.locked(now)) CHECK(lockActive && now - lockStart < backoff.lockMs());
  }
  return 0;
}
