// bthome.h（广播包编码）和 beacon.h（电量、发送策略、睡眠间状态）的单元测试：pio test -e native
#include <math.h>
#include <string.h>
#include <unity.h>

#include "beacon.h"
#include "bthome.h"

using bthome::Reading;

void setUp() {}
void tearDown() {}

static Reading sample(float t, float h, uint16_t mv, uint8_t pct) {
  Reading r;
  r.temperatureC = t;
  r.humidityPct = h;
  r.batteryMv = mv;
  r.batteryPct = pct;
  return r;
}

// ---- bthome ----

static void test_service_data_matches_spec_example() {
  // 按 BTHome v2 规范手算：温度 25.06 °C = 2506 = 0x09CA，湿度 50.55 % = 5055 = 0x13BF，电压 3.074 V = 0x0C02
  uint8_t out[32];
  const size_t n = bthome::encodeServiceData(out, sizeof(out), sample(25.06f, 50.55f, 3074, 97), 7);
  const uint8_t expected[] = {0x40, 0x00, 0x07, 0x01, 0x61, 0x02, 0xCA, 0x09, 0x03, 0xBF, 0x13, 0x0C, 0x02, 0x0C};
  TEST_ASSERT_EQUAL_UINT(sizeof(expected), n);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(expected, out, n);
}

static void test_negative_temperature_and_missing_values() {
  uint8_t out[32];
  // -5.25 °C = -525 = 0xFDF3；没有湿度、没有电池时不发这两项
  const size_t n = bthome::encodeServiceData(out, sizeof(out), sample(-5.25f, NAN, 0, 0), 255);
  const uint8_t expected[] = {0x40, 0x00, 0xFF, 0x02, 0xF3, 0xFD};
  TEST_ASSERT_EQUAL_UINT(sizeof(expected), n);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(expected, out, n);
}

static void test_out_of_range_values_are_dropped() {
  uint8_t out[32];
  const size_t n = bthome::encodeServiceData(out, sizeof(out), sample(400.0f, 120.0f, 3700, 150), 1);
  bthome::Decoded d;
  TEST_ASSERT_TRUE(bthome::decodeServiceData(out, n, d));
  TEST_ASSERT_FALSE(d.hasTemperature);
  TEST_ASSERT_FALSE(d.hasHumidity);
  TEST_ASSERT_TRUE(d.hasBattery);
  TEST_ASSERT_EQUAL_UINT8(100, d.batteryPct);  // 超过 100 的电量按 100 发
}

static void test_advert_layout_and_name_truncation() {
  uint8_t adv[64];
  const size_t n = bthome::buildAdvert(adv, sizeof(adv), sample(21.5f, 40.0f, 3900, 70), 3, "Wyvern beacon long name");
  TEST_ASSERT_EQUAL_UINT(bthome::kLegacyMax, n);  // 名字截短到正好 31 字节
  const uint8_t head[] = {0x02, 0x01, 0x06, 0x11, 0x16, 0xD2, 0xFC, 0x40};
  TEST_ASSERT_EQUAL_UINT8_ARRAY(head, adv, sizeof(head));
  const size_t nameAt = 3 + 1 + adv[3];
  TEST_ASSERT_EQUAL_UINT8(0x08, adv[nameAt + 1]);
  TEST_ASSERT_EQUAL_UINT(n - nameAt - 1, adv[nameAt]);
  TEST_ASSERT_EQUAL_MEMORY("Wyvern", adv + nameAt + 2, 6);

  // 没有名字、空间不够时只放 Service Data
  TEST_ASSERT_EQUAL_UINT(3 + 4 + 14, bthome::buildAdvert(adv, sizeof(adv), sample(21.5f, 40.0f, 3900, 70), 3, nullptr));
  TEST_ASSERT_EQUAL_UINT(0, bthome::buildAdvert(adv, 20, sample(21.5f, 40.0f, 3900, 70), 3, "x"));
}

static void test_decode_rejects_bad_packets() {
  bthome::Decoded d;
  const uint8_t encrypted[] = {0x41, 0x00, 0x01};
  const uint8_t unsorted[] = {0x40, 0x02, 0x00, 0x01, 0x01, 0x10};
  const uint8_t truncated[] = {0x40, 0x02, 0x01};
  const uint8_t unknown[] = {0x40, 0x2D, 0x01};
  TEST_ASSERT_FALSE(bthome::decodeServiceData(encrypted, sizeof(encrypted), d));
  TEST_ASSERT_FALSE(bthome::decodeServiceData(unsorted, sizeof(unsorted), d));
  TEST_ASSERT_FALSE(bthome::decodeServiceData(truncated, sizeof(truncated), d));
  TEST_ASSERT_FALSE(bthome::decodeServiceData(unknown, sizeof(unknown), d));
}

static void test_hex() {
  const uint8_t p[] = {0x02, 0xAF, 0x10};
  char out[7];
  bthome::toHex(out, p, sizeof(p));
  TEST_ASSERT_EQUAL_STRING("02AF10", out);
}

// ---- beacon ----

