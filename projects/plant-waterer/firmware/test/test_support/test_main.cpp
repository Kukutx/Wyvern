// soil.h、settings.h、button.h、console.h、display.h 的单元测试。在电脑上运行：pio test -e native
#include <math.h>
#include <string.h>
#include <unity.h>

#include "button.h"
#include "console.h"
#include "display.h"
#include "settings.h"
#include "soil.h"
#include "uptime.h"

using plant::Cmd;
using plant::Phase;
using plant::Press;

void setUp() {}
void tearDown() {}

// ---- soil ----

static void test_moisture_percent_for_capacitive_sensor() {
  const plant::Calibration c = {520, 260};
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, plant::moisturePercent(520, c));
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 100.0f, plant::moisturePercent(260, c));
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 50.0f, plant::moisturePercent(390, c));
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, plant::moisturePercent(560, c));    // 比空气还干，按 0
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 100.0f, plant::moisturePercent(240, c));  // 比水还湿，按 100
}

static void test_moisture_percent_for_inverted_sensor() {
  const plant::Calibration c = {100, 800};  // 越湿读数越大
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 50.0f, plant::moisturePercent(450, c));
}

static void test_implausible_readings_and_calibration() {
  const plant::Calibration c = {520, 260};
  TEST_ASSERT_TRUE(isnan(plant::moisturePercent(0, c)));     // 短路
  TEST_ASSERT_TRUE(isnan(plant::moisturePercent(1023, c)));  // 断线
  TEST_ASSERT_TRUE(isnan(plant::moisturePercent(700, c)));   // 离校准范围太远
  TEST_ASSERT_TRUE(isnan(plant::moisturePercent(NAN, c)));
  const plant::Calibration bad = {400, 380};
  TEST_ASSERT_FALSE(plant::calibrationValid(bad));
  TEST_ASSERT_TRUE(isnan(plant::moisturePercent(390, bad)));
}

static void test_smoother() {
  plant::Smoother sm(0.5f);
  TEST_ASSERT_TRUE(isnan(sm.value()));
  TEST_ASSERT_EQUAL_FLOAT(100.0f, sm.add(100));
  TEST_ASSERT_EQUAL_FLOAT(150.0f, sm.add(200));
  sm.reset();
  TEST_ASSERT_EQUAL_FLOAT(10.0f, sm.add(10));
}

// ---- settings ----

static void test_defaults_are_valid_and_sealed() {
  const plant::Settings s = plant::defaults();
  TEST_ASSERT_TRUE(plant::valid(s));
  TEST_ASSERT_EQUAL_UINT8(DEFAULT_START_PCT, s.startPct);
  TEST_ASSERT_EQUAL_UINT8(DEFAULT_TARGET_PCT, s.targetPct);
}

static void test_corrupted_settings_are_rejected() {
  plant::Settings s = plant::defaults();
  s.targetPct = 60;  // 改了值但没重新计算 CRC
  TEST_ASSERT_FALSE(plant::valid(s));
  plant::Settings blank;
  memset(&blank, 0xFF, sizeof(blank));  // 全新芯片的 EEPROM
  TEST_ASSERT_FALSE(plant::valid(blank));
  plant::Settings old = plant::defaults();
  old.version = 0;
  old.crc = plant::settingsCrc(old);
  TEST_ASSERT_FALSE(plant::valid(old));
}

