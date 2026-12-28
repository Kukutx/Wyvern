// app.h 的单元测试，在电脑上运行：pio test -e native
// 按行读取、开机秒数这些来自共享库的部件由库自己的单测覆盖，这里只测本项目的逻辑。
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

static void test_heartbeat() {
  TEST_ASSERT_TRUE(app::heartbeatOn(0, 1000, 60));
  TEST_ASSERT_TRUE(app::heartbeatOn(59, 1000, 60));
  TEST_ASSERT_FALSE(app::heartbeatOn(60, 1000, 60));
  TEST_ASSERT_TRUE(app::heartbeatOn(2010, 1000, 60));
  TEST_ASSERT_FALSE(app::heartbeatOn(100, 0, 60));  // 周期为 0 时不闪
  TEST_ASSERT_TRUE(app::ledLevel(app::LedMode::On, 500, 1000, 60));
  TEST_ASSERT_FALSE(app::ledLevel(app::LedMode::Off, 0, 1000, 60));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_parse_commands);
  RUN_TEST(test_parse_is_case_and_space_insensitive);
  RUN_TEST(test_parse_rejects_bad_input);
  RUN_TEST(test_heartbeat);
  return UNITY_END();
}
