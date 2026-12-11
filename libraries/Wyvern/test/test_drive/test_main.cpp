// 底盘相关纯逻辑：diff_drive / drive_goal / odometry / line_follow
#include <unity.h>

#include <wyvern_diff_drive.h>
#include <wyvern_drive_goal.h>
#include <wyvern_line_follow.h>
#include <wyvern_odometry.h>

using namespace wyvern;

static const DriveLimits LIM = {8, 200, 60};

void setUp() {}
void tearDown() {}

// ---------- diff_drive ----------
void test_center_is_stop() {
  TEST_ASSERT_TRUE(arcadeMix(0, 0, 100, LIM) == (Wheels{0, 0}));
  TEST_ASSERT_TRUE(arcadeMix(5, -7, 100, LIM) == (Wheels{0, 0}));  // 死区内
}

void test_full_forward_and_back() {
  TEST_ASSERT_TRUE(arcadeMix(0, 100, 100, LIM) == (Wheels{200, 200}));
  TEST_ASSERT_TRUE(arcadeMix(0, -100, 100, LIM) == (Wheels{-200, -200}));
}

void test_spin_and_arc() {
  TEST_ASSERT_TRUE(arcadeMix(100, 0, 100, LIM) == (Wheels{200, -200}));  // 右转：左进右退
  TEST_ASSERT_TRUE(arcadeMix(100, 100, 100, LIM) == (Wheels{200, 0}));   // 归一化后保持比例
}

void test_speed_scaling_and_min_duty() {
  TEST_ASSERT_EQUAL(100, arcadeMix(0, 100, 50, LIM).left);
  TEST_ASSERT_TRUE(arcadeMix(0, 10, 100, LIM).left >= LIM.minDuty);  // 刚出死区至少能起步
  TEST_ASSERT_EQUAL(0, arcadeMix(0, 100, 0, LIM).left);              // 速度档 0 不动
  TEST_ASSERT_EQUAL(LIM.minDuty, arcadeMix(0, 100, 20, LIM).left);   // 档位低于起步占空比时取起步值
  DriveLimits wild = {8, 999, -5};                                   // 越界参数被限幅
  TEST_ASSERT_EQUAL(255, arcadeMix(0, 100, 100, wild).left);
}

void test_tank_mix() {
  TEST_ASSERT_TRUE(tankMix(100, -100, 100, LIM) == (Wheels{200, -200}));
  TEST_ASSERT_TRUE(tankMix(3, 3, 100, LIM) == (Wheels{0, 0}));
}

void test_obstacle_blocks_only_forward() {
  TEST_ASSERT_TRUE(blockForward(Wheels{150, 150}, true) == (Wheels{0, 0}));
  TEST_ASSERT_TRUE(blockForward(Wheels{-150, -150}, true) == (Wheels{-150, -150}));
  TEST_ASSERT_TRUE(blockForward(Wheels{150, -150}, true) == (Wheels{150, -150}));  // 原地转不拦
  TEST_ASSERT_TRUE(blockForward(Wheels{200, -50}, true) == (Wheels{0, -50}));      // 前进弧线只留后退分量
  TEST_ASSERT_TRUE(blockForward(Wheels{150, 150}, false) == (Wheels{150, 150}));
  TEST_ASSERT_TRUE(isNetForward(Wheels{10, 0}));
  TEST_ASSERT_FALSE(isNetForward(Wheels{10, -10}));
}

void test_ramp_wheels() {
  TEST_ASSERT_TRUE(rampToward(Wheels{0, 0}, Wheels{200, -200}, 12) == (Wheels{12, -12}));
  TEST_ASSERT_TRUE(rampToward(Wheels{195, 5}, Wheels{200, 0}, 12) == (Wheels{200, 0}));
}

// ---------- drive_goal ----------
static DriveGoalParams P;

void test_goal_straight_until_target() {
  DriveGoal g;
  g.start(DriveGoal::Straight, 1, 40, 150, 100, 200, 0, 5000);
  Wheels w = g.step(100, 200, 10, P);
  TEST_ASSERT_TRUE(g.running());
  TEST_ASSERT_TRUE(w == (Wheels{150, 150}));
  TEST_ASSERT_EQUAL(500, g.progressPermille(120, 220));
  w = g.step(140, 240, 500, P);
  TEST_ASSERT_EQUAL(DriveGoal::Done, g.state());
  TEST_ASSERT_TRUE(w == (Wheels{0, 0}));
  TEST_ASSERT_EQUAL(1000, g.progressPermille(999, 999));
}