static void test_liion_percent() {
  TEST_ASSERT_EQUAL_UINT8(0, beacon::liionPercent(3000));
  TEST_ASSERT_EQUAL_UINT8(0, beacon::liionPercent(3270));
  TEST_ASSERT_EQUAL_UINT8(50, beacon::liionPercent(3840));
  TEST_ASSERT_EQUAL_UINT8(100, beacon::liionPercent(4200));
  TEST_ASSERT_EQUAL_UINT8(100, beacon::liionPercent(4350));
  TEST_ASSERT_EQUAL_UINT8(83, beacon::liionPercent(4060));  // 80% 与 85% 之间插值
  uint8_t prev = 0;
  for (uint16_t mv = 3000; mv <= 4300; mv += 5) {  // 电压越高电量不会越低
    const uint8_t p = beacon::liionPercent(mv);
    TEST_ASSERT_TRUE(p >= prev);
    prev = p;
  }
}

static void test_battery_divider() {
  TEST_ASSERT_EQUAL_UINT16(3900, beacon::batteryMv(1950, 220000, 220000));
  TEST_ASSERT_EQUAL_UINT16(4200, beacon::batteryMv(1400, 200000, 100000));
  TEST_ASSERT_EQUAL_UINT16(0, beacon::batteryMv(1000, 100000, 0));
}

static void test_send_policy() {
  beacon::Policy p;  // 0.2 °C、2 %、3 个百分点、10 次
  const Reading base = sample(21.0f, 45.0f, 3900, 70);
  TEST_ASSERT_TRUE(beacon::shouldSend(base, false, base, 0, p));                         // 第一次
  TEST_ASSERT_FALSE(beacon::shouldSend(base, true, sample(21.1f, 46.0f, 3890, 69), 0, p));  // 变化太小
  TEST_ASSERT_TRUE(beacon::shouldSend(base, true, sample(21.2f, 45.0f, 3900, 70), 0, p));
  TEST_ASSERT_TRUE(beacon::shouldSend(base, true, sample(21.0f, 47.0f, 3900, 70), 0, p));
  TEST_ASSERT_TRUE(beacon::shouldSend(base, true, sample(21.0f, 45.0f, 3850, 67), 0, p));
  TEST_ASSERT_TRUE(beacon::shouldSend(base, true, sample(NAN, NAN, 3900, 70), 0, p));   // 传感器坏了也要告诉接收端
  TEST_ASSERT_TRUE(beacon::shouldSend(base, true, base, 9, p));                          // 第 10 次唤醒：心跳
  TEST_ASSERT_FALSE(beacon::shouldSend(base, true, base, 8, p));
}

static void test_on_wake_counts_and_packet_id_wraps() {
  beacon::Memory m;
  beacon::reset(m);
  beacon::Policy p;
  p.heartbeatWakes = 3;
  const Reading r = sample(20.0f, 50.0f, 0, 0);
  TEST_ASSERT_TRUE(beacon::onWake(m, r, p, false));
  TEST_ASSERT_EQUAL_UINT8(1, m.packetId);
  TEST_ASSERT_FALSE(beacon::onWake(m, r, p, false));
  TEST_ASSERT_FALSE(beacon::onWake(m, r, p, false));
  TEST_ASSERT_TRUE(beacon::onWake(m, r, p, false));  // 心跳
  TEST_ASSERT_EQUAL_UINT8(2, m.packetId);
  TEST_ASSERT_EQUAL_UINT32(4, m.wakes);
  TEST_ASSERT_EQUAL_UINT32(2, m.sends);

  m.packetId = 255;
  TEST_ASSERT_TRUE(beacon::onWake(m, r, p, true));
  TEST_ASSERT_EQUAL_UINT8(0, m.packetId);
}

static void test_slow_drift_is_eventually_sent() {
  // 和上次“发出”的读数比，而不是和上次测到的比：每次只变 0.1 °C，累计到 0.2 °C 就发
  beacon::Memory m;
  beacon::reset(m);
  beacon::Policy p;
  p.heartbeatWakes = 1000;
  TEST_ASSERT_TRUE(beacon::onWake(m, sample(20.0f, 50.0f, 0, 0), p, false));
  TEST_ASSERT_FALSE(beacon::onWake(m, sample(20.1f, 50.0f, 0, 0), p, false));
  TEST_ASSERT_TRUE(beacon::onWake(m, sample(20.2f, 50.0f, 0, 0), p, false));
}

static void test_memory_magic() {
  beacon::Memory m;
  memset(&m, 0, sizeof(m));  // 冷启动时 RTC 内存是 0
  TEST_ASSERT_FALSE(beacon::valid(m));
  beacon::reset(m);
  TEST_ASSERT_TRUE(beacon::valid(m));
  TEST_ASSERT_FALSE(m.haveLast);
  TEST_ASSERT_TRUE(isnan(m.lastT));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_service_data_matches_spec_example);
  RUN_TEST(test_negative_temperature_and_missing_values);
  RUN_TEST(test_out_of_range_values_are_dropped);
  RUN_TEST(test_advert_layout_and_name_truncation);
  RUN_TEST(test_decode_rejects_bad_packets);
  RUN_TEST(test_hex);
  RUN_TEST(test_liion_percent);
  RUN_TEST(test_battery_divider);
  RUN_TEST(test_send_policy);
  RUN_TEST(test_on_wake_counts_and_packet_id_wraps);
  RUN_TEST(test_slow_drift_is_eventually_sent);
  RUN_TEST(test_memory_magic);
  return UNITY_END();
}
