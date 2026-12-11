// app.h（串口命令、行缓冲、状态灯、运行时间）的单元测试：pio test -e native
#include <unity.h>

#include "app.h"

using app::Cmd;

void setUp() {}
void tearDown() {}

static int cmdOf(const char* line) { return static_cast<int>(app::parseCommand(line).cmd); }

static void test_parse_commands() {
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Help), cmdOf("help"));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Help), cmdOf("?"));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Status), cmdOf(" STATUS\r"));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Nodes), cmdOf("nodes"));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Send), cmdOf("send"));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Replay), cmdOf("Replay"));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::RoleNode), cmdOf("role node"));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::RoleGateway), cmdOf("role GATEWAY"));
  app::Command c = app::parseCommand("id 42");
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::SetId), static_cast<int>(c.cmd));
  TEST_ASSERT_EQUAL_UINT16(42, c.value);
  c = app::parseCommand("forget 65534");
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Forget), static_cast<int>(c.cmd));
  TEST_ASSERT_EQUAL_UINT16(65534, c.value);
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::None), cmdOf(""));
}

static void test_parse_rejects_bad_args() {
  const char* bad[] = {"role", "role relay", "id", "id 0", "id 65535", "id 99999", "id -1", "id 4x",
                       "forget", "status now", "send 3"};
  for (const char* line : bad) {
    TEST_ASSERT_EQUAL_MESSAGE(static_cast<int>(Cmd::BadArgs), cmdOf(line), line);
  }
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Unknown), cmdOf("reboot"));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Unknown), cmdOf("id 1 2 3"));
}

static void feed(app::LineBuffer<8>& buf, const char* s, int* completed) {
  for (; *s != '\0'; ++s) {
    if (buf.feed(*s)) ++*completed;
  }
}

static void test_line_buffer() {
  app::LineBuffer<8> buf;
  int done = 0;
  feed(buf, "send\r\n", &done);
  TEST_ASSERT_EQUAL(1, done);
  TEST_ASSERT_EQUAL_STRING("send", buf.line());
  feed(buf, "0123456789\n", &done);  // 超长整行丢弃
  TEST_ASSERT_EQUAL(1, done);
  feed(buf, "help\n", &done);
  TEST_ASSERT_EQUAL(2, done);
}

static void test_led() {
  TEST_ASSERT_TRUE(app::ledOn(0, false, 1000, 60));
  TEST_ASSERT_FALSE(app::ledOn(500, false, 1000, 60));
  TEST_ASSERT_TRUE(app::ledOn(500, true, 1000, 60));  // 收发时常亮
}

static void test_uptime_survives_millis_wraparound() {
  app::Uptime up;
  uint32_t now = 0;
  for (uint32_t i = 0; i < 50UL * 24 * 360; ++i) {
    now += 10000UL;
    up.update(now);
  }
  TEST_ASSERT_EQUAL_UINT32(50UL * 86400UL, up.seconds());
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_parse_commands);
  RUN_TEST(test_parse_rejects_bad_args);
  RUN_TEST(test_line_buffer);
  RUN_TEST(test_led);
  RUN_TEST(test_uptime_survives_millis_wraparound);
  return UNITY_END();
}
