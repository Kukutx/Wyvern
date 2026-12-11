// fan.h（温度换算、曲线、控制器、测速）和 settings.h（存储格式）的单元测试：pio test -e native
#include <math.h>
#include <string.h>
#include <unity.h>

#include "fan.h"
#include "settings.h"

using fan::State;

void setUp() {}
void tearDown() {}

static const fan::Ntc kNtc = {10000.0f, 10000.0f, 3950.0f};

static fan::Curve demoCurve() {
  fan::Curve c = {};
  c.count = 4;
  c.pts[0] = {25, 20};
  c.pts[1] = {35, 40};
  c.pts[2] = {45, 70};
  c.pts[3] = {55, 100};
  return c;
}

static fan::Policy demoPolicy() {
  fan::Policy p = {};
  p.minDuty = 20;
  p.allowStop = false;
  p.stopBelowC = 25.0f;
  p.startAboveC = 28.0f;
  p.kickMs = 1500;
  p.fallStepMs = 500;
  p.stallRpm = 200;
  p.spinUpMs = 3000;
  p.stallMs = 5000;
  return p;
}

// ---- NTC ----

static void test_ntc_known_points() {
  // 读数在正中间：NTC 阻值等于固定电阻 = R25，正好 25 °C
  TEST_ASSERT_FLOAT_WITHIN(0.05f, 25.0f, fan::ntcCelsius(2048, 4096, kNtc));
  // 50 °C 时 B3950 的 10k NTC 约 3588 Ω：读数 = 4095 × 3588 / 13588 ≈ 1081
  TEST_ASSERT_FLOAT_WITHIN(0.3f, 50.0f, fan::ntcCelsius(1081, 4095, kNtc));
  // 温度越高，NTC 阻值越小，读数越低
  TEST_ASSERT_TRUE(fan::ntcCelsius(1000, 4095, kNtc) > fan::ntcCelsius(2000, 4095, kNtc));
}

static void test_ntc_open_or_short_is_nan() {
  TEST_ASSERT_TRUE(isnan(fan::ntcCelsius(0, 4095, kNtc)));     // 短路
  TEST_ASSERT_TRUE(isnan(fan::ntcCelsius(4095, 4095, kNtc)));  // 开路
  TEST_ASSERT_TRUE(isnan(fan::ntcCelsius(4060, 4095, kNtc)));  // 贴近满量程
  TEST_ASSERT_TRUE(isnan(fan::ntcCelsius(100, 0, kNtc)));
  const fan::Ntc bad = {10000.0f, 0.0f, 3950.0f};
  TEST_ASSERT_TRUE(isnan(fan::ntcCelsius(2048, 4095, bad)));
}

// ---- 曲线 ----

static void test_curve_interpolates() {
  const fan::Curve c = demoCurve();
  TEST_ASSERT_EQUAL_UINT8(20, fan::curveDuty(c, 10.0f));   // 第一个点之前
  TEST_ASSERT_EQUAL_UINT8(20, fan::curveDuty(c, 25.0f));
  TEST_ASSERT_EQUAL_UINT8(30, fan::curveDuty(c, 30.0f));
  TEST_ASSERT_EQUAL_UINT8(55, fan::curveDuty(c, 40.0f));
  TEST_ASSERT_EQUAL_UINT8(100, fan::curveDuty(c, 55.0f));
  TEST_ASSERT_EQUAL_UINT8(100, fan::curveDuty(c, 90.0f));  // 最后一个点之后
  TEST_ASSERT_EQUAL_UINT8(100, fan::curveDuty(c, NAN));    // 读不到温度：全速
  fan::Curve bad = c;
  bad.pts[2].duty = 10;  // 占空比下降
  TEST_ASSERT_FALSE(fan::validCurve(bad));
  TEST_ASSERT_EQUAL_UINT8(100, fan::curveDuty(bad, 30.0f));
}

// ---- 控制器 ----

