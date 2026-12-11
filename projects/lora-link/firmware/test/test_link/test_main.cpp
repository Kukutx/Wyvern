// lora_link.h（序号、防重放、占空比）的单元测试：pio test -e native
#include <unity.h>

#include "lora_link.h"

void setUp() {}
void tearDown() {}

static void test_seq_never_goes_back_across_reboots() {
  uint32_t flash = 0;  // 模拟闪存里存的预留上限
  uint32_t last = 0;
  bool first = true;
  for (int boot = 0; boot < 5; ++boot) {
    lora::SeqAllocator a;
    flash = a.begin(flash);
    const int sends = boot * 50 + 3;  // 每次开机发的包数不同，有的跨过预留段
    for (int i = 0; i < sends; ++i) {
      bool persist = false;
      const uint32_t seq = a.take(persist);
      if (persist) flash = a.reserved();
      TEST_ASSERT_TRUE(first || seq > last);
      TEST_ASSERT_TRUE(seq < flash);  // 发出去的序号一定在已存的预留范围里
      first = false;
      last = seq;
    }
  }
}

static void test_seq_writes_flash_once_per_block() {
  lora::SeqAllocator a;
  a.begin(0);
  int writes = 0;
  for (uint32_t i = 0; i < 10 * lora::SeqAllocator::kBlock; ++i) {
    bool persist = false;
    a.take(persist);
    if (persist) ++writes;
  }
  TEST_ASSERT_EQUAL(9, writes);  // 开机那次之外，每用完一段写一次
}

static void test_replay_guard_verdicts() {
  lora::ReplayGuard<4> g;
  uint32_t lost = 0;
  TEST_ASSERT_EQUAL(static_cast<int>(lora::Verdict::First), static_cast<int>(g.check(7, 100, 0, lost)));
  TEST_ASSERT_EQUAL(static_cast<int>(lora::Verdict::Ok), static_cast<int>(g.check(7, 101, 1000, lost)));
  TEST_ASSERT_EQUAL_UINT32(0, lost);
  TEST_ASSERT_EQUAL(static_cast<int>(lora::Verdict::Duplicate), static_cast<int>(g.check(7, 101, 2000, lost)));
  TEST_ASSERT_EQUAL(static_cast<int>(lora::Verdict::Old), static_cast<int>(g.check(7, 50, 3000, lost)));
  TEST_ASSERT_EQUAL(static_cast<int>(lora::Verdict::Ok), static_cast<int>(g.check(7, 105, 4000, lost)));
  TEST_ASSERT_EQUAL_UINT32(3, lost);  // 102、103、104 丢了
  const lora::NodeStats* s = g.find(7);
  TEST_ASSERT_NOT_NULL(s);
  TEST_ASSERT_EQUAL_UINT32(3, s->received);
  TEST_ASSERT_EQUAL_UINT32(3, s->lost);
  TEST_ASSERT_EQUAL_UINT32(2, s->rejected);
  // 别的节点互不影响
  TEST_ASSERT_EQUAL(static_cast<int>(lora::Verdict::First), static_cast<int>(g.check(8, 1, 5000, lost)));
  // 忘掉之后重新从头接受
  TEST_ASSERT_TRUE(g.forget(7));
  TEST_ASSERT_FALSE(g.forget(7));
  TEST_ASSERT_EQUAL(static_cast<int>(lora::Verdict::First), static_cast<int>(g.check(7, 0, 6000, lost)));
}

static void test_replay_guard_evicts_least_recent() {
  lora::ReplayGuard<2> g;
  uint32_t lost = 0;
  g.check(1, 10, 0, lost);
  g.check(2, 10, 1000, lost);
  g.check(1, 11, 2000, lost);  // 节点 1 最近出现过
  g.check(3, 10, 3000, lost);  // 表满：挤掉最久没出现的节点 2
  TEST_ASSERT_NOT_NULL(g.find(1));
  TEST_ASSERT_NULL(g.find(2));
  TEST_ASSERT_NOT_NULL(g.find(3));
}

static void test_replay_guard_age_across_millis_wraparound() {
  lora::ReplayGuard<2> g;
  uint32_t lost = 0;
  g.check(1, 10, 0xFFFFF000u, lost);  // 回绕前
  g.check(2, 10, 0x00000100u, lost);  // 回绕后，更新
  g.check(3, 10, 0x00000200u, lost);  // 应挤掉节点 1
  TEST_ASSERT_NULL(g.find(1));
  TEST_ASSERT_NOT_NULL(g.find(2));
}

static void test_duty_cycle_one_percent() {
  lora::DutyCycle d(1);
  TEST_ASSERT_TRUE(d.ready(0));
  d.onSent(1000, 250);  // 250 ms 的包：从开始发送算起 25 秒内不能再发
  TEST_ASSERT_FALSE(d.ready(1000));
  TEST_ASSERT_FALSE(d.ready(25999));
  TEST_ASSERT_EQUAL_UINT32(1, d.waitLeft(25999));
  TEST_ASSERT_TRUE(d.ready(26000));
  TEST_ASSERT_EQUAL_UINT32(0, d.waitLeft(26000));
  // 一小时内连续发送，总空中时间不超过 1%
  lora::DutyCycle e(1);
  uint32_t now = 0xFFFF0000u;  // 跨过 millis() 回绕
  uint32_t airtime = 0;
  const uint32_t start = now;
  while (now - start < 3600000UL) {
    if (e.ready(now)) {
      e.onSent(now, 370);
      airtime += 370;
    }
    now += 100;
  }
  TEST_ASSERT_TRUE(airtime <= 36000UL + 370UL);
}

static void test_duty_cycle_rounds_up_and_can_be_off() {
  lora::DutyCycle d(3);  // 100 / 3 不是整数：向上取整，宁可多等
  d.onSent(0, 100);
  TEST_ASSERT_FALSE(d.ready(3333));
  TEST_ASSERT_TRUE(d.ready(3334));
  lora::DutyCycle off(0);
  off.onSent(0, 5000);
  TEST_ASSERT_TRUE(off.ready(1));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_seq_never_goes_back_across_reboots);
  RUN_TEST(test_seq_writes_flash_once_per_block);
  RUN_TEST(test_replay_guard_verdicts);
  RUN_TEST(test_replay_guard_evicts_least_recent);
  RUN_TEST(test_replay_guard_age_across_millis_wraparound);
  RUN_TEST(test_duty_cycle_one_percent);
  RUN_TEST(test_duty_cycle_rounds_up_and_can_be_off);
  return UNITY_END();
}