void test_goal_correction_and_reverse() {
  DriveGoal g;
  g.start(DriveGoal::Straight, -1, 100, 150, 0, 0, 0, 5000);
  Wheels w = g.step(10, 0, 10, P);  // 左轮快 10 个脉冲
  TEST_ASSERT_TRUE(w.left > -150);  // 后退：左轮减速 → 绝对值变小
  TEST_ASSERT_TRUE(w.right < -150);
  TEST_ASSERT_FALSE(g.forward());
}

void test_goal_slowdown_near_target() {
  DriveGoal g;
  g.start(DriveGoal::Straight, 1, 100, 200, 0, 0, 0, 5000);
  Wheels w = g.step(94, 94, 10, P);  // 剩 6 个脉冲，小于 slowTicks=12
  TEST_ASSERT_TRUE(w.left < 200 && w.left >= P.minDuty);
  TEST_ASSERT_TRUE(g.forward());
}

void test_goal_spin_wheels_opposite() {
  DriveGoal g;
  g.start(DriveGoal::Spin, -1, 30, 140, 0, 0, 0, 5000);  // 左转
  TEST_ASSERT_TRUE(g.step(0, 0, 10, P) == (Wheels{-140, 140}));
}

void test_goal_timeout_and_stall() {
  DriveGoal g;
  g.start(DriveGoal::Straight, 1, 100, 150, 0, 0, 0, 1000);
  g.step(5, 5, 100, P);
  g.step(5, 5, 800, P);  // 700ms 没有新脉冲
  TEST_ASSERT_EQUAL(DriveGoal::Stalled, g.state());

  g.start(DriveGoal::Straight, 1, 100, 150, 0, 0, 0, 1000);
  for (uint32_t t = 100, n = 1; t <= 1100; t += 100, n++) g.step(n, n, t, P);
  TEST_ASSERT_EQUAL(DriveGoal::Timeout, g.state());

  g.start(DriveGoal::Straight, 1, 100, 150, 0, 0, 0xFFFFFF00u, 1000);  // 截止时间跨 millis() 回绕
  g.step(1, 1, 0x10, P);
  TEST_ASSERT_TRUE(g.running());

  DriveGoalParams slow = P;
  slow.stallMs = 0xFFFFFFFFu;
  g.start(DriveGoal::Straight, 1, 100, 150, 0, 0, 0, 0x90000000u);  // 超过 2^31 的超时也按字面理解
  g.step(1, 1, 0x80000010u, slow);
  TEST_ASSERT_TRUE(g.running());
  g.step(2, 2, 0x90000001u, slow);
  TEST_ASSERT_EQUAL(DriveGoal::Timeout, g.state());
}

void test_goal_cancel_only_running() {
  DriveGoal g;
  g.start(DriveGoal::Straight, 1, 10, 150, 0, 0, 0, 1000);
  g.cancel(DriveGoal::Blocked);
  TEST_ASSERT_EQUAL(DriveGoal::Blocked, g.state());
  g.cancel(DriveGoal::Cancelled);  // 已结束，不再改
  TEST_ASSERT_EQUAL(DriveGoal::Blocked, g.state());
  TEST_ASSERT_EQUAL_STRING("blocked", DriveGoal::stateName(g.state()));
  const DriveGoal::State all[] = {DriveGoal::Idle,    DriveGoal::Running, DriveGoal::Done,     DriveGoal::Blocked,
                                  DriveGoal::Timeout, DriveGoal::Stalled, DriveGoal::Cancelled};
  const char* names[] = {"idle", "run", "done", "blocked", "timeout", "stalled", "cancel"};
  for (unsigned i = 0; i < sizeof(all) / sizeof(all[0]); i++) {
    TEST_ASSERT_EQUAL_STRING(names[i], DriveGoal::stateName(all[i]));
  }
  g.start(DriveGoal::Spin, 1, 0, 150, 0, 0, 0, 1000);  // 0 脉冲：直接完成
  TEST_ASSERT_EQUAL(DriveGoal::Done, g.state());
}

