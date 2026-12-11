// 浇水状态机的模糊测试（libFuzzer）：随机的时间推进（包括 millis() 回绕和长时间不调用）、
// 湿度、水箱、按键、串口操作和参数修改，检查安全规则和“该浇的时候一定会浇”。
//
// 运行：python tools/native_fuzz.py projects/plant-waterer/firmware -k controller --time 60

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "controller.h"
#include "settings.h"

#define CHECK(cond)                                                       \
  do {                                                                    \
    if (!(cond)) {                                                        \
      fprintf(stderr, "%s:%d: 不变量不成立：%s\n", __FILE__, __LINE__, #cond); \
      abort();                                                            \
    }                                                                     \
  } while (0)

namespace {

const char* const kKeys[] = {"start", "target", "pulse", "soak", "pulses", "cooldown", "daily", "dry", "wet"};

struct Reader {
  const uint8_t* p;
  size_t n;
  uint8_t u8() {
    if (n == 0) return 0;
    --n;
    return *p++;
  }
  uint16_t u16() { return static_cast<uint16_t>(u8() | (u8() << 8)); }
  uint32_t u32() { return static_cast<uint32_t>(u16()) | (static_cast<uint32_t>(u16()) << 16); }
};

struct World {
  plant::Controller c;
  plant::Settings s = plant::defaults();
  uint32_t now = 0;
  float moisture = 50.0f;
  bool tank = true;
  bool wasPumping = false;
  uint32_t pumpSince = 0;
  bool wasIdle = false;
  uint32_t idleMs = 0;  // 观察到的连续空闲时间

  // 每次调用控制器之后检查
  void observe(uint32_t delta) {
    CHECK(plant::valid(s));
    const bool pumping = c.pumpOn();
    if (pumping && !wasPumping) pumpSince = now;
    wasPumping = pumping;

    // 锁定后只有 clearFault 能解除，水泵一定关着
    if (c.locked()) {
      CHECK(c.phase() == plant::Phase::Lockout);
      CHECK(!pumping);
    }
    // 单次开泵不超过参数允许的最大值（60 秒）
    if (pumping) CHECK(now - pumpSince < 60000UL);
    // 剩余时间不超过最长的阶段（间隔等待最多 1440 分钟）
    CHECK(c.remainingMs(now, s) <= 1440UL * 60000UL);
    // 用量只统计当前 24 小时
    CHECK(c.usedTodayMs() < plant::kDayMs);

    const bool idle = c.phase() == plant::Phase::Idle;
    idleMs = (idle && wasIdle) ? idleMs + delta : 0;
    if (idleMs > 0xF0000000UL) idleMs = 0xF0000000UL;
    wasIdle = idle;
  }

  void update(uint32_t delta) {
    now += delta;
    c.update(now, moisture, tank, s);
    observe(delta);
    // 安全规则：缺水、传感器故障时水泵立刻停
    if (!tank || isnan(moisture)) CHECK(!c.pumpOn());
    // 该浇的时候一定会浇：空闲够久、土干、水箱和传感器正常、还有当日余量，就不能还停在空闲
    if (c.phase() == plant::Phase::Idle && idleMs >= plant::kIdleSettleMs && !isnan(moisture) && tank &&
        moisture < s.startPct && c.budgetLeftMs(s) > 0) {
      fprintf(stderr, "空闲 %lu ms，湿度 %.1f < %u，仍没有开始浇水\n", static_cast<unsigned long>(idleMs),
              static_cast<double>(moisture), s.startPct);
      abort();
    }
  }
};

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  Reader in{data, size};
  World w;
  w.now = in.u32();  // 任意起点，覆盖 millis() 回绕
  w.c.begin(w.now);
  w.observe(0);

  while (in.n > 0) {
    const uint8_t op = in.u8();
    switch (op % 10) {
      case 0:
      case 1:
      case 2:
        w.update(in.u16() % 2000);  // loop 的正常节奏
        break;
      case 3:
        w.update(in.u16());  // 最多约 65 秒
        break;
      case 4:
        w.update(static_cast<uint32_t>(in.u16()) * 1000UL);  // 最多约 18 小时没有调用
        break;
      case 5: {
        const uint16_t v = in.u16();
        w.moisture = (v % 64 == 0) ? NAN : static_cast<float>(v % 1001) / 10.0f;
        break;
      }
      case 6:
        w.tank = (in.u8() & 1) != 0;
        break;
      case 7:
        if (w.c.manualWater(w.now, w.s)) CHECK(w.c.pumpOn());
        w.observe(0);
        break;
      case 8: {
        const uint8_t which = in.u8() % 2;
        if (which == 0) {
          if (w.c.stop(w.now, w.s)) CHECK(!w.c.pumpOn() && w.c.phase() == plant::Phase::Cooldown);
        } else {
          const bool wasLocked = w.c.locked();
          CHECK(w.c.clearFault(w.now) == wasLocked);
          CHECK(!w.c.locked());
        }
        w.observe(0);
        break;
      }
      case 9: {
        const char* key = kKeys[in.u8() % (sizeof(kKeys) / sizeof(kKeys[0]))];
        const long value = static_cast<long>(static_cast<int16_t>(in.u16()));
        plant::applySetting(w.s, key, value);
        w.observe(0);
        break;
      }
    }
  }
  return 0;
}