// 每秒更新一次，跑 seconds 秒，返回最后的占空比
static uint8_t run(fan::Controller& ctrl, uint32_t& now, uint32_t seconds, float t, uint16_t rpm,
                   int16_t manual = fan::kAuto) {
  uint8_t d = ctrl.duty();
  for (uint32_t i = 0; i < seconds; ++i) {
    d = ctrl.update(now, t, rpm, manual);
    now += 1000;
  }
  return d;
}

static void test_kick_then_follow_curve() {
  fan::Controller ctrl(demoCurve(), demoPolicy());
  uint32_t now = 0;
  TEST_ASSERT_EQUAL_UINT8(100, ctrl.update(now, 30.0f, 0, fan::kAuto));  // 启动先全速
  TEST_ASSERT_EQUAL(static_cast<int>(State::Kick), static_cast<int>(ctrl.state()));
  now += 1000;
  TEST_ASSERT_EQUAL_UINT8(100, ctrl.update(now, 30.0f, 1200, fan::kAuto));
  now += 1000;
  TEST_ASSERT_EQUAL_UINT8(30, ctrl.update(now, 30.0f, 1200, fan::kAuto));  // 冲击结束直接到曲线值
  TEST_ASSERT_EQUAL(static_cast<int>(State::Running), static_cast<int>(ctrl.state()));
}

static void test_min_duty_floor() {
  fan::Policy p = demoPolicy();
  p.minDuty = 35;
  fan::Controller ctrl(demoCurve(), p);
  uint32_t now = 0;
  TEST_ASSERT_EQUAL_UINT8(35, run(ctrl, now, 5, 20.0f, 900));
  ctrl.setMinDuty(90);  // 超过上限的按 60 算
  TEST_ASSERT_EQUAL_UINT8(fan::kMaxMinDuty, ctrl.policy().minDuty);
}

static void test_rise_is_immediate_fall_is_limited() {
  fan::Controller ctrl(demoCurve(), demoPolicy());
  uint32_t now = 0;
  run(ctrl, now, 5, 30.0f, 1200);
  TEST_ASSERT_EQUAL_UINT8(100, ctrl.update(now, 60.0f, 2000, fan::kAuto));  // 升温：立即全速
  now += 1000;
  // 降到 30 °C（目标 30%）：每 0.5 秒最多降 1%，1 秒降 2%
  TEST_ASSERT_EQUAL_UINT8(98, ctrl.update(now, 30.0f, 2000, fan::kAuto));
  now += 1000;
  TEST_ASSERT_EQUAL_UINT8(96, ctrl.update(now, 30.0f, 2000, fan::kAuto));
  now += 1000;
  // 70% 要降 35 秒
  TEST_ASSERT_EQUAL_UINT8(30, run(ctrl, now, 40, 30.0f, 2000));
}

static void test_stop_with_hysteresis() {
  fan::Policy p = demoPolicy();
  p.allowStop = true;
  fan::Controller ctrl(demoCurve(), p);
  uint32_t now = 0;
  TEST_ASSERT_EQUAL_UINT8(0, run(ctrl, now, 3, 26.0f, 0));  // 一开始低于启动温度：不转
  TEST_ASSERT_EQUAL(static_cast<int>(State::Stopped), static_cast<int>(ctrl.state()));
  TEST_ASSERT_EQUAL_UINT8(100, ctrl.update(now, 28.5f, 0, fan::kAuto));  // 超过 28 °C：冲击启动
  now += 1000;
  run(ctrl, now, 3, 28.5f, 900);
  TEST_ASSERT_EQUAL(static_cast<int>(State::Running), static_cast<int>(ctrl.state()));
  TEST_ASSERT_TRUE(run(ctrl, now, 3, 26.0f, 900) > 0);  // 迟滞区里继续转
  TEST_ASSERT_EQUAL_UINT8(0, run(ctrl, now, 1, 24.9f, 900));  // 低于 25 °C：停
  TEST_ASSERT_FALSE(ctrl.stalled());
}

