// env_math.h、history.h、node_logic.h 的单元测试，在电脑上运行：pio test -e native
#include <math.h>
#include <string.h>
#include <unity.h>

#include "env_math.h"
#include "history.h"
#include "node_logic.h"

using env::Cmd;
using env::Sample;

void setUp() {}
void tearDown() {}

// ---- env_math ----

static void test_sanitize_drops_implausible_values() {
  const Sample s = env::sanitize(Sample{-60.0f, 120.0f, 1013.0f});
  TEST_ASSERT_TRUE(isnan(s.t));
  TEST_ASSERT_TRUE(isnan(s.h));
  TEST_ASSERT_EQUAL_FLOAT(1013.0f, s.p);

  const Sample ok = env::sanitize(Sample{21.5f, 45.0f, NAN});
  TEST_ASSERT_EQUAL_FLOAT(21.5f, ok.t);
  TEST_ASSERT_EQUAL_FLOAT(45.0f, ok.h);
  TEST_ASSERT_TRUE(isnan(ok.p));
}

static void test_calibrate_applies_offsets_and_clamps_humidity() {
  const Sample s = env::calibrate(Sample{25.0f, 98.0f, 1000.0f}, -1.5f, 5.0f);
  TEST_ASSERT_EQUAL_FLOAT(23.5f, s.t);
  TEST_ASSERT_EQUAL_FLOAT(100.0f, s.h);
  TEST_ASSERT_EQUAL_FLOAT(1000.0f, s.p);

  const Sample low = env::calibrate(Sample{NAN, 2.0f, NAN}, 1.0f, -5.0f);
  TEST_ASSERT_TRUE(isnan(low.t));
  TEST_ASSERT_EQUAL_FLOAT(0.0f, low.h);
}

static void test_dew_point_matches_reference_values() {
  // 参考值来自 Magnus 公式（Sonntag 1990）
  TEST_ASSERT_FLOAT_WITHIN(0.1f, 9.3f, env::dewPoint(20.0f, 50.0f));
  TEST_ASSERT_FLOAT_WITHIN(0.1f, 25.0f, env::dewPoint(25.0f, 100.0f));
  TEST_ASSERT_FLOAT_WITHIN(0.2f, -9.2f, env::dewPoint(0.0f, 50.0f));
  TEST_ASSERT_TRUE(isnan(env::dewPoint(20.0f, 0.0f)));
  TEST_ASSERT_TRUE(isnan(env::dewPoint(NAN, 50.0f)));
}

// ---- history ----

static void test_pack_round_trip_and_missing_values() {
  const env::Packed v = env::pack(Sample{-12.345f, 55.55f, 1013.25f});
  const Sample s = env::unpack(v);
  TEST_ASSERT_FLOAT_WITHIN(0.006f, -12.345f, s.t);
  TEST_ASSERT_FLOAT_WITHIN(0.006f, 55.55f, s.h);
  TEST_ASSERT_FLOAT_WITHIN(0.06f, 1013.25f, s.p);

  const Sample missing = env::unpack(env::pack(Sample{NAN, 150.0f, 5.0f}));
  TEST_ASSERT_TRUE(isnan(missing.t));
  TEST_ASSERT_TRUE(isnan(missing.h));
  TEST_ASSERT_TRUE(isnan(missing.p));
}

static void test_accumulator_averages_each_field_separately() {
  env::Accumulator acc;
  TEST_ASSERT_TRUE(acc.empty());
  acc.add(Sample{20.0f, 40.0f, NAN});
  acc.add(Sample{22.0f, NAN, 1000.0f});
  const Sample m = acc.mean();
  TEST_ASSERT_EQUAL_FLOAT(21.0f, m.t);
  TEST_ASSERT_EQUAL_FLOAT(40.0f, m.h);
  TEST_ASSERT_EQUAL_FLOAT(1000.0f, m.p);
  acc.reset();
  TEST_ASSERT_TRUE(acc.empty());
  TEST_ASSERT_TRUE(isnan(acc.mean().t));
}

