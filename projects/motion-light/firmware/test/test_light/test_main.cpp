// light.h 的单元测试，在电脑上运行：pio test -e native
#include <unity.h>

#include "light.h"

using light::Mode;

void setUp() {}
void tearDown() {}

namespace {

const uint16_t kDark = 100;
const uint16_t kDusk = 380;  // 两个阈值之间
const uint16_t kBright = 800;

light::Params params(uint32_t fadeMs = 0) {
  light::Params p;
  p.darkBelow = 300;
  p.brightAbove = 450;
  p.confirmMs = 2000;
  p.holdMs = 60000;
  p.settleMs = 3000;
  p.fadeMs = fadeMs;
  return p;
}

// 按固定步长推进时间，模拟 loop() 里每 20 ms 调用一次
struct Rig {
  explicit Rig(const light::Params& p, uint32_t start = 0) : c(p), now(start) {}

  uint8_t step(uint16_t reading, bool motion, Mode mode = Mode::Auto) {
    return c.update(now, reading, motion, mode);
  }

  // 保持输入不变 ms 毫秒，返回最后的亮度
  uint8_t run(uint32_t ms, uint16_t reading, bool motion, Mode mode = Mode::Auto) {
    uint8_t level = c.level();
    for (uint32_t t = 0; t < ms; t += kStep) {
      now += kStep;
      level = step(reading, motion, mode);
    }
    return level;
  }

  static const uint32_t kStep = 20;
  light::Controller c;
  uint32_t now;
};

}  // namespace

static void test_params_need_a_gap() {
  light::Params p = params();
  TEST_ASSERT_TRUE(light::validParams(p));
  p.brightAbove = p.darkBelow;
  TEST_ASSERT_FALSE(light::validParams(p));
}

static void test_boot_judges_immediately() {
  Rig dark(params());
  dark.step(kDark, false);
  TEST_ASSERT_TRUE(dark.c.dark());
  TEST_ASSERT_EQUAL_UINT8(0, dark.c.level());  // 天黑但没人：不亮

  Rig bright(params());
  bright.step(kBright, false);
  TEST_ASSERT_FALSE(bright.c.dark());
}

static void test_motion_in_daylight_does_nothing() {
  Rig r(params());
  r.step(kBright, false);
  TEST_ASSERT_EQUAL_UINT8(0, r.run(5000, kBright, true));
}

static void test_motion_at_night_lights_then_holds() {
  Rig r(params());
  r.step(kDark, false);
  TEST_ASSERT_EQUAL_UINT8(255, r.run(20, kDark, true));
  r.run(1000, kDark, true);
  // 人走了：还亮 holdMs
  TEST_ASSERT_EQUAL_UINT8(255, r.run(59000, kDark, false));
  TEST_ASSERT_TRUE(r.c.holdLeftMs() > 0);
  TEST_ASSERT_TRUE(r.c.holdLeftMs() <= 1000);
  TEST_ASSERT_EQUAL_UINT8(0, r.run(1000, kDark, false));
  TEST_ASSERT_EQUAL_UINT32(0, r.c.holdLeftMs());
}

static void test_motion_again_restarts_hold() {
  Rig r(params());
  r.step(kDark, false);
  r.run(20, kDark, true);
  r.run(50000, kDark, false);
  r.run(20, kDark, true);  // 50 秒后又有人
  TEST_ASSERT_EQUAL_UINT8(255, r.run(50000, kDark, false));
  TEST_ASSERT_EQUAL_UINT8(0, r.run(11000, kDark, false));
}

static void test_motion_just_before_dark_still_counts() {
  // 傍晚有人刚经过，随后判定天黑：人可能还在附近，灯补亮到延时结束
  Rig r(params());
  r.step(kBright, false);
  r.run(1000, kBright, true);
  r.run(10000, kDark, false);  // 2 秒确认后天黑，此时离人走才 2 秒
  TEST_ASSERT_TRUE(r.c.dark());
  TEST_ASSERT_EQUAL_UINT8(255, r.c.level());
  TEST_ASSERT_EQUAL_UINT8(0, r.run(50000, kDark, false));
}

static void test_zero_hold_follows_sensor() {
  light::Params p = params();
  p.holdMs = 0;
  Rig r(p);
  r.step(kDark, false);
  TEST_ASSERT_EQUAL_UINT8(255, r.run(100, kDark, true));
  TEST_ASSERT_EQUAL_UINT8(0, r.run(20, kDark, false));
}

