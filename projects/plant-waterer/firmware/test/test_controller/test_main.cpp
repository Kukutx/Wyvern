// controller.h 的单元测试：浇水状态机的各种情况。在电脑上运行：pio test -e native
#include <math.h>
#include <unity.h>

#include "controller.h"
#include "settings.h"

using plant::Controller;
using plant::Phase;

void setUp() {}
void tearDown() {}

static plant::Settings settings() {
  plant::Settings s = plant::defaults();
  s.startPct = 35;
  s.targetPct = 55;
  s.pulseS = 5;
  s.soakS = 60;
  s.maxPulses = 3;
  s.cooldownMin = 30;
  s.dailyMaxS = 120;
  plant::seal(s);
  return s;
}

// 以 100ms 步长推进时间，湿度和水箱状态保持不变
static void run(Controller& c, uint32_t& now, uint32_t ms, float moisture, const plant::Settings& s,
                bool tank = true) {
  for (uint32_t t = 0; t < ms; t += 100) {
    now += 100;  // 可能回绕
    c.update(now, moisture, tank, s);
  }
}

static void test_idle_when_soil_is_wet() {
  const plant::Settings s = settings();
  Controller c;
  uint32_t now = 0;
  c.begin(now);
  run(c, now, 10000, 60.0f, s);
  TEST_ASSERT_EQUAL(static_cast<int>(Phase::Idle), static_cast<int>(c.phase()));
  TEST_ASSERT_FALSE(c.pumpOn());
}

static void test_waits_for_readings_to_settle_before_starting() {
  const plant::Settings s = settings();
  Controller c;
  uint32_t now = 0;
  c.begin(now);
  run(c, now, 2900, 20.0f, s);
  TEST_ASSERT_FALSE(c.pumpOn());
  run(c, now, 200, 20.0f, s);
  TEST_ASSERT_TRUE(c.pumpOn());
}

static void test_full_cycle_reaches_target() {
  const plant::Settings s = settings();
  Controller c;
  uint32_t now = 0;
  c.begin(now);
  run(c, now, 3000, 30.0f, s);
  TEST_ASSERT_EQUAL(static_cast<int>(Phase::Watering), static_cast<int>(c.phase()));
  TEST_ASSERT_EQUAL_UINT8(1, c.pulse());
  run(c, now, 5000, 30.0f, s);
  TEST_ASSERT_EQUAL(static_cast<int>(Phase::Soaking), static_cast<int>(c.phase()));
  TEST_ASSERT_EQUAL_UINT32(5000, c.usedTodayMs());
  run(c, now, 60000, 45.0f, s);  // 没到目标，第二次开泵
  TEST_ASSERT_EQUAL(static_cast<int>(Phase::Watering), static_cast<int>(c.phase()));
  TEST_ASSERT_EQUAL_UINT8(2, c.pulse());
  run(c, now, 5000, 45.0f, s);
  run(c, now, 60000, 58.0f, s);  // 到目标，进入间隔等待
  TEST_ASSERT_EQUAL(static_cast<int>(Phase::Cooldown), static_cast<int>(c.phase()));
  TEST_ASSERT_UINT32_WITHIN(100, 30UL * 60000UL, c.remainingMs(now, s));
  run(c, now, 30UL * 60000UL, 30.0f, s);  // 间隔结束前不会再开泵
  TEST_ASSERT_FALSE(c.pumpOn());
  run(c, now, 3200, 30.0f, s);  // 间隔结束、读数稳定后开始下一轮
  TEST_ASSERT_TRUE(c.pumpOn());
}

static void test_locks_when_moisture_does_not_rise() {
  const plant::Settings s = settings();
  Controller c;
  uint32_t now = 0;
  c.begin(now);
  run(c, now, 3000 + 3 * 65000UL, 20.0f, s);  // 三次开泵，湿度不变
  TEST_ASSERT_EQUAL(static_cast<int>(Phase::Lockout), static_cast<int>(c.phase()));
  TEST_ASSERT_TRUE(c.locked());
  run(c, now, 60000, 20.0f, s, false);  // 锁定优先于缺水
  TEST_ASSERT_EQUAL(static_cast<int>(Phase::Lockout), static_cast<int>(c.phase()));
  TEST_ASSERT_FALSE(c.manualWater(now, s));
  TEST_ASSERT_TRUE(c.clearFault(now));
  run(c, now, 3100, 20.0f, s);
  TEST_ASSERT_TRUE(c.pumpOn());
}

static void test_small_rise_without_target_pauses_instead_of_locking() {
  const plant::Settings s = settings();
  Controller c;
  uint32_t now = 0;
  c.begin(now);
  run(c, now, 3000, 20.0f, s);
  run(c, now, 3 * 65000UL, 27.0f, s);  // 升了 7%，没到目标
  TEST_ASSERT_EQUAL(static_cast<int>(Phase::Cooldown), static_cast<int>(c.phase()));
  TEST_ASSERT_FALSE(c.locked());
}