static void test_ring_keeps_newest_items_in_order() {
  env::Ring<3> ring;
  for (int i = 1; i <= 5; ++i) ring.push(env::pack(Sample{static_cast<float>(i), NAN, NAN}));
  TEST_ASSERT_EQUAL_UINT(3, ring.size());
  TEST_ASSERT_EQUAL_FLOAT(3.0f, env::unpack(ring.at(0)).t);
  TEST_ASSERT_EQUAL_FLOAT(5.0f, env::unpack(ring.at(2)).t);
  ring.clear();
  TEST_ASSERT_EQUAL_UINT(0, ring.size());
}

static void test_range_of_skips_missing_values() {
  env::Ring<8> ring;
  ring.push(env::pack(Sample{10.0f, NAN, NAN}));
  ring.push(env::pack(Sample{NAN, NAN, NAN}));
  ring.push(env::pack(Sample{14.0f, NAN, NAN}));
  ring.push(env::pack(Sample{12.0f, NAN, NAN}));
  const env::Range all = env::rangeOf(ring, env::Field::Temperature, 100);
  TEST_ASSERT_EQUAL_UINT(3, all.count);
  TEST_ASSERT_EQUAL_FLOAT(10.0f, all.min);
  TEST_ASSERT_EQUAL_FLOAT(14.0f, all.max);

  const env::Range last2 = env::rangeOf(ring, env::Field::Temperature, 2);
  TEST_ASSERT_EQUAL_FLOAT(12.0f, last2.min);
  TEST_ASSERT_EQUAL_FLOAT(14.0f, last2.max);

  const env::Range none = env::rangeOf(ring, env::Field::Humidity, 100);
  TEST_ASSERT_EQUAL_UINT(0, none.count);
}

// ---- node_logic ----

static void test_backoff_doubles_until_max_and_resets() {
  env::Backoff b(1000, 5000);
  TEST_ASSERT_TRUE(b.due(0));
  b.fail(0);
  TEST_ASSERT_FALSE(b.due(999));
  TEST_ASSERT_TRUE(b.due(1000));
  b.fail(1000);  // 等 2000
  TEST_ASSERT_FALSE(b.due(2999));
  TEST_ASSERT_TRUE(b.due(3000));
  b.fail(3000);  // 4000
  TEST_ASSERT_EQUAL_UINT32(4000, b.waitMs());
  b.fail(7000);  // 5000（封顶）
  TEST_ASSERT_EQUAL_UINT32(5000, b.waitMs());
  TEST_ASSERT_EQUAL_UINT32(5000, b.nextDelayMs());
  TEST_ASSERT_FALSE(b.due(11999));
  TEST_ASSERT_TRUE(b.due(12000));
  b.reset();
  TEST_ASSERT_TRUE(b.due(12001));
  TEST_ASSERT_EQUAL_UINT32(1000, b.nextDelayMs());
}

static void test_backoff_survives_millis_wraparound() {
  env::Backoff b(1000, 8000);
  const uint32_t nearWrap = 0xFFFFFF00u;
  b.fail(nearWrap);
  TEST_ASSERT_FALSE(b.due(nearWrap + 500));
  TEST_ASSERT_TRUE(b.due(nearWrap + 1000));  // 已回绕到小数值
}

// 失败后很久才再检查（比如 Wi-Fi 断了一个月，期间不尝试 MQTT）：仍然立即可以重试
static void test_backoff_due_after_a_month() {
  env::Backoff b(1000, 8000);
  b.fail(5000);
  const uint32_t month = 30UL * 24UL * 3600UL * 1000UL;  // 超过 2^31 毫秒
  TEST_ASSERT_TRUE(b.due(5000 + month));
}

