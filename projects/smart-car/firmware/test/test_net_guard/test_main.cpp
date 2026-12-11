#include <unity.h>
#include "net_guard.h"

using namespace auth;

static const uint32_t MASK = ip4(255, 255, 255, 0);
static const uint32_t AP = ip4(192, 168, 4, 1);
static const uint32_t STA = ip4(192, 168, 1, 50);

void setUp() {}
void tearDown() {}

void test_token_format() {
  static_assert(tokenFormatOk(""), "空口令允许");
  static_assert(tokenFormatOk("abcDEF012-_x"), "12 位");
  static_assert(!tokenFormatOk("short"), "太短");
  static_assert(!tokenFormatOk("has space 12345"), "空格");
  static_assert(!tokenFormatOk("percent%sign-12"), "需要转义的字符");
  TEST_ASSERT_TRUE(tokenFormatOk("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"));
  TEST_ASSERT_FALSE(tokenFormatOk("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdefX"));
}

void test_token_equals() {
  TEST_ASSERT_TRUE(tokenEquals("s3cret-token", "s3cret-token"));
  TEST_ASSERT_FALSE(tokenEquals("s3cret-tokeN", "s3cret-token"));
  TEST_ASSERT_FALSE(tokenEquals("s3cret", "s3cret-token"));        // 前缀
  TEST_ASSERT_FALSE(tokenEquals("s3cret-token-x", "s3cret-token"));  // 更长
  TEST_ASSERT_FALSE(tokenEquals("", "s3cret-token"));
  TEST_ASSERT_FALSE(tokenEquals(nullptr, "s3cret-token"));
  TEST_ASSERT_FALSE(tokenEquals("", ""));  // 空口令永远不算匹配
  TEST_ASSERT_FALSE(tokenEquals("x", nullptr));
}

void test_via_access_point() {
  TEST_ASSERT_TRUE(viaAccessPoint(ip4(192, 168, 4, 2), AP, 0, MASK));
  TEST_ASSERT_TRUE(viaAccessPoint(ip4(192, 168, 4, 2), AP, STA, MASK));
  TEST_ASSERT_FALSE(viaAccessPoint(ip4(192, 168, 1, 20), AP, STA, MASK));
  TEST_ASSERT_FALSE(viaAccessPoint(ip4(192, 168, 4, 2), 0, STA, MASK));  // 热点未开（仿真）
  TEST_ASSERT_FALSE(viaAccessPoint(0, AP, STA, MASK));
  // 家庭网络和热点同网段：无法区分，一律当家庭网络处理
  TEST_ASSERT_FALSE(viaAccessPoint(ip4(192, 168, 4, 2), AP, ip4(192, 168, 4, 77), MASK));
}

void test_ap_clients_always_allowed() {
  AuthThrottle t(5, 30000);
  TEST_ASSERT_EQUAL(Access::Allowed, checkControl(true, false, "", "", t, 0));
  TEST_ASSERT_EQUAL(Access::Allowed, checkControl(true, false, "secret12", "", t, 0));
}

void test_home_network_requires_token() {
  AuthThrottle t(5, 30000);
  TEST_ASSERT_EQUAL(Access::Disabled, checkControl(false, false, "", "", t, 0));
  TEST_ASSERT_EQUAL(Access::Disabled, checkControl(false, false, "", "anything", t, 0));
  TEST_ASSERT_EQUAL(Access::NeedToken, checkControl(false, false, "secret12", "", t, 0));
  TEST_ASSERT_EQUAL(Access::NeedToken, checkControl(false, false, "secret12", nullptr, t, 0));
  TEST_ASSERT_EQUAL(Access::BadToken, checkControl(false, false, "secret12", "secret13", t, 0));
  TEST_ASSERT_EQUAL(Access::Allowed, checkControl(false, false, "secret12", "secret12", t, 0));
}

void test_sim_mode_without_token_is_open() {
  AuthThrottle t(5, 30000);
  TEST_ASSERT_EQUAL(Access::Allowed, checkControl(false, true, "", "", t, 0));
  // 仿真模式设置了口令时照样要校验
  TEST_ASSERT_EQUAL(Access::NeedToken, checkControl(false, true, "secret12", "", t, 0));
}