static void test_crc16_reference_value() {
  // CRC-16/CCITT-FALSE 的标准校验值
  const uint8_t data[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
  TEST_ASSERT_EQUAL_HEX16(0x29B1, plant::crc16(data, sizeof(data)));
}

static void test_apply_setting() {
  plant::Settings s = plant::defaults();
  TEST_ASSERT_EQUAL(static_cast<int>(plant::SetResult::Ok), static_cast<int>(plant::applySetting(s, "target", 70)));
  TEST_ASSERT_EQUAL_UINT8(70, s.targetPct);
  TEST_ASSERT_TRUE(plant::valid(s));
  TEST_ASSERT_EQUAL(static_cast<int>(plant::SetResult::Ok), static_cast<int>(plant::applySetting(s, "soak", 120)));
  TEST_ASSERT_EQUAL_UINT16(120, s.soakS);
  TEST_ASSERT_EQUAL(static_cast<int>(plant::SetResult::Ok), static_cast<int>(plant::applySetting(s, "dry", 600)));
  TEST_ASSERT_EQUAL_INT16(600, s.rawDry);
  TEST_ASSERT_TRUE(plant::valid(s));
}

static void test_apply_setting_rejects_bad_values() {
  plant::Settings s = plant::defaults();
  const plant::Settings before = s;
  TEST_ASSERT_EQUAL(static_cast<int>(plant::SetResult::OutOfRange), static_cast<int>(plant::applySetting(s, "start", 80)));  // ≥ target
  TEST_ASSERT_EQUAL(static_cast<int>(plant::SetResult::OutOfRange), static_cast<int>(plant::applySetting(s, "pulse", 0)));
  TEST_ASSERT_EQUAL(static_cast<int>(plant::SetResult::OutOfRange), static_cast<int>(plant::applySetting(s, "pulse", 300)));
  TEST_ASSERT_EQUAL(static_cast<int>(plant::SetResult::OutOfRange), static_cast<int>(plant::applySetting(s, "soak", -1)));
  TEST_ASSERT_EQUAL(static_cast<int>(plant::SetResult::OutOfRange), static_cast<int>(plant::applySetting(s, "wet", DEFAULT_RAW_DRY)));
  TEST_ASSERT_EQUAL(static_cast<int>(plant::SetResult::OutOfRange), static_cast<int>(plant::applySetting(s, "daily", 70000)));
  TEST_ASSERT_EQUAL(static_cast<int>(plant::SetResult::UnknownKey), static_cast<int>(plant::applySetting(s, "speed", 1)));
  TEST_ASSERT_EQUAL_MEMORY(&before, &s, sizeof(s));  // 失败时不改动
}

// ---- button ----

static void test_button_short_and_long_press() {
  plant::Button b(30, 2000);
  uint32_t t = 0;
  TEST_ASSERT_EQUAL(static_cast<int>(Press::None), static_cast<int>(b.update(t, true)));
  t += 10;
  b.update(t, false);  // 抖动
  t += 10;
  b.update(t, true);
  t += 40;
  TEST_ASSERT_EQUAL(static_cast<int>(Press::None), static_cast<int>(b.update(t, true)));
  TEST_ASSERT_TRUE(b.held());
  t += 200;
  b.update(t, false);
  t += 40;
  TEST_ASSERT_EQUAL(static_cast<int>(Press::Short), static_cast<int>(b.update(t, false)));

  // 长按：按满 2 秒立即触发，松开时不再触发短按
  t += 100;
  b.update(t, true);
  t += 40;
  b.update(t, true);
  Press got = Press::None;
  for (int i = 0; i < 25 && got == Press::None; ++i) {
    t += 100;
    got = b.update(t, true);
  }
  TEST_ASSERT_EQUAL(static_cast<int>(Press::Long), static_cast<int>(got));
  t += 100;
  b.update(t, false);
  t += 40;
  TEST_ASSERT_EQUAL(static_cast<int>(Press::None), static_cast<int>(b.update(t, false)));
}

static void test_button_held_at_boot_does_not_fire() {
  plant::Button b(30, 2000);
  b.reset(true);
  uint32_t t = 0;
  for (int i = 0; i < 30; ++i) TEST_ASSERT_EQUAL(static_cast<int>(Press::None), static_cast<int>(b.update(t += 100, true)));
  b.update(t += 100, false);
  TEST_ASSERT_EQUAL(static_cast<int>(Press::None), static_cast<int>(b.update(t += 40, false)));
}

// ---- console ----

static void test_parse_commands() {
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Help), static_cast<int>(plant::parseCommand("help").cmd));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Status), static_cast<int>(plant::parseCommand("  STATUS \r").cmd));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Water), static_cast<int>(plant::parseCommand("water").cmd));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Stop), static_cast<int>(plant::parseCommand("stop").cmd));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Clear), static_cast<int>(plant::parseCommand("clear").cmd));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Defaults), static_cast<int>(plant::parseCommand("defaults").cmd));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::CalDry), static_cast<int>(plant::parseCommand("cal dry").cmd));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::CalWet), static_cast<int>(plant::parseCommand("Cal  WET").cmd));
  const plant::Command set = plant::parseCommand("set target 60");
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Set), static_cast<int>(set.cmd));
  TEST_ASSERT_EQUAL_STRING("target", set.key);
  TEST_ASSERT_EQUAL(60, set.value);
  TEST_ASSERT_EQUAL(-5, plant::parseCommand("set soak -5").value);
}

static void test_parse_rejects_bad_input() {
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::None), static_cast<int>(plant::parseCommand("   ").cmd));
  const char* bad[] = {"helpme", "help me", "cal", "cal moist", "set", "set target", "set target x",
                       "set target 60 70", "set target 6O", "averyveryverylongword", "set cooldownminutes 5"};
  for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
    TEST_ASSERT_EQUAL_MESSAGE(static_cast<int>(Cmd::Unknown), static_cast<int>(plant::parseCommand(bad[i]).cmd), bad[i]);
  }
}