static void test_hysteresis_keeps_judgement_between_thresholds() {
  Rig r(params());
  r.step(kBright, false);
  r.run(10000, kDusk, false);  // 傍晚：读数在回差区，还算天亮
  TEST_ASSERT_FALSE(r.c.dark());
  r.run(10000, kDark, false);
  TEST_ASSERT_TRUE(r.c.dark());
  r.run(10000, kDusk, false);  // 清晨：读数回到回差区，还算天黑
  TEST_ASSERT_TRUE(r.c.dark());
  r.run(10000, kBright, false);
  TEST_ASSERT_FALSE(r.c.dark());
}

static void test_short_flash_is_ignored() {
  Rig r(params());
  r.step(kDark, false);
  r.run(1900, kBright, false);  // 车灯扫过 1.9 秒，不到确认时间
  TEST_ASSERT_TRUE(r.c.dark());
  r.run(100, kDark, false);  // 回暗，计时清零
  r.run(1900, kBright, false);
  TEST_ASSERT_TRUE(r.c.dark());
  r.run(200, kBright, false);  // 第二次持续超过 2 秒才算天亮：1.9 + 0.2 > 2
  TEST_ASSERT_FALSE(r.c.dark());
}

static void test_confirm_time_is_not_shortened_by_a_long_step() {
  // 两次调用之间隔了很久（比如 loop 被别的事卡住），越过阈值的那一步不算进确认时间
  light::Controller c(params());
  c.update(0, kDark, false, Mode::Auto);
  c.update(10000, kBright, false, Mode::Auto);
  TEST_ASSERT_TRUE(c.dark());
  c.update(11000, kBright, false, Mode::Auto);
  TEST_ASSERT_TRUE(c.dark());
  c.update(12000, kBright, false, Mode::Auto);
  TEST_ASSERT_FALSE(c.dark());
}

static void test_own_light_does_not_count_as_daylight() {
  Rig r(params());
  r.step(kDark, false);
  r.run(20, kDark, true);
  // 灯亮后照到光敏电阻，读数很高：不改判断，灯一直亮到延时结束
  TEST_ASSERT_EQUAL_UINT8(255, r.run(59000, kBright, false));
  TEST_ASSERT_TRUE(r.c.dark());
  TEST_ASSERT_EQUAL_UINT8(0, r.run(2000, kDark, false));
  // 灯灭后等 settleMs 才重新判断；这期间有人来，灯照样亮
  TEST_ASSERT_EQUAL_UINT8(255, r.run(20, kDark, true));
}

static void test_judges_again_after_settle() {
  Rig r(params());
  r.step(kDark, false);
  r.run(20, kDark, true);
  r.run(60000, kDark, false);  // 延时结束，灯灭
  TEST_ASSERT_EQUAL_UINT8(0, r.c.level());
  r.run(2900, kBright, false);  // 天真的亮了，但还在 settle 时间内
  TEST_ASSERT_TRUE(r.c.dark());
  r.run(2200, kBright, false);  // settle 结束后再确认 2 秒
  TEST_ASSERT_FALSE(r.c.dark());
  TEST_ASSERT_EQUAL_UINT8(0, r.run(1000, kBright, true));
}

static void test_zero_settle_still_waits_for_lamp_off() {
  light::Params p = params(1000);
  p.settleMs = 0;
  Rig r(p);
  r.step(kDark, false);
  r.run(1000, kDark, true);
  r.run(60000, kDark, false);  // 延时到了，开始渐灭
  TEST_ASSERT_FALSE(r.c.on());
  r.run(900, kBright, false);  // 渐灭中灯光照到光敏电阻：不算天亮
  TEST_ASSERT_TRUE(r.c.level() > 0);
  TEST_ASSERT_TRUE(r.c.dark());
  r.run(2200, kBright, false);  // 灯全灭后再确认 2 秒
  TEST_ASSERT_FALSE(r.c.dark());
}

