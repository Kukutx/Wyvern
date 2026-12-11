// app.h（串口命令、运行时间）的单元测试，在电脑上运行：pio test -e native
// 按行读取、开机秒数这些来自共享库的部件由库自己的单测覆盖，这里只测本项目的逻辑。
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
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Keys), parse("keys"));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::TestOn), parse("test on"));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::TestOff), parse("  TEST   Off \r"));
}

static void test_parse_rejects_bad_input() {
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::None), parse(""));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Unknown), parse("test"));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Unknown), parse("test maybe"));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Unknown), parse("keys all"));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Unknown), parse("a b c d"));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_parse_commands);
  RUN_TEST(test_parse_rejects_bad_input);
  return UNITY_END();
}
