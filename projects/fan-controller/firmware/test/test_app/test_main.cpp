// app.h（串口命令、行缓冲、状态灯、运行时间）的单元测试：pio test -e native
#include <unity.h>

#include "app.h"

using app::Cmd;

void setUp() {}
void tearDown() {}

static int cmdOf(const char* line) { return static_cast<int>(app::parseCommand(line).cmd); }

static void test_parse_simple_commands() {
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Help), cmdOf("help"));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Help), cmdOf("?"));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Status), cmdOf("  STATUS \r"));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::ShowCurve), cmdOf("curve"));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Save), cmdOf("save"));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Defaults), cmdOf("defaults"));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::WatchOn), cmdOf("watch on"));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::WatchOff), cmdOf("Watch OFF"));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::FanAuto), cmdOf("fan auto"));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::None), cmdOf(""));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::None), cmdOf(" \t "));
}

static void test_parse_numbers() {
  app::Command c = app::parseCommand("fan 35");
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::FanManual), static_cast<int>(c.cmd));
  TEST_ASSERT_EQUAL_UINT8(35, c.value);
  TEST_ASSERT_EQUAL_UINT8(0, app::parseCommand("fan 0").value);
  TEST_ASSERT_EQUAL_UINT8(100, app::parseCommand("fan 100").value);
  c = app::parseCommand("minduty 25");
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::MinDuty), static_cast<int>(c.cmd));
  TEST_ASSERT_EQUAL_UINT8(25, c.value);
}

static void test_parse_curve() {
  const app::Command c = app::parseCommand("curve -5:20 30:35 45:70 60:100");
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::SetCurve), static_cast<int>(c.cmd));
  TEST_ASSERT_EQUAL_UINT8(4, c.curve.count);
  TEST_ASSERT_EQUAL_INT8(-5, c.curve.pts[0].tempC);
  TEST_ASSERT_EQUAL_UINT8(20, c.curve.pts[0].duty);
  TEST_ASSERT_EQUAL_INT8(60, c.curve.pts[3].tempC);
  TEST_ASSERT_EQUAL_UINT8(100, c.curve.pts[3].duty);
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::SetCurve), cmdOf("curve 20:0 30:10 40:20 50:30 60:40 70:100"));  // 6 个点
}

static void test_parse_rejects_bad_args() {
  const char* bad[] = {
      "fan",                                         // 少参数
      "fan 101",                                     // 超范围
      "fan -1",
      "fan 5x",
      "fan on",
      "minduty 61",                                  // 最低占空比最多 60
      "watch",
      "status now",                                  // 多参数
      "curve 30:50",                                 // 只有一个点
      "curve 40:50 30:60",                           // 温度没有递增
      "curve 30:60 40:50",                           // 占空比下降
      "curve 30:50 30:60",                           // 温度重复
      "curve 30:50 40:101",                          // 占空比超范围
      "curve 30:50 121:100",                         // 温度超范围
      "curve 30-50 40:60",                           // 格式不对
      "curve 30: 40:60",
      "curve :50 40:60",
      "curve 20:0 30:10 40:20 50:30 60:40 70:50 80:100",  // 7 个点
  };
  for (const char* line : bad) {
    TEST_ASSERT_EQUAL_MESSAGE(static_cast<int>(Cmd::BadArgs), cmdOf(line), line);
  }
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Unknown), cmdOf("fans 50"));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Unknown), cmdOf("helpme"));
  TEST_ASSERT_EQUAL(static_cast<int>(Cmd::Unknown), cmdOf("a b c d e f g h"));
}

static void feed(app::LineBuffer<8>& buf, const char* s, int* completed) {
  for (; *s != '\0'; ++s) {
    if (buf.feed(*s)) ++*completed;
  }
}

static void test_line_buffer() {
  app::LineBuffer<8> buf;
  int done = 0;
  feed(buf, "save\r\n", &done);  // \r\n 只算一行
  TEST_ASSERT_EQUAL(1, done);
  TEST_ASSERT_EQUAL_STRING("save", buf.line());
  feed(buf, "0123456789\n", &done);  // 超过 7 个字符，整行丢弃
  TEST_ASSERT_EQUAL(1, done);
  feed(buf, "help\n", &done);  // 之后的行不受影响
  TEST_ASSERT_EQUAL(2, done);
  TEST_ASSERT_EQUAL_STRING("help", buf.line());
}

static void test_led() {
  TEST_ASSERT_TRUE(app::ledOn(0, false, 1000, 60));
  TEST_ASSERT_FALSE(app::ledOn(60, false, 1000, 60));
  TEST_ASSERT_TRUE(app::ledOn(2010, false, 1000, 60));
  TEST_ASSERT_FALSE(app::ledOn(100, false, 0, 60));  // 周期为 0 时不闪
  // 故障时快闪：每 200 ms 亮 100 ms
  TEST_ASSERT_TRUE(app::ledOn(50, true, 1000, 60));
  TEST_ASSERT_FALSE(app::ledOn(150, true, 1000, 60));
  TEST_ASSERT_TRUE(app::ledOn(250, true, 1000, 60));
}

static void test_uptime_survives_millis_wraparound() {
  app::Uptime up;
  TEST_ASSERT_EQUAL_UINT32(0, up.update(999));
  TEST_ASSERT_EQUAL_UINT32(1, up.update(1000));
  uint32_t now = 1000;
  for (uint32_t i = 0; i < 50UL * 24 * 360; ++i) {  // 每次 10 秒，共 50 天，跨过 millis() 回绕
    now += 10000UL;
    up.update(now);
  }
  TEST_ASSERT_EQUAL_UINT32(1 + 50UL * 86400UL, up.seconds());
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_parse_simple_commands);
  RUN_TEST(test_parse_numbers);
  RUN_TEST(test_parse_curve);
  RUN_TEST(test_parse_rejects_bad_args);
  RUN_TEST(test_line_buffer);
  RUN_TEST(test_led);
  RUN_TEST(test_uptime_survives_millis_wraparound);
  return UNITY_END();
}