static void test_modes_override_auto() {
  Rig r(params());
  r.step(kBright, false);
  TEST_ASSERT_EQUAL_UINT8(255, r.run(20, kBright, false, Mode::On));
  TEST_ASSERT_EQUAL_UINT8(0, r.run(20, kBright, false, Mode::Auto));
  r.run(10000, kDark, false);
  TEST_ASSERT_EQUAL_UINT8(0, r.run(20, kDark, true, Mode::Off));
  TEST_ASSERT_EQUAL_UINT8(255, r.run(20, kDark, true, Mode::Auto));
}

static void test_fade_takes_fade_time() {
  Rig r(params(1000));
  r.step(kDark, false);
  r.run(500, kDark, true);
  const uint8_t half = r.c.level();
  TEST_ASSERT_TRUE(half >= 120 && half <= 135);
  TEST_ASSERT_EQUAL_UINT8(255, r.run(500, kDark, true));
  TEST_ASSERT_TRUE(r.c.on());
  // 渐灭：on() 立刻变 false，亮度慢慢降
  r.run(60000, kDark, false);
  TEST_ASSERT_FALSE(r.c.on());
  TEST_ASSERT_TRUE(r.c.level() > 0);
  TEST_ASSERT_EQUAL_UINT8(0, r.run(1000, kDark, false));
}

static void test_fade_reverses_midway() {
  Rig r(params(1000));
  r.step(kDark, false);
  r.run(400, kDark, false, Mode::On);
  const uint8_t peak = r.c.level();
  TEST_ASSERT_TRUE(peak > 90 && peak < 115);
  r.run(200, kDark, false, Mode::Off);
  TEST_ASSERT_TRUE(r.c.level() < peak);
  TEST_ASSERT_EQUAL_UINT8(0, r.run(400, kDark, false, Mode::Off));
}

static void test_fade_survives_huge_step() {
  light::Controller c(params(1000));
  c.update(0, kDark, false, Mode::On);
  TEST_ASSERT_EQUAL_UINT8(255, c.update(3000000000UL, kDark, false, Mode::On));  // 一步跨过 34 天也不溢出
}

static void test_millis_wraparound() {
  Rig r(params(), 0xFFFFFF00UL);  // 约 256 毫秒后 millis() 回绕
  r.step(kDark, false);
  r.run(20, kDark, true);
  TEST_ASSERT_EQUAL_UINT8(255, r.run(59000, kDark, false));
  TEST_ASSERT_EQUAL_UINT8(0, r.run(1000, kDark, false));
}

static void test_months_without_anyone() {
  // 几个月没人：没人的时长停在上限，不会绕回“刚有人”而误亮
  light::Controller c(params());
  uint32_t now = 0;
  c.update(now, kDark, false, Mode::Auto);
  for (int i = 0; i < 200; ++i) {
    now += 3600000UL;  // 每步 1 小时，共约 8 天……
    TEST_ASSERT_EQUAL_UINT8(0, c.update(now, kDark, false, Mode::Auto));
  }
  for (int i = 0; i < 100; ++i) {
    now += 4000000000UL;  // ……再加上约 4600 天
    TEST_ASSERT_EQUAL_UINT8(0, c.update(now, kDark, false, Mode::Auto));
  }
  TEST_ASSERT_EQUAL_UINT32(light::kNever, c.idleMs());
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_params_need_a_gap);
  RUN_TEST(test_boot_judges_immediately);
  RUN_TEST(test_motion_in_daylight_does_nothing);
  RUN_TEST(test_motion_at_night_lights_then_holds);
  RUN_TEST(test_motion_again_restarts_hold);
  RUN_TEST(test_motion_just_before_dark_still_counts);
  RUN_TEST(test_zero_hold_follows_sensor);
  RUN_TEST(test_hysteresis_keeps_judgement_between_thresholds);
  RUN_TEST(test_short_flash_is_ignored);
  RUN_TEST(test_confirm_time_is_not_shortened_by_a_long_step);
  RUN_TEST(test_own_light_does_not_count_as_daylight);
  RUN_TEST(test_judges_again_after_settle);
  RUN_TEST(test_zero_settle_still_waits_for_lamp_off);
  RUN_TEST(test_modes_override_auto);
  RUN_TEST(test_fade_takes_fade_time);
  RUN_TEST(test_fade_reverses_midway);
  RUN_TEST(test_fade_survives_huge_step);
  RUN_TEST(test_millis_wraparound);
  RUN_TEST(test_months_without_anyone);
  return UNITY_END();
}
