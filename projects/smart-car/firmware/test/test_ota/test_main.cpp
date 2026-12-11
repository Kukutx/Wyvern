// 无线升级的纯逻辑：口令错误退避、端口开关
#include <unity.h>
#include "ota.h"

using namespace ota;

void setUp() {}
void tearDown() {}

static void failTimes(AuthBackoff& b, int n, uint32_t now) {
  for (int i = 0; i < n; ++i) b.fail(now);
}

void test_backoff_locks_after_max_fails() {
  AuthBackoff b;
  failTimes(b, kMaxAuthFails - 1, 100);
  TEST_ASSERT_FALSE(b.locked(100));
  TEST_ASSERT_TRUE(b.fail(100));  // 第 kMaxAuthFails 次开始锁定
  TEST_ASSERT_TRUE(b.locked(100));
  TEST_ASSERT_EQUAL_UINT32(kBaseLockMs, b.lockMs());
  TEST_ASSERT_TRUE(b.locked(100 + kBaseLockMs - 1));
  TEST_ASSERT_FALSE(b.locked(100 + kBaseLockMs));
}

void test_backoff_doubles_and_caps() {
  AuthBackoff b;
  uint32_t now = 0;
  uint32_t expect = kBaseLockMs;
  for (int round = 0; round < 12; ++round) {
    failTimes(b, kMaxAuthFails, now);
    TEST_ASSERT_TRUE(b.locked(now));
    TEST_ASSERT_EQUAL_UINT32(expect, b.lockMs());
    now += b.lockMs();
    b.tick(now);
    TEST_ASSERT_FALSE(b.locked(now));
    expect = expect * 2 < kMaxLockMs ? expect * 2 : kMaxLockMs;
  }
  TEST_ASSERT_EQUAL_UINT32(kMaxLockMs, expect);  // 12 轮足够封顶
}

void test_backoff_success_resets_everything() {
  AuthBackoff b;
  failTimes(b, kMaxAuthFails, 0);
  b.tick(kBaseLockMs);
  failTimes(b, kMaxAuthFails - 1, kBaseLockMs);
  b.success();
  failTimes(b, kMaxAuthFails - 1, kBaseLockMs + 1);  // 计数从零开始
  TEST_ASSERT_FALSE(b.locked(kBaseLockMs + 1));
  b.fail(kBaseLockMs + 1);
  TEST_ASSERT_EQUAL_UINT32(kBaseLockMs, b.lockMs());  // 锁定时长也回到起点
}

void test_backoff_ignores_failures_while_locked() {
  AuthBackoff b;
  failTimes(b, kMaxAuthFails, 0);
  TEST_ASSERT_FALSE(b.fail(10));  // 端口关着时不应有失败；就算来了也不延长、不升级
  TEST_ASSERT_FALSE(b.locked(kBaseLockMs));
}

void test_backoff_millis_wraparound() {
  AuthBackoff b;
  const uint32_t near = 0xFFFFFF00u;
  failTimes(b, kMaxAuthFails, near);
  TEST_ASSERT_TRUE(b.locked(near + 1000));  // 跨过 0xFFFFFFFF
  b.tick(near + kBaseLockMs);
  TEST_ASSERT_FALSE(b.locked(near + kBaseLockMs));
  TEST_ASSERT_FALSE(b.locked(uint32_t(near + 0x100000000ull + 10)));  // 回绕一整圈后不会再锁上
}

void test_gate_opens_after_idle_period() {
  Gate g;
  TEST_ASSERT_FALSE(g.update(true, false, 1000));
  TEST_ASSERT_FALSE(g.update(true, false, 1000 + kIdleOpenMs - 1));
  TEST_ASSERT_TRUE(g.update(true, false, 1000 + kIdleOpenMs));
  TEST_ASSERT_TRUE(g.update(true, false, 1000 + kIdleOpenMs + 0x90000000u));  // 打开后不怕回绕
}

void test_gate_closes_immediately_when_busy_or_locked() {
  Gate g;
  g.update(true, false, 0);
  TEST_ASSERT_TRUE(g.update(true, false, kIdleOpenMs));
  TEST_ASSERT_FALSE(g.update(false, false, kIdleOpenMs + 1));        // 车动了
  TEST_ASSERT_FALSE(g.update(true, false, kIdleOpenMs + 2));         // 重新开始计时
  TEST_ASSERT_FALSE(g.update(true, false, 2 * kIdleOpenMs + 1));
  TEST_ASSERT_TRUE(g.update(true, false, 2 * kIdleOpenMs + 2));
  TEST_ASSERT_FALSE(g.update(true, true, 2 * kIdleOpenMs + 3));      // 被锁定
  TEST_ASSERT_FALSE(g.update(true, false, 2 * kIdleOpenMs + 4));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_backoff_locks_after_max_fails);
  RUN_TEST(test_backoff_doubles_and_caps);
  RUN_TEST(test_backoff_success_resets_everything);
  RUN_TEST(test_backoff_ignores_failures_while_locked);
  RUN_TEST(test_backoff_millis_wraparound);
  RUN_TEST(test_gate_opens_after_idle_period);
  RUN_TEST(test_gate_closes_immediately_when_busy_or_locked);
  return UNITY_END();
}
