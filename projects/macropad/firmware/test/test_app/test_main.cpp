// app.h（串口命令、运行时间）的单元测试，在电脑上运行：pio test -e native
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

static void test_line_buffer_drops_overlong_line() {
  app::LineBuffer<8> buf;
  int done = 0;
  for (const char* s = "0123456789\nkeys\r\n"; *s; ++s) done += buf.feed(*s) ? 1 : 0;
  TEST_ASSERT_EQUAL(1, done);
  TEST_ASSERT_EQUAL_STRING("keys", buf.line());
}

static void test_uptime_survives_millis_wraparound() {
  app::Uptime up;
  uint32_t now = 0;
  for (int i = 0; i < 10; ++i) {
    now += 0x20000000u;  // 每步约 6.2 天，累计跨过回绕
    up.update(now);
  }
  TEST_ASSERT_EQUAL_UINT32(static_cast<uint32_t>(10ULL * 0x20000000u / 1000u), up.seconds());  // ULL：32 位平台上 unsigned long 只有 32 位
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_parse_commands);
  RUN_TEST(test_parse_rejects_bad_input);
  RUN_TEST(test_line_buffer_drops_overlong_line);
  RUN_TEST(test_uptime_survives_millis_wraparound);
  return UNITY_END();
}
