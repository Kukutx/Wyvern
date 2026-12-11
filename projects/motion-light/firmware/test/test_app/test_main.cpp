// app.h 的单元测试，在电脑上运行：pio test -e native
#include <unity.h>

#include "app.h"

using app::Cmd;

void setUp() {}
void tearDown() {}

static void test_parse_commands() {
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Help), static_cast<int>(app::parseCommand("help")));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Help), static_cast<int>(app::parseCommand("?")));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Status), static_cast<int>(app::parseCommand("status")));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::LedOn), static_cast<int>(app::parseCommand("led on")));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::LedOff), static_cast<int>(app::parseCommand("led off")));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::LedAuto), static_cast<int>(app::parseCommand("led auto")));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::ModeAuto), static_cast<int>(app::parseCommand("mode auto")));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::ModeOn), static_cast<int>(app::parseCommand("mode on")));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::ModeOff), static_cast<int>(app::parseCommand("mode off")));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::WatchOn), static_cast<int>(app::parseCommand("watch on")));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::WatchOff), static_cast<int>(app::parseCommand("watch off")));
}

static void test_parse_is_case_and_space_insensitive() {
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::LedOn), static_cast<int>(app::parseCommand("  LED   On \r")));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Status), static_cast<int>(app::parseCommand("\tStatus")));
}

static void test_parse_rejects_bad_input() {
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::None), static_cast<int>(app::parseCommand("")));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::None), static_cast<int>(app::parseCommand("   ")));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Unknown), static_cast<int>(app::parseCommand("led")));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Unknown), static_cast<int>(app::parseCommand("led blink")));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Unknown), static_cast<int>(app::parseCommand("mode")));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Unknown), static_cast<int>(app::parseCommand("mode dim")));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Unknown), static_cast<int>(app::parseCommand("watch auto")));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Unknown), static_cast<int>(app::parseCommand("helpme")));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Unknown), static_cast<int>(app::parseCommand("status now")));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Unknown), static_cast<int>(app::parseCommand("a b c d")));
}

static void feed(app::LineBuffer<8>& buf, const char* s, int* completed) {
  for (; *s != '\0'; ++s) {
    if (buf.feed(*s)) ++*completed;
  }
}

static void test_line_buffer_splits_lines() {
  app::LineBuffer<8> buf;
  int done = 0;
  feed(buf, "led on\r\n", &done);  // \r\n 只算一行
  TEST_ASSERT_EQUAL(1, done);
  TEST_ASSERT_EQUAL_STRING("led on", buf.line());
}

static void test_line_buffer_drops_overlong_line() {
  app::LineBuffer<8> buf;
  int done = 0;
  feed(buf, "0123456789\n", &done);  // 超过 7 个字符，整行丢弃
  TEST_ASSERT_EQUAL(0, done);
  feed(buf, "help\n", &done);  // 之后的行不受影响
  TEST_ASSERT_EQUAL(1, done);
  TEST_ASSERT_EQUAL_STRING("help", buf.line());
}

static void test_heartbeat() {
  TEST_ASSERT_TRUE(app::heartbeatOn(0, 1000, 60));
  TEST_ASSERT_TRUE(app::heartbeatOn(59, 1000, 60));
  TEST_ASSERT_FALSE(app::heartbeatOn(60, 1000, 60));
  TEST_ASSERT_TRUE(app::heartbeatOn(2010, 1000, 60));
  TEST_ASSERT_FALSE(app::heartbeatOn(100, 0, 60));  // 周期为 0 时不闪
  TEST_ASSERT_TRUE(app::ledLevel(app::LedMode::On, 500, 1000, 60));
  TEST_ASSERT_FALSE(app::ledLevel(app::LedMode::Off, 0, 1000, 60));
}

static void test_uptime_survives_millis_wraparound() {
  app::Uptime up;
  TEST_ASSERT_EQUAL_UINT32(0, up.update(999));
  TEST_ASSERT_EQUAL_UINT32(1, up.update(1000));
  TEST_ASSERT_EQUAL_UINT32(65, up.update(65432));
  // 一直推进到 millis() 回绕之后：每次 10 秒，共 50 天
  uint32_t now = 65432;
  for (uint32_t i = 0; i < 50UL * 24 * 360; ++i) {
    now += 10000UL;
    up.update(now);
  }
  TEST_ASSERT_EQUAL_UINT32(65 + 50UL * 86400UL, up.seconds());
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_parse_commands);
  RUN_TEST(test_parse_is_case_and_space_insensitive);
  RUN_TEST(test_parse_rejects_bad_input);
  RUN_TEST(test_line_buffer_splits_lines);
  RUN_TEST(test_line_buffer_drops_overlong_line);
  RUN_TEST(test_heartbeat);
  RUN_TEST(test_uptime_survives_millis_wraparound);
  return UNITY_END();
}
