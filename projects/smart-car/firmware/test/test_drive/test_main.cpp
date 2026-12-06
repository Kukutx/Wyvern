#include <unity.h>
#include "drive.h"

using namespace drive;

static const int DZ = 8, MAXD = 200, MIND = 60;

void setUp() {}
void tearDown() {}

void test_center_is_stop() {
  Wheels w = mix(0, 0, 100, DZ, MAXD, MIND);
  TEST_ASSERT_EQUAL(0, w.left);
  TEST_ASSERT_EQUAL(0, w.right);
  w = mix(5, -7, 100, DZ, MAXD, MIND);  // 死区内
  TEST_ASSERT_EQUAL(0, w.left);
  TEST_ASSERT_EQUAL(0, w.right);
}

void test_full_forward_and_back() {
  Wheels w = mix(0, 100, 100, DZ, MAXD, MIND);
  TEST_ASSERT_EQUAL(MAXD, w.left);
  TEST_ASSERT_EQUAL(MAXD, w.right);
  w = mix(0, -100, 100, DZ, MAXD, MIND);
  TEST_ASSERT_EQUAL(-MAXD, w.left);
  TEST_ASSERT_EQUAL(-MAXD, w.right);
}

void test_spin_in_place() {
  Wheels w = mix(100, 0, 100, DZ, MAXD, MIND);  // 右转：左轮前进，右轮后退
  TEST_ASSERT_EQUAL(MAXD, w.left);
  TEST_ASSERT_EQUAL(-MAXD, w.right);
}

void test_forward_right_arc_is_normalized() {
  Wheels w = mix(100, 100, 100, DZ, MAXD, MIND);
  TEST_ASSERT_EQUAL(MAXD, w.left);
  TEST_ASSERT_EQUAL(0, w.right);
}

void test_speed_scaling_and_min_duty() {
  Wheels w = mix(0, 100, 50, DZ, MAXD, MIND);
  TEST_ASSERT_EQUAL(100, w.left);
  w = mix(0, 10, 100, DZ, MAXD, MIND);  // 刚出死区：应至少 MIN_DUTY
  TEST_ASSERT_TRUE(w.left >= MIND);
  w = mix(0, 100, 0, DZ, MAXD, MIND);   // 速度档 0：不动
  TEST_ASSERT_EQUAL(0, w.left);
}

void test_obstacle_blocks_only_forward() {
  Wheels fwd = blockForward(Wheels{150, 150}, true);
  TEST_ASSERT_EQUAL(0, fwd.left);
  TEST_ASSERT_EQUAL(0, fwd.right);
  Wheels back = blockForward(Wheels{-150, -150}, true);
  TEST_ASSERT_EQUAL(-150, back.left);
  Wheels spin = blockForward(Wheels{150, -150}, true);
  TEST_ASSERT_EQUAL(150, spin.left);
  TEST_ASSERT_EQUAL(-150, spin.right);
  Wheels free = blockForward(Wheels{150, 150}, false);
  TEST_ASSERT_EQUAL(150, free.left);
}

void test_ramp() {
  TEST_ASSERT_EQUAL(12, rampToward(0, 200, 12));
  TEST_ASSERT_EQUAL(195, rampToward(190, 195, 12));
  TEST_ASSERT_EQUAL(-12, rampToward(0, -200, 12));
  TEST_ASSERT_EQUAL(50, rampToward(50, 50, 12));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_center_is_stop);
  RUN_TEST(test_full_forward_and_back);
  RUN_TEST(test_spin_in_place);
  RUN_TEST(test_forward_right_arc_is_normalized);
  RUN_TEST(test_speed_scaling_and_min_duty);
  RUN_TEST(test_obstacle_blocks_only_forward);
  RUN_TEST(test_ramp);
  return UNITY_END();
}