static void test_line_buffer() {
  plant::LineBuffer<8> lb;
  int lines = 0;
  for (const char* p = "water\r\n"; *p; ++p) {
    if (lb.feed(*p)) {
      ++lines;
      TEST_ASSERT_EQUAL_STRING("water", lb.line());
    }
  }
  TEST_ASSERT_EQUAL(1, lines);
  bool overflow = false;
  for (const char* p = "set target 60\n"; *p; ++p) {
    if (lb.feed(*p)) overflow = lb.overflowed();
  }
  TEST_ASSERT_TRUE(overflow);
}

// ---- display ----

static plant::View view(Phase p) {
  plant::View v;
  v.moisture = 42.4f;
  v.startPct = 35;
  v.targetPct = 55;
  v.phase = p;
  v.pulse = 2;
  v.maxPulses = 5;
  v.remainingS = 4;
  v.usedTodayS = 10;
  v.dailyLimit = false;
  v.altPage = false;
  return v;
}

static void test_lcd_line1() {
  char out[17];
  plant::View v = view(Phase::Idle);
  plant::formatLine1(out, v);
  TEST_ASSERT_EQUAL_STRING("Soil  42%  35-55", out);
  v.moisture = 100.0f;
  v.targetPct = 100;
  plant::formatLine1(out, v);
  TEST_ASSERT_EQUAL_STRING("Soil 100% 35-100", out);
  v.moisture = NAN;
  plant::formatLine1(out, v);
  TEST_ASSERT_EQUAL_UINT(16, strlen(out));
  TEST_ASSERT_EQUAL_STRING("Soil  --% 35-100", out);
}

static void test_lcd_line2_by_phase() {
  char out[17];
  plant::View v = view(Phase::Watering);
  plant::formatLine2(out, v);
  TEST_ASSERT_EQUAL_STRING("Pump 2/5      4s", out);
  v.phase = Phase::Soaking;
  v.remainingS = 3000;
  plant::formatLine2(out, v);
  TEST_ASSERT_EQUAL_STRING("Soak 2/5     50m", out);
  v.phase = Phase::Cooldown;
  v.remainingS = 7300;
  plant::formatLine2(out, v);
  TEST_ASSERT_EQUAL_STRING("Pause         3h", out);
  v.phase = Phase::Idle;
  plant::formatLine2(out, v);
  TEST_ASSERT_EQUAL_STRING("Idle   today 10s", out);
  v.dailyLimit = true;
  plant::formatLine2(out, v);
  TEST_ASSERT_EQUAL_STRING("Daily limit hit ", out);
  v.phase = Phase::Lockout;
  plant::formatLine2(out, v);
  TEST_ASSERT_EQUAL_STRING("No moisture rise", out);
  v.altPage = true;
  plant::formatLine2(out, v);
  TEST_ASSERT_EQUAL_STRING("Hold btn: reset ", out);
  v.phase = Phase::TankEmpty;
  plant::formatLine2(out, v);
  TEST_ASSERT_EQUAL_STRING("Refill the tank ", out);
}

static void test_uptime_survives_millis_wraparound() {
  plant::Uptime up;
  TEST_ASSERT_EQUAL_UINT32(0, up.update(999));
  TEST_ASSERT_EQUAL_UINT32(1, up.update(1000));
  uint32_t now = 1000;
  for (uint32_t i = 0; i < 50UL * 24 * 360; ++i) {  // 每次 10 秒，共 50 天，期间 millis() 回绕
    now += 10000UL;
    up.update(now);
  }
  TEST_ASSERT_EQUAL_UINT32(1 + 50UL * 86400UL, up.seconds());
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_moisture_percent_for_capacitive_sensor);
  RUN_TEST(test_moisture_percent_for_inverted_sensor);
  RUN_TEST(test_implausible_readings_and_calibration);
  RUN_TEST(test_smoother);
  RUN_TEST(test_defaults_are_valid_and_sealed);
  RUN_TEST(test_corrupted_settings_are_rejected);
  RUN_TEST(test_crc16_reference_value);
  RUN_TEST(test_apply_setting);
  RUN_TEST(test_apply_setting_rejects_bad_values);
  RUN_TEST(test_button_short_and_long_press);
  RUN_TEST(test_button_held_at_boot_does_not_fire);
  RUN_TEST(test_parse_commands);
  RUN_TEST(test_parse_rejects_bad_input);
  RUN_TEST(test_line_buffer);
  RUN_TEST(test_lcd_line1);
  RUN_TEST(test_lcd_line2_by_phase);
  RUN_TEST(test_uptime_survives_millis_wraparound);
  return UNITY_END();
}
