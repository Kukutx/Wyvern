// app.h（串口命令）的单元测试，在电脑上运行：pio test -e native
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

static void feed(app::LineBuffer<8>& buf, const char* s, int* completed) {
  for (; *s != '\0'; ++s) {
    if (buf.feed(*s)) ++*completed;
  }
}

static void test_line_buffer_splits_lines() {
  app::LineBuffer<8> buf;
  int done = 0;
  feed(buf, "send\r\n", &done);  // \r\n 只算一行
  TEST_ASSERT_EQUAL(1, done);
  TEST_ASSERT_EQUAL_STRING("send", buf.line());
}

static void test_line_buffer_drops_overlong_line() {
  app::LineBuffer<8> buf;
  int done = 0;
  feed(buf, "0123456789\n", &done);  // 超过 7 个字符，整行丢弃
  TEST_ASSERT_EQUAL(0, done);
  feed(buf, "help\n", &done);
  TEST_ASSERT_EQUAL(1, done);
  TEST_ASSERT_EQUAL_STRING("help", buf.line());
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_parse_commands);
  RUN_TEST(test_parse_is_case_and_space_insensitive);
  RUN_TEST(test_parse_rejects_bad_input);
  RUN_TEST(test_line_buffer_splits_lines);
  RUN_TEST(test_line_buffer_drops_overlong_line);
  return UNITY_END();
}