static void test_health_marks_fault_after_limit() {
  env::Health h(3);
  h.failure();
  h.failure();
  TEST_ASSERT_TRUE(h.ok());
  h.failure();
  TEST_ASSERT_FALSE(h.ok());
  h.success();
  TEST_ASSERT_TRUE(h.ok());
  TEST_ASSERT_EQUAL_UINT32(3, h.totalFailures());
}

static void test_recorder_closes_buckets_and_records_gaps() {
  env::Recorder<10> rec(60000);
  rec.add(0, Sample{20.0f, 50.0f, NAN});
  rec.add(30000, Sample{22.0f, 52.0f, NAN});
  TEST_ASSERT_EQUAL_UINT(0, rec.ring().size());
  TEST_ASSERT_EQUAL_FLOAT(21.0f, rec.pending().t);

  rec.add(60000, Sample{30.0f, NAN, NAN});  // 关闭第一个桶，这次读数进第二个桶
  TEST_ASSERT_EQUAL_UINT(1, rec.ring().size());
  TEST_ASSERT_EQUAL_FLOAT(21.0f, env::unpack(rec.ring().at(0)).t);
  TEST_ASSERT_EQUAL_FLOAT(51.0f, env::unpack(rec.ring().at(0)).h);
  TEST_ASSERT_EQUAL_UINT32(60000, rec.lastCloseMs());

  rec.tick(240000);  // 第二个桶有数据，后两个桶没有
  TEST_ASSERT_EQUAL_UINT(4, rec.ring().size());
  TEST_ASSERT_EQUAL_FLOAT(30.0f, env::unpack(rec.ring().at(1)).t);
  TEST_ASSERT_TRUE(isnan(env::unpack(rec.ring().at(2)).t));
  TEST_ASSERT_TRUE(isnan(env::unpack(rec.ring().at(3)).t));
  TEST_ASSERT_EQUAL_UINT32(240000, rec.lastCloseMs());
}

static void test_recorder_caps_gap_filling_at_capacity() {
  env::Recorder<4> rec(1000);
  rec.add(0, Sample{20.0f, NAN, NAN});
  rec.tick(1000000);  // 停了很久：整圈都是缺失，旧读数不留在历史里
  TEST_ASSERT_EQUAL_UINT(4, rec.ring().size());
  for (size_t i = 0; i < 4; ++i) TEST_ASSERT_TRUE(isnan(env::unpack(rec.ring().at(i)).t));
  TEST_ASSERT_EQUAL_UINT32(1000000, rec.lastCloseMs());
  rec.add(1000500, Sample{25.0f, NAN, NAN});
  rec.tick(1001000);
  TEST_ASSERT_EQUAL_FLOAT(25.0f, env::unpack(rec.ring().at(3)).t);
}

static void test_recorder_gap_of_exactly_one_ring_keeps_reading() {
  env::Recorder<4> rec(1000);
  rec.add(0, Sample{20.0f, NAN, NAN});
  rec.tick(4000);  // 4 个桶到期：第一个有读数，后 3 个缺失
  TEST_ASSERT_EQUAL_UINT(4, rec.ring().size());
  TEST_ASSERT_EQUAL_FLOAT(20.0f, env::unpack(rec.ring().at(0)).t);
  TEST_ASSERT_TRUE(isnan(env::unpack(rec.ring().at(3)).t));
}

static void test_recorder_across_millis_wraparound() {
  env::Recorder<10> rec(1000);
  const uint32_t nearWrap = 0xFFFFFE00u;
  rec.add(nearWrap, Sample{20.0f, NAN, NAN});
  rec.add(nearWrap + 1500, Sample{22.0f, NAN, NAN});  // 已回绕
  TEST_ASSERT_EQUAL_UINT(1, rec.ring().size());
  rec.tick(nearWrap + 2000);
  TEST_ASSERT_EQUAL_UINT(2, rec.ring().size());
  TEST_ASSERT_EQUAL_FLOAT(22.0f, env::unpack(rec.ring().at(1)).t);
  TEST_ASSERT_EQUAL_UINT32(nearWrap + 2000, rec.lastCloseMs());
}