void test_throttle_locks_after_failures() {
  AuthThrottle t(3, 10000);
  uint32_t now = 1000;
  for (int i = 0; i < 3; ++i) {
    TEST_ASSERT_EQUAL(Access::BadToken, checkControl(false, false, "secret12", "nope", t, now));
  }
  // 锁定期内连正确口令也拒绝
  TEST_ASSERT_EQUAL(Access::Locked, checkControl(false, false, "secret12", "secret12", t, now + 9999));
  // 热点客户端不受影响
  TEST_ASSERT_EQUAL(Access::Allowed, checkControl(true, false, "secret12", "", t, now + 5000));
  // 锁定期过后恢复，且成功一次清零
  TEST_ASSERT_EQUAL(Access::Allowed, checkControl(false, false, "secret12", "secret12", t, now + 10000));
  TEST_ASSERT_EQUAL(Access::BadToken, checkControl(false, false, "secret12", "nope", t, now + 10001));
  TEST_ASSERT_FALSE(t.locked(now + 10002));
}

void test_throttle_relock_after_expiry() {
  AuthThrottle t(2, 1000);
  t.fail(0);
  t.fail(0);
  TEST_ASSERT_TRUE(t.locked(500));
  TEST_ASSERT_FALSE(t.locked(1000));
  t.fail(1500);  // 锁定过期后重新计数：一次失败不应立刻再锁
  TEST_ASSERT_FALSE(t.locked(1500));
  t.fail(1600);
  TEST_ASSERT_TRUE(t.locked(1700));
}

void test_throttle_millis_wraparound() {
  AuthThrottle t(1, 1000);
  uint32_t near = 0xFFFFFF00u;
  t.fail(near);
  TEST_ASSERT_TRUE(t.locked(near + 100));
  TEST_ASSERT_TRUE(t.locked(near + 999));  // 跨过 0xFFFFFFFF
  TEST_ASSERT_FALSE(t.locked(near + 1000));
}

void test_throttle_tick_prevents_phantom_lock_after_49_days() {
  AuthThrottle t(1, 1000);
  t.fail(0);
  TEST_ASSERT_TRUE(t.locked(10));
  t.tick(5000);                                  // 主循环在锁定过期后清掉了锁
  TEST_ASSERT_FALSE(t.locked(5000));
  TEST_ASSERT_FALSE(t.locked(uint32_t(0x100000000ull + 10)));  // millis() 回绕一圈后也不会“再锁上”
  t.fail(6000);
  t.tick(6999);                                  // 锁定期内 tick 不解锁
  TEST_ASSERT_TRUE(t.locked(6999));
  t.tick(7000);
  TEST_ASSERT_FALSE(t.locked(7000));
}

void test_http_status_mapping() {
  TEST_ASSERT_EQUAL(200, httpStatus(Access::Allowed));
  TEST_ASSERT_EQUAL(401, httpStatus(Access::NeedToken));
  TEST_ASSERT_EQUAL(401, httpStatus(Access::BadToken));
  TEST_ASSERT_EQUAL(429, httpStatus(Access::Locked));
  TEST_ASSERT_EQUAL(403, httpStatus(Access::Disabled));
  TEST_ASSERT_NOT_NULL(message(Access::Disabled));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_token_format);
  RUN_TEST(test_token_equals);
  RUN_TEST(test_via_access_point);
  RUN_TEST(test_ap_clients_always_allowed);
  RUN_TEST(test_home_network_requires_token);
  RUN_TEST(test_sim_mode_without_token_is_open);
  RUN_TEST(test_throttle_locks_after_failures);
  RUN_TEST(test_throttle_relock_after_expiry);
  RUN_TEST(test_throttle_millis_wraparound);
  RUN_TEST(test_throttle_tick_prevents_phantom_lock_after_49_days);
  RUN_TEST(test_http_status_mapping);
  return UNITY_END();
}
