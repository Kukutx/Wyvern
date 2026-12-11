// app.h（串口命令）的单元测试，在电脑上运行：pio test -e native
// 按行读取来自共享库，由库自己的单测覆盖，这里只测本项目的逻辑。
#include <unity.h>

#include "app.h"

using app::Cmd;

void setUp() {}
void tearDown() {}

static int parse(const char* s) { return static_cast<int>(app::parseCommand(s)); }

static void test_parse_commands() {
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Help), parse("help"));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Help), parse("?"));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Status), parse("status"));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Send), parse("send"));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Sleep), parse("sleep"));
}

static void test_parse_is_case_and_space_insensitive() {
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Send), parse("  SEND \r"));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Status), parse("\tStatus"));
}

static void test_parse_rejects_bad_input() {
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::None), parse(""));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::None), parse("   "));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Unknown), parse("send now"));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Unknown), parse("sleeping"));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Unknown), parse("a b c d"));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_parse_commands);
  RUN_TEST(test_parse_is_case_and_space_insensitive);
  RUN_TEST(test_parse_rejects_bad_input);
  return UNITY_END();
}