static void test_status_led_patterns() {
  // 故障：125ms 亮、125ms 灭
  TEST_ASSERT_TRUE(env::statusLed(0, false, true));
  TEST_ASSERT_FALSE(env::statusLed(130, false, true));
  TEST_ASSERT_TRUE(env::statusLed(260, false, true));
  // 正常且联网：每 2 秒亮 60ms
  TEST_ASSERT_TRUE(env::statusLed(2010, true, true));
  TEST_ASSERT_FALSE(env::statusLed(2100, true, true));
  TEST_ASSERT_FALSE(env::statusLed(2500, true, true));
  // 正常但未联网：每 0.5 秒亮 60ms
  TEST_ASSERT_TRUE(env::statusLed(2510, true, false));
  // 找板子：每秒亮 800ms，盖过传感器故障和未联网
  TEST_ASSERT_TRUE(env::statusLed(130, false, true, true));
  TEST_ASSERT_TRUE(env::statusLed(2500, true, false, true));
  TEST_ASSERT_FALSE(env::statusLed(2900, true, true, true));
}

static void test_identify_ends_and_can_be_restarted() {
  env::Identify id(30000);
  TEST_ASSERT_FALSE(id.active());
  id.start(0xFFFFFFF0u);  // 开始后不久 millis() 回绕
  id.tick(20000);
  TEST_ASSERT_TRUE(id.active());
  id.start(20000);  // 再收到一次，重新计时
  id.tick(49999);
  TEST_ASSERT_TRUE(id.active());
  id.tick(50000);
  TEST_ASSERT_FALSE(id.active());
  id.tick(20001);  // 结束以后，时钟转一圈也不会自己又开始
  TEST_ASSERT_FALSE(id.active());
}

static void test_payload_has_to_be_exact() {
  const uint8_t press[] = {'P', 'R', 'E', 'S', 'S', '!'};
  TEST_ASSERT_TRUE(env::payloadIs(press, 5, "PRESS"));
  TEST_ASSERT_FALSE(env::payloadIs(press, 6, "PRESS"));
  TEST_ASSERT_FALSE(env::payloadIs(press, 4, "PRESS"));
  TEST_ASSERT_FALSE(env::payloadIs(press, 0, "PRESS"));
  const uint8_t lower[] = {'p', 'r', 'e', 's', 's'};
  TEST_ASSERT_FALSE(env::payloadIs(lower, 5, "PRESS"));
}

static void test_node_id_is_sanitized_and_has_mac_suffix() {
  const uint8_t mac[6] = {0x24, 0x6F, 0x28, 0xA1, 0xB2, 0xC3};
  char id[32];
  env::makeNodeId(id, sizeof(id), "env-node", mac);
  TEST_ASSERT_EQUAL_STRING("env-node-a1b2c3", id);
  env::makeNodeId(id, sizeof(id), "  Living Room #2 ", mac);
  TEST_ASSERT_EQUAL_STRING("living-room-2-a1b2c3", id);
  env::makeNodeId(id, sizeof(id), "!!!", mac);
  TEST_ASSERT_EQUAL_STRING("node-a1b2c3", id);
  char small[12];
  env::makeNodeId(small, sizeof(small), "kitchen", mac);
  TEST_ASSERT_EQUAL_STRING("kitc-a1b2c3", small);  // 刚好 11 个字符
  char tiny[8];
  env::makeNodeId(tiny, sizeof(tiny), "kitchen", mac);
  TEST_ASSERT_EQUAL_STRING("a1b2c3", tiny);  // 名字放不下时不以连字符开头
  env::makeNodeId(tiny, 3, "kitchen", mac);
  TEST_ASSERT_EQUAL_STRING("", tiny);
}

