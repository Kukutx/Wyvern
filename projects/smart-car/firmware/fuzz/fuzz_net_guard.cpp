// net_guard.h 的模糊测试（libFuzzer）：口令比较、口令格式、失败锁定和访问判定，
// 在任意输入和任意时间序列（含 millis() 溢出回绕）下都要和直观的参考模型一致。
//
// 输入格式：第 1 字节是开关位，随后是 given '\0' expected '\0'，剩下的字节是锁定器的操作序列。

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vector>

#include "net_guard.h"

#define CHECK(cond)                                                       \
  do {                                                                    \
    if (!(cond)) {                                                        \
      fprintf(stderr, "%s:%d: 不变量不成立：%s\n", __FILE__, __LINE__, #cond); \
      abort();                                                            \
    }                                                                     \
  } while (0)

namespace {

bool refFormat(const char* s) {
  size_t n = strlen(s);
  if (n == 0) return true;
  if (n < 12 || n > 64) return false;
  for (size_t i = 0; i < n; ++i) {
    char c = s[i];
    bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
    if (!ok) return false;
  }
  return true;
}

// 锁定器的参考模型：只记“自上次成功以来连续失败的次数”和“最近一次达到上限的时间”
struct RefThrottle {
  uint8_t maxFails;
  uint32_t lockMs;
  unsigned fails;
  uint32_t lockedAt;
  bool locked(uint32_t now) const { return maxFails > 0 && fails >= maxFails && uint32_t(now - lockedAt) < lockMs; }
  void tick(uint32_t now) {
    if (fails >= maxFails && uint32_t(now - lockedAt) >= lockMs) fails = 0;
  }
  void fail(uint32_t now) {
    tick(now);
    if (fails < 255) ++fails;
    if (fails >= maxFails) lockedAt = now;
  }
  void success() { fails = 0; }
};

const char* takeString(const uint8_t*& p, const uint8_t* end, std::vector<char>& store) {
  store.clear();
  while (p < end && *p != 0) store.push_back(char(*p++));
  if (p < end) ++p;  // 跳过 '\0'
  store.push_back('\0');
  return &store[0];
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  if (size == 0) return 0;
  const uint8_t flags = data[0];
  const uint8_t* p = data + 1;
  const uint8_t* end = data + size;
  std::vector<char> givenBuf, expectedBuf;
  const char* given = takeString(p, end, givenBuf);
  const char* expected = takeString(p, end, expectedBuf);

  // 口令比较：等价于“完全相同且非空”
  CHECK(auth::tokenEquals(given, expected) == (expected[0] != '\0' && strcmp(given, expected) == 0));
  CHECK(!auth::tokenEquals(nullptr, expected) && !auth::tokenEquals(given, nullptr));
  CHECK(auth::tokenFormatOk(given) == refFormat(given));

  // 子网判定：同一个地址一定在自己的子网里；STA 和 AP 子网重叠时一律不信任
  uint32_t a = 0, b = 0;
  for (int i = 0; i < 4 && p + i < end; ++i) a = (a << 8) | p[i];
  for (int i = 4; i < 8 && p + i < end; ++i) b = (b << 8) | p[i];
  const uint32_t mask = 0xFFFFFF00u;
  if (a != 0) CHECK(auth::viaAccessPoint(a, a, 0, mask));
  if (b != 0 && auth::sameSubnet(a, b, mask)) CHECK(!auth::viaAccessPoint(a, a, b, mask));

  // 锁定器与访问判定：随机操作序列，和参考模型逐步对照
  const uint8_t maxFails = uint8_t(1 + (flags & 0x0F));
  const uint32_t lockMs = 1000u * (1u + (flags >> 4));
  auth::AuthThrottle throttle(maxFails, lockMs);
  RefThrottle ref = {maxFails, lockMs, 0, 0};
  uint32_t now = (flags & 0x80) ? 0xFFFFF000u : 0;  // 一半的用例从 millis() 快要回绕的时刻开始
  // 与实现无关的两条直观性质：
  //  - 锁定时，最近一次失败一定发生在 lockMs 之内；
  //  - 同一时刻连续失败 maxFails 次，一定处于锁定。
  bool anyFail = false;
  uint32_t lastFailAt = 0;
  unsigned sameInstantFails = 0;
  for (; p < end; ++p) {
    const uint8_t op = *p;
    switch (op & 3) {
      case 0:
        if (op >> 2) sameInstantFails = 0;
        // 时间前进：一般几秒（足以跨过锁定期）；63 表示跳半圈（两次即 millis() 回绕一整圈）
        now += (op >> 2) == 63 ? 0x80000000u : uint32_t(op >> 2) * 97u;
        if (op & 4) {  // 主循环每轮调用 tick()
          throttle.tick(now);
          ref.tick(now);
        }
        CHECK(throttle.locked(now) == ref.locked(now));
        break;
      case 1:
        throttle.fail(now);
        ref.fail(now);
        anyFail = true;
        lastFailAt = now;
        if (++sameInstantFails >= maxFails) CHECK(throttle.locked(now));
        break;
      case 2:
        throttle.success();
        ref.success();
        sameInstantFails = 0;
        CHECK(!throttle.locked(now));
        break;
      default: {
        const bool fromAp = op & 4;
        const bool sim = op & 8;
        const bool useRight = op & 16;
        const char* g = useRight ? expected : given;
        const bool wasLocked = ref.locked(now);
        auth::Access acc = auth::checkControl(fromAp, sim, expected, g, throttle, now);
        // 参考判定
        auth::Access want;
        if (fromAp) {
          want = auth::Access::Allowed;
        } else if (expected[0] == '\0') {
          want = sim ? auth::Access::Allowed : auth::Access::Disabled;
        } else if (wasLocked) {
          want = auth::Access::Locked;
        } else if (g[0] == '\0') {
          want = auth::Access::NeedToken;
        } else if (strcmp(g, expected) != 0) {
          want = auth::Access::BadToken;
          ref.fail(now);
          anyFail = true;
          lastFailAt = now;
          ++sameInstantFails;
        } else {
          want = auth::Access::Allowed;
          ref.success();
          sameInstantFails = 0;
        }
        CHECK(acc == want);
        const int code = auth::httpStatus(acc);
        CHECK(code == 200 || code == 401 || code == 403 || code == 429);
        CHECK(auth::message(acc) != nullptr);
        break;
      }
    }
    CHECK(throttle.locked(now) == ref.locked(now));
    if (throttle.locked(now)) CHECK(anyFail && uint32_t(now - lastFailAt) < lockMs);
  }
  return 0;
}
