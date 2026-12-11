// app.h（串口命令、状态灯）的单元测试：pio test -e native
// 按行读取、开机秒数这些来自共享库的部件由库自己的单测覆盖，这里只测本项目的逻辑。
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

static void test_led() {
  TEST_ASSERT_TRUE(app::ledOn(0, false, 1000, 60));
  TEST_ASSERT_FALSE(app::ledOn(500, false, 1000, 60));
  TEST_ASSERT_TRUE(app::ledOn(500, true, 1000, 60));  // 收发时常亮
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_parse_commands);
  RUN_TEST(test_parse_rejects_bad_args);
  RUN_TEST(test_led);
  return UNITY_END();
}