static void test_parse_commands() {
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Help), static_cast<int>(env::parseCommand("help").cmd));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Help), static_cast<int>(env::parseCommand("?").cmd));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Status), static_cast<int>(env::parseCommand(" STATUS \r").cmd));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Net), static_cast<int>(env::parseCommand("wifi").cmd));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Reboot), static_cast<int>(env::parseCommand("reboot").cmd));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Setup), static_cast<int>(env::parseCommand("Setup").cmd));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Identify), static_cast<int>(env::parseCommand("identify").cmd));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Unknown), static_cast<int>(env::parseCommand("identify 5").cmd));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Forget), static_cast<int>(env::parseCommand(" forget ").cmd));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Unknown), static_cast<int>(env::parseCommand("forget 1").cmd));

  const env::Command h = env::parseCommand("history 12");
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::History), static_cast<int>(h.cmd));
  TEST_ASSERT_EQUAL(12, h.arg);
  TEST_ASSERT_EQUAL(-1, env::parseCommand("history").arg);
}

static void test_parse_rejects_bad_input() {
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::None), static_cast<int>(env::parseCommand("   ").cmd));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Unknown), static_cast<int>(env::parseCommand("history x").cmd));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Unknown), static_cast<int>(env::parseCommand("history -3").cmd));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Unknown), static_cast<int>(env::parseCommand("history 5x").cmd));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Unknown), static_cast<int>(env::parseCommand("status 1").cmd));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Unknown), static_cast<int>(env::parseCommand("statusx").cmd));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Unknown), static_cast<int>(env::parseCommand("averyveryverylongword").cmd));
}

static void test_line_buffer_handles_crlf_and_overflow() {
  env::LineBuffer<8> lb;
  const char* input = "status\r\n";
  bool done = false;
  for (const char* p = input; *p; ++p) {
    if (lb.feed(*p)) {
      TEST_ASSERT_FALSE(done);
      done = true;
      TEST_ASSERT_EQUAL_STRING("status", lb.line());
    }
  }
  TEST_ASSERT_TRUE(done);

  bool overflowLine = false;
  for (const char* p = "0123456789\n"; *p; ++p) {
    if (lb.feed(*p)) overflowLine = lb.overflowed();
  }
  TEST_ASSERT_TRUE(overflowLine);

  for (const char* p = "net\n"; *p; ++p) {
    if (lb.feed(*p)) {
      TEST_ASSERT_FALSE(lb.overflowed());
      TEST_ASSERT_EQUAL_STRING("net", lb.line());
    }
  }
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_sanitize_drops_implausible_values);
  RUN_TEST(test_calibrate_applies_offsets_and_clamps_humidity);
  RUN_TEST(test_dew_point_matches_reference_values);
  RUN_TEST(test_pack_round_trip_and_missing_values);
  RUN_TEST(test_accumulator_averages_each_field_separately);
  RUN_TEST(test_ring_keeps_newest_items_in_order);
  RUN_TEST(test_range_of_skips_missing_values);
  RUN_TEST(test_backoff_doubles_until_max_and_resets);
  RUN_TEST(test_backoff_survives_millis_wraparound);
  RUN_TEST(test_backoff_due_after_a_month);
  RUN_TEST(test_health_marks_fault_after_limit);
  RUN_TEST(test_recorder_closes_buckets_and_records_gaps);
  RUN_TEST(test_recorder_caps_gap_filling_at_capacity);
  RUN_TEST(test_recorder_gap_of_exactly_one_ring_keeps_reading);
  RUN_TEST(test_recorder_across_millis_wraparound);
  RUN_TEST(test_status_led_patterns);
  RUN_TEST(test_identify_ends_and_can_be_restarted);
  RUN_TEST(test_payload_has_to_be_exact);
  RUN_TEST(test_node_id_is_sanitized_and_has_mac_suffix);
  RUN_TEST(test_parse_commands);
  RUN_TEST(test_parse_rejects_bad_input);
  RUN_TEST(test_line_buffer_handles_crlf_and_overflow);
  return UNITY_END();
}