static void test_sensor_fault_runs_full_speed() {
  fan::Controller ctrl(demoCurve(), demoPolicy());
  uint32_t now = 0;
  run(ctrl, now, 5, 30.0f, 1200);
  TEST_ASSERT_EQUAL_UINT8(100, ctrl.update(now, NAN, 1200, fan::kAuto));
  TEST_ASSERT_TRUE(ctrl.sensorFault());
  now += 1000;
  // 允许停转时，传感器故障也不能停
  fan::Policy p = demoPolicy();
  p.allowStop = true;
  fan::Controller stoppable(demoCurve(), p);
  TEST_ASSERT_EQUAL_UINT8(100, stoppable.update(0, NAN, 0, fan::kAuto));
}

static void test_stall_detection_and_recovery() {
  fan::Controller ctrl(demoCurve(), demoPolicy());
  uint32_t now = 0;
  run(ctrl, now, 2, 30.0f, 0);   // 冲击
  run(ctrl, now, 3, 30.0f, 0);   // 加速期内不判
  TEST_ASSERT_FALSE(ctrl.stalled());
  run(ctrl, now, 4, 30.0f, 0);
  TEST_ASSERT_FALSE(ctrl.stalled());  // 不到 5 秒
  TEST_ASSERT_EQUAL_UINT8(100, run(ctrl, now, 2, 30.0f, 0));
  TEST_ASSERT_TRUE(ctrl.stalled());  // 堵转：全速
  run(ctrl, now, 1, 30.0f, 1500);    // 转起来了
  TEST_ASSERT_FALSE(ctrl.stalled());
  // 转速瞬间掉一下不算
  run(ctrl, now, 2, 30.0f, 0);
  run(ctrl, now, 1, 30.0f, 1500);
  run(ctrl, now, 2, 30.0f, 0);
  TEST_ASSERT_FALSE(ctrl.stalled());
}

static void test_stall_check_off_without_tach() {
  fan::Policy p = demoPolicy();
  p.stallRpm = 0;
  fan::Controller ctrl(demoCurve(), p);
  uint32_t now = 0;
  TEST_ASSERT_EQUAL_UINT8(30, run(ctrl, now, 60, 30.0f, 0));
  TEST_ASSERT_FALSE(ctrl.stalled());
}

static void test_manual_mode() {
  fan::Controller ctrl(demoCurve(), demoPolicy());
  uint32_t now = 0;
  run(ctrl, now, 3, 30.0f, 1200, 50);
  TEST_ASSERT_EQUAL_UINT8(50, ctrl.duty());
  TEST_ASSERT_EQUAL_UINT8(10, run(ctrl, now, 1, 30.0f, 300, 10));  // 手动可以低于最低占空比，立即生效
  TEST_ASSERT_EQUAL_UINT8(10, run(ctrl, now, 10, 30.0f, 0, 10));   // 堵转只报告，不改手动值
  TEST_ASSERT_TRUE(ctrl.stalled());
  TEST_ASSERT_EQUAL_UINT8(0, run(ctrl, now, 1, 30.0f, 0, 0));      // 手动 0：停
  TEST_ASSERT_EQUAL(static_cast<int>(State::Stopped), static_cast<int>(ctrl.state()));
  TEST_ASSERT_EQUAL_UINT8(100, run(ctrl, now, 1, NAN, 0, 40));     // 手动 40：先冲击
  TEST_ASSERT_EQUAL_UINT8(40, run(ctrl, now, 2, NAN, 900, 40));    // 手动模式不受传感器故障影响
}

static void test_timing_across_millis_wraparound() {
  fan::Controller ctrl(demoCurve(), demoPolicy());
  uint32_t now = 0xFFFFF000u;  // 4 秒后 millis() 回绕
  run(ctrl, now, 6, 30.0f, 1200);
  TEST_ASSERT_EQUAL_UINT8(30, ctrl.duty());
  TEST_ASSERT_EQUAL(static_cast<int>(State::Running), static_cast<int>(ctrl.state()));
  run(ctrl, now, 9, 30.0f, 0);
  TEST_ASSERT_TRUE(ctrl.stalled());
}

// ---- 测速 ----

