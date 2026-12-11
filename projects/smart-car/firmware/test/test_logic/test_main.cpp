// 码盘闭环、里程计、循迹决策、电池分级的单元测试（pio test -e native）
#include <unity.h>
#include "battery.h"
#include "closed_loop.h"
#include "line.h"
#include "odometry.h"

void setUp() {}
void tearDown() {}

// ---------- 闭环 ----------
static cl::Params P;

void test_straight_runs_until_target() {
  cl::Goal g;
  cl::start(g, cl::Kind::Straight, 1, 40, 150, 100, 200, 0, 5000);
  Wheels w = cl::step(g, 100, 200, 10, P);
  TEST_ASSERT_TRUE(g.running());
  TEST_ASSERT_EQUAL(150, w.left);
  TEST_ASSERT_EQUAL(150, w.right);
  w = cl::step(g, 140, 240, 500, P);
  TEST_ASSERT_EQUAL(cl::State::Done, g.state);
  TEST_ASSERT_EQUAL(0, w.left);
}

void test_straight_correction_and_reverse() {
  cl::Goal g;
  cl::start(g, cl::Kind::Straight, -1, 100, 150, 0, 0, 0, 5000);
  Wheels w = cl::step(g, 10, 0, 10, P);  // 左轮快 10 个脉冲
  TEST_ASSERT_TRUE(w.left > -150);       // 后退：左轮减速 → 绝对值变小
  TEST_ASSERT_TRUE(w.right < -150);
}

void test_slowdown_near_target() {
  cl::Goal g;
  cl::start(g, cl::Kind::Straight, 1, 100, 200, 0, 0, 0, 5000);
  Wheels w = cl::step(g, 94, 94, 10, P);  // 剩 6 个脉冲，小于 slowTicks=12
  TEST_ASSERT_TRUE(w.left < 200 && w.left >= P.minDuty);
}

void test_spin_wheels_opposite() {
  cl::Goal g;
  cl::start(g, cl::Kind::Spin, -1, 30, 140, 0, 0, 0, 5000);  // 左转
  Wheels w = cl::step(g, 0, 0, 10, P);
  TEST_ASSERT_EQUAL(-140, w.left);
  TEST_ASSERT_EQUAL(140, w.right);
  TEST_ASSERT_FALSE(g.forward());
}

void test_timeout_and_stall() {
  cl::Goal g;
  cl::start(g, cl::Kind::Straight, 1, 100, 150, 0, 0, 0, 1000);
  cl::step(g, 5, 5, 100, P);
  cl::step(g, 5, 5, 800, P);  // 700ms 没有新脉冲
  TEST_ASSERT_EQUAL(cl::State::Stalled, g.state);

  cl::start(g, cl::Kind::Straight, 1, 100, 150, 0, 0, 0, 1000);
  for (uint32_t t = 100, n = 1; t <= 1100; t += 100, n++) cl::step(g, n, n, t, P);
  TEST_ASSERT_EQUAL(cl::State::Timeout, g.state);
}

void test_cancel_only_running() {
  cl::Goal g;
  cl::start(g, cl::Kind::Straight, 1, 10, 150, 0, 0, 0, 1000);
  cl::cancel(g, cl::State::Blocked);
  TEST_ASSERT_EQUAL(cl::State::Blocked, g.state);
  cl::cancel(g, cl::State::Cancelled);  // 已结束，不再改
  TEST_ASSERT_EQUAL(cl::State::Blocked, g.state);
  TEST_ASSERT_EQUAL_STRING("blocked", cl::stateName(g.state));
}

// ---------- 里程计 ----------
void test_ticks_math() {
  float mpt = odo::mmPerTick(65.0f, 40);  // 65mm 轮子，20 槽双边沿
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 5.105f, mpt);
  TEST_ASSERT_EQUAL(98, odo::ticksForDistance(50, mpt));
  // 轮距 130mm 原地转 90°：每轮走 102mm ≈ 20 脉冲
  TEST_ASSERT_EQUAL(20, odo::ticksForSpin(90, 130, mpt));
}

void test_integrate_straight_and_spin() {
  Pose p;
  odo::integrate(p, 100, 100, 130);  // 直行 10cm
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 10.0f, p.y);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, p.x);
  float arc = odo::kPi * 130 / 4;    // 右转 90° 每轮弧长
  odo::integrate(p, arc, -arc, 130);
  TEST_ASSERT_FLOAT_WITHIN(0.1f, 90.0f, p.heading);
  odo::integrate(p, 100, 100, 130);  // 朝 +x 走 10cm
  TEST_ASSERT_FLOAT_WITHIN(0.05f, 10.0f, p.x);
  odo::integrate(p, -2 * arc, 2 * arc, 130);  // 左转 180°
  TEST_ASSERT_FLOAT_WITHIN(0.1f, 270.0f, p.heading);
}

// ---------- 循迹 ----------
void test_line_steer() {
  LineDecision d = lineSteer(false, true, false, 0);
  TEST_ASSERT_EQUAL(0, d.x);
  TEST_ASSERT_EQUAL(100, d.y);
  d = lineSteer(true, false, false, 0);
  TEST_ASSERT_TRUE(d.x < 0);
  TEST_ASSERT_EQUAL(-1, d.lastSide);
  d = lineSteer(false, true, false, d.lastSide);  // 回到正中仍记得线在左
  TEST_ASSERT_EQUAL(-1, d.lastSide);
  d = lineSteer(false, false, false, d.lastSide);  // 丢线：向左原地找
  TEST_ASSERT_TRUE(d.lost);
  TEST_ASSERT_EQUAL(-100, d.x);
  TEST_ASSERT_EQUAL(0, d.y);
  d = lineSteer(false, false, false, 0);
  TEST_ASSERT_TRUE(d.lost);
  TEST_ASSERT_EQUAL(0, d.x);
}

// ---------- 电池 ----------
void test_battery() {
  // 100k / 47k 分压，8.4V → 2.686V
  TEST_ASSERT_FLOAT_WITHIN(0.02f, 8.4f, batteryVolts(2686, 100, 47));
  BatteryLevel l = classifyBattery(7.4f, BatteryLevel::Unknown, 6.8f, 6.4f, 0.2f);
  TEST_ASSERT_EQUAL(BatteryLevel::Ok, l);
  l = classifyBattery(6.3f, l, 6.8f, 6.4f, 0.2f);
  TEST_ASSERT_EQUAL(BatteryLevel::Critical, l);
  l = classifyBattery(6.5f, l, 6.8f, 6.4f, 0.2f);  // 回差内，仍为 Critical
  TEST_ASSERT_EQUAL(BatteryLevel::Critical, l);
  l = classifyBattery(6.7f, l, 6.8f, 6.4f, 0.2f);
  TEST_ASSERT_EQUAL(BatteryLevel::Low, l);
  TEST_ASSERT_EQUAL(BatteryLevel::Unknown, classifyBattery(0.0f, l, 6.8f, 6.4f, 0.2f));
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 7.0f, smooth(0, 7.0f, 0.1f));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_straight_runs_until_target);
  RUN_TEST(test_straight_correction_and_reverse);
  RUN_TEST(test_slowdown_near_target);
  RUN_TEST(test_spin_wheels_opposite);
  RUN_TEST(test_timeout_and_stall);
  RUN_TEST(test_cancel_only_running);
  RUN_TEST(test_ticks_math);
  RUN_TEST(test_integrate_straight_and_spin);
  RUN_TEST(test_line_steer);
  RUN_TEST(test_battery);
  return UNITY_END();
}