static void test_tank_empty_stops_pump_and_resumes() {
  const plant::Settings s = settings();
  Controller c;
  uint32_t now = 0;
  c.begin(now);
  run(c, now, 3100, 20.0f, s);
  TEST_ASSERT_TRUE(c.pumpOn());
  run(c, now, 100, 20.0f, s, false);
  TEST_ASSERT_FALSE(c.pumpOn());
  TEST_ASSERT_EQUAL(static_cast<int>(Phase::TankEmpty), static_cast<int>(c.phase()));
  run(c, now, 1000, 20.0f, s);  // 加水后先等读数稳定
  TEST_ASSERT_EQUAL(static_cast<int>(Phase::Idle), static_cast<int>(c.phase()));
  run(c, now, 3000, 20.0f, s);
  TEST_ASSERT_TRUE(c.pumpOn());
}

static void test_sensor_fault_stops_pump_and_keeps_cooldown() {
  const plant::Settings s = settings();
  Controller c;
  uint32_t now = 0;
  c.begin(now);
  run(c, now, 3100, 20.0f, s);
  TEST_ASSERT_TRUE(c.pumpOn());
  run(c, now, 100, NAN, s);
  TEST_ASSERT_FALSE(c.pumpOn());
  TEST_ASSERT_EQUAL(static_cast<int>(Phase::SensorFault), static_cast<int>(c.phase()));
  run(c, now, 100, 20.0f, s);
  TEST_ASSERT_EQUAL(static_cast<int>(Phase::Idle), static_cast<int>(c.phase()));

  // 间隔等待中出现故障，恢复后继续等，不会提前浇
  Controller d;
  now = 0;
  d.begin(now);
  run(d, now, 3000 + 65000UL, 20.0f, s);
  run(d, now, 65000UL * 2, 60.0f, s);
  TEST_ASSERT_EQUAL(static_cast<int>(Phase::Cooldown), static_cast<int>(d.phase()));
  run(d, now, 1000, NAN, s);
  run(d, now, 1000, 20.0f, s);
  TEST_ASSERT_EQUAL(static_cast<int>(Phase::Cooldown), static_cast<int>(d.phase()));
}

static void test_daily_budget_limits_automatic_watering() {
  plant::Settings s = settings();
  s.dailyMaxS = 8;
  s.cooldownMin = 0;
  plant::seal(s);
  Controller c;
  uint32_t now = 0;
  c.begin(now);
  run(c, now, 3000 + 5000, 20.0f, s);  // 第一次 5 秒
  run(c, now, 60000, 30.0f, s);         // 第二次只剩 3 秒
  TEST_ASSERT_TRUE(c.pumpOn());
  run(c, now, 3000, 30.0f, s);
  TEST_ASSERT_FALSE(c.pumpOn());
  TEST_ASSERT_UINT32_WITHIN(100, 8000, c.usedTodayMs());
  run(c, now, 61000, 30.0f, s);
  TEST_ASSERT_TRUE(c.dailyLimitReached(s));
  run(c, now, 3600000UL, 20.0f, s);  // 上限到了，不再自动浇
  TEST_ASSERT_FALSE(c.pumpOn());

  // 手动浇水不受上限限制
  TEST_ASSERT_TRUE(c.manualWater(now, s));
  TEST_ASSERT_TRUE(c.pumpOn());
  run(c, now, 5000 + 60000, 20.0f, s);
  TEST_ASSERT_EQUAL(static_cast<int>(Phase::Idle), static_cast<int>(c.phase()));

  // 24 小时后用量清零
  run(c, now, plant::kDayMs, 60.0f, s);
  TEST_ASSERT_EQUAL_UINT32(0, c.usedTodayMs());
}

static void test_manual_water_and_stop() {
  const plant::Settings s = settings();
  Controller c;
  uint32_t now = 0;
  c.begin(now);
  run(c, now, 5000, 60.0f, s);
  TEST_ASSERT_TRUE(c.manualWater(now, s));
  TEST_ASSERT_EQUAL(static_cast<int>(plant::Trigger::Manual), static_cast<int>(c.trigger()));
  run(c, now, 1000, 60.0f, s);
  TEST_ASSERT_TRUE(c.pumpOn());
  TEST_ASSERT_FALSE(c.manualWater(now, s));  // 已经在浇
  TEST_ASSERT_TRUE(c.stop(now, s));
  TEST_ASSERT_FALSE(c.pumpOn());
  TEST_ASSERT_EQUAL(static_cast<int>(Phase::Cooldown), static_cast<int>(c.phase()));
  TEST_ASSERT_FALSE(c.stop(now, s));

  // 手动浇一次后回到原来的状态，不继续第二次
  TEST_ASSERT_TRUE(c.manualWater(now, s));
  run(c, now, 5000 + 60000, 20.0f, s);
  TEST_ASSERT_EQUAL(static_cast<int>(Phase::Cooldown), static_cast<int>(c.phase()));
}