// ---------- odometry ----------
void test_ticks_math() {
  float mpt = mmPerTick(65.0f, 40);  // 65mm 轮子，20 槽双边沿
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 5.105f, mpt);
  TEST_ASSERT_EQUAL(98, ticksForDistance(50, mpt));
  TEST_ASSERT_EQUAL(98, ticksForDistance(-50, mpt));
  TEST_ASSERT_EQUAL(20, ticksForSpin(90, 130, mpt));  // 轮距 130mm 原地转 90°
  TEST_ASSERT_EQUAL(0, ticksForDistance(50, 0.0f));
  // 超出 32 位范围取上限，NaN 取 0，不做未定义的转换
  TEST_ASSERT_EQUAL(2147483520L, ticksForDistance(1e30f, mpt));
  TEST_ASSERT_EQUAL(2147483520L, ticksForSpin(INFINITY, 130, mpt));
  TEST_ASSERT_EQUAL(0, ticksForDistance(NAN, mpt));
  TEST_ASSERT_EQUAL(0, ticksForSpin(90, 130, NAN));
  TEST_ASSERT_EQUAL_FLOAT(0.0f, mmPerTick(65.0f, 0));
}

void test_wrap_and_diff() {
  TEST_ASSERT_FLOAT_WITHIN(1e-3f, 10.0f, wrap360(370.0f));
  TEST_ASSERT_FLOAT_WITHIN(1e-3f, 350.0f, wrap360(-10.0f));
  TEST_ASSERT_FLOAT_WITHIN(1e-3f, 0.0f, wrap360(720.0f));
  float big = wrap360(1e30f);  // 巨大输入也立即返回
  TEST_ASSERT_TRUE(big >= 0.0f && big < 360.0f);
  TEST_ASSERT_FLOAT_WITHIN(1e-3f, -20.0f, angleDiff(10.0f, 30.0f));
  TEST_ASSERT_FLOAT_WITHIN(1e-3f, 20.0f, angleDiff(10.0f, 350.0f));
  TEST_ASSERT_FLOAT_WITHIN(1e-3f, 180.0f, angleDiff(180.0f, 0.0f));
}

void test_integrate_straight_and_spin() {
  Pose p;
  integrate(p, 100, 100, 130);  // 直行 10cm
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 10.0f, p.y);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, p.x);
  float arc = kPi * 130 / 4;  // 右转 90° 每轮弧长
  integrate(p, arc, -arc, 130);
  TEST_ASSERT_FLOAT_WITHIN(0.1f, 90.0f, p.heading);
  integrate(p, 100, 100, 130);  // 朝 +x 走 10cm
  TEST_ASSERT_FLOAT_WITHIN(0.05f, 10.0f, p.x);
  integrate(p, -2 * arc, 2 * arc, 130);  // 左转 180°
  TEST_ASSERT_FLOAT_WITHIN(0.1f, 270.0f, p.heading);
  Pose q = p;
  integrate(q, 50, 50, 0);  // 轮距无效：不动
  TEST_ASSERT_EQUAL_FLOAT(p.x, q.x);
}

// ---------- line_follow ----------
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
  d = lineSteer(false, false, true, 0, 40, 50);  // 自定义修正量
  TEST_ASSERT_EQUAL(40, d.x);
  TEST_ASSERT_EQUAL(50, d.y);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_center_is_stop);
  RUN_TEST(test_full_forward_and_back);
  RUN_TEST(test_spin_and_arc);
  RUN_TEST(test_speed_scaling_and_min_duty);
  RUN_TEST(test_tank_mix);
  RUN_TEST(test_obstacle_blocks_only_forward);
  RUN_TEST(test_ramp_wheels);
  RUN_TEST(test_goal_straight_until_target);
  RUN_TEST(test_goal_correction_and_reverse);
  RUN_TEST(test_goal_slowdown_near_target);
  RUN_TEST(test_goal_spin_wheels_opposite);
  RUN_TEST(test_goal_timeout_and_stall);
  RUN_TEST(test_goal_cancel_only_running);
  RUN_TEST(test_ticks_math);
  RUN_TEST(test_wrap_and_diff);
  RUN_TEST(test_integrate_straight_and_spin);
  RUN_TEST(test_line_steer);
  return UNITY_END();
}