static void test_rpm_from_pulses() {
  TEST_ASSERT_EQUAL_UINT16(3000, fan::rpmFromPulses(100, 1000, 2));
  TEST_ASSERT_EQUAL_UINT16(1500, fan::rpmFromPulses(100, 2000, 2));
  TEST_ASSERT_EQUAL_UINT16(0, fan::rpmFromPulses(100, 0, 2));
  TEST_ASSERT_EQUAL_UINT16(0, fan::rpmFromPulses(100, 1000, 0));
  TEST_ASSERT_EQUAL_UINT16(0xFFFF, fan::rpmFromPulses(0xFFFFFFFFu, 1, 1));
}

static void test_pulse_filter() {
  fan::PulseFilter f;
  TEST_ASSERT_TRUE(f.accept(100, 1000));
  TEST_ASSERT_FALSE(f.accept(600, 1000));   // 0.5 ms 后的毛刺
  TEST_ASSERT_TRUE(f.accept(1100, 1000));
  fan::PulseFilter w;
  TEST_ASSERT_TRUE(w.accept(0xFFFFFF00u, 1000));
  TEST_ASSERT_FALSE(w.accept(0x00000100u, 1000));  // micros() 回绕后间隔 0.5 ms
  TEST_ASSERT_TRUE(w.accept(0x00000400u, 1000));
}

// ---- 存储格式 ----

static void test_settings_roundtrip() {
  settings::Settings s = {};
  s.curve = demoCurve();
  s.curve.pts[0].tempC = -10;
  s.minDuty = 25;
  uint8_t buf[settings::kSize];
  settings::encode(s, buf);
  settings::Settings out = {};
  TEST_ASSERT_TRUE(settings::decode(buf, sizeof(buf), out));
  TEST_ASSERT_EQUAL_UINT8(25, out.minDuty);
  TEST_ASSERT_EQUAL_UINT8(4, out.curve.count);
  TEST_ASSERT_EQUAL_INT8(-10, out.curve.pts[0].tempC);
  TEST_ASSERT_EQUAL_UINT8(100, out.curve.pts[3].duty);
}

static void test_settings_rejects_corruption() {
  settings::Settings s = {};
  s.curve = demoCurve();
  s.minDuty = 20;
  uint8_t buf[settings::kSize];
  settings::encode(s, buf);
  settings::Settings out = {};
  out.minDuty = 77;
  uint8_t erased[settings::kSize];
  memset(erased, 0xFF, sizeof(erased));  // 没写过的闪存
  TEST_ASSERT_FALSE(settings::decode(erased, sizeof(erased), out));
  for (size_t i = 0; i < settings::kSize; ++i) {  // 任何一个字节变了都能发现
    uint8_t copy[settings::kSize];
    memcpy(copy, buf, sizeof(copy));
    copy[i] ^= 0x10;
    TEST_ASSERT_FALSE(settings::decode(copy, sizeof(copy), out));
  }
  TEST_ASSERT_FALSE(settings::decode(buf, settings::kSize - 1, out));  // 长度不够
  TEST_ASSERT_EQUAL_UINT8(77, out.minDuty);                             // 失败时不改 out
  // CRC 对但内容无效（曲线只有一个点）也不收
  s.curve.count = 1;
  settings::encode(s, buf);
  TEST_ASSERT_FALSE(settings::decode(buf, sizeof(buf), out));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_ntc_known_points);
  RUN_TEST(test_ntc_open_or_short_is_nan);
  RUN_TEST(test_curve_interpolates);
  RUN_TEST(test_kick_then_follow_curve);
  RUN_TEST(test_min_duty_floor);
  RUN_TEST(test_rise_is_immediate_fall_is_limited);
  RUN_TEST(test_stop_with_hysteresis);
  RUN_TEST(test_sensor_fault_runs_full_speed);
  RUN_TEST(test_stall_detection_and_recovery);
  RUN_TEST(test_stall_check_off_without_tach);
  RUN_TEST(test_manual_mode);
  RUN_TEST(test_timing_across_millis_wraparound);
  RUN_TEST(test_rpm_from_pulses);
  RUN_TEST(test_pulse_filter);
  RUN_TEST(test_settings_roundtrip);
  RUN_TEST(test_settings_rejects_corruption);
  return UNITY_END();
}