static void test_survives_millis_wraparound() {
  const plant::Settings s = settings();
  Controller c;
  uint32_t now = 0xFFFFF000u;
  c.begin(now);
  run(c, now, 3100, 20.0f, s);  // 期间回绕到 0 附近
  TEST_ASSERT_TRUE(c.pumpOn());
  run(c, now, 5000, 20.0f, s);
  TEST_ASSERT_EQUAL(static_cast<int>(Phase::Soaking), static_cast<int>(c.phase()));
  TEST_ASSERT_UINT32_WITHIN(100, 5000, c.usedTodayMs());
}

// 以 1 分钟步长推进很长的时间（模拟连续运行数周）
static void runLong(Controller& c, uint32_t& now, uint32_t minutes, float moisture, const plant::Settings& s,
                    bool tank = true) {
  for (uint32_t i = 0; i < minutes; ++i) {
    now += 60000UL;
    c.update(now, moisture, tank, s);
  }
}

static const uint32_t kMinutesPerDay = 24UL * 60UL;

// 连续运行超过 24.8 天（millis() 有符号差值的有效范围）后土变干，仍要立即开始浇水
static void test_waters_after_a_month_of_wet_soil() {
  const plant::Settings s = settings();
  Controller c;
  uint32_t now = 0;
  c.begin(now);
  runLong(c, now, 30 * kMinutesPerDay, 60.0f, s);
  TEST_ASSERT_EQUAL(static_cast<int>(Phase::Idle), static_cast<int>(c.phase()));
  run(c, now, 3100, 20.0f, s);
  TEST_ASSERT_TRUE(c.pumpOn());
}

// 间隔等待中传感器故障持续一个月，恢复后不能因为旧的时间点再等几周
static void test_long_fault_does_not_extend_cooldown() {
  const plant::Settings s = settings();
  Controller c;
  uint32_t now = 0;
  c.begin(now);
  run(c, now, 3000 + 65000UL, 20.0f, s);
  run(c, now, 65000UL * 2, 60.0f, s);
  TEST_ASSERT_EQUAL(static_cast<int>(Phase::Cooldown), static_cast<int>(c.phase()));
  runLong(c, now, 30 * kMinutesPerDay, NAN, s);
  TEST_ASSERT_EQUAL(static_cast<int>(Phase::SensorFault), static_cast<int>(c.phase()));
  run(c, now, 100, 20.0f, s);
  TEST_ASSERT_EQUAL(static_cast<int>(Phase::Idle), static_cast<int>(c.phase()));
  TEST_ASSERT_EQUAL_UINT32(0, c.remainingMs(now, s));
  run(c, now, 3000, 20.0f, s);
  TEST_ASSERT_TRUE(c.pumpOn());
}

// 两次 update 间隔很久（比如一整天）：用量照样按 24 小时清零，阶段照样结束
static void test_large_time_steps() {
  plant::Settings s = settings();
  Controller c;
  uint32_t now = 0;
  c.begin(now);
  run(c, now, 3100, 20.0f, s);
  TEST_ASSERT_TRUE(c.pumpOn());
  now += 10UL * 60000UL;  // 10 分钟没有调用
  c.update(now, 20.0f, true, s);
  TEST_ASSERT_FALSE(c.pumpOn());
  TEST_ASSERT_EQUAL_UINT32(10UL * 60000UL + 100UL, c.usedTodayMs());
  now += 3UL * plant::kDayMs;
  c.update(now, 60.0f, true, s);
  TEST_ASSERT_EQUAL_UINT32(0, c.usedTodayMs());
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_idle_when_soil_is_wet);
  RUN_TEST(test_waits_for_readings_to_settle_before_starting);
  RUN_TEST(test_full_cycle_reaches_target);
  RUN_TEST(test_locks_when_moisture_does_not_rise);
  RUN_TEST(test_small_rise_without_target_pauses_instead_of_locking);
  RUN_TEST(test_tank_empty_stops_pump_and_resumes);
  RUN_TEST(test_sensor_fault_stops_pump_and_keeps_cooldown);
  RUN_TEST(test_daily_budget_limits_automatic_watering);
  RUN_TEST(test_manual_water_and_stop);
  RUN_TEST(test_survives_millis_wraparound);
  RUN_TEST(test_waters_after_a_month_of_wet_soil);
  RUN_TEST(test_long_fault_does_not_extend_cooldown);
  RUN_TEST(test_large_time_steps);
  return UNITY_END();
}
