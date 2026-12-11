#include <string.h>
#include <unity.h>
#include "protocol.h"

using namespace proto;

void setUp() {}
void tearDown() {}

void test_parse_int_basic() {
  long v = 0;
  TEST_ASSERT_TRUE(parseIntArg("0", -10, 10, &v));
  TEST_ASSERT_EQUAL(0, v);
  TEST_ASSERT_TRUE(parseIntArg("-7", -10, 10, &v));
  TEST_ASSERT_EQUAL(-7, v);
  TEST_ASSERT_TRUE(parseIntArg("+5", -10, 10, &v));
  TEST_ASSERT_EQUAL(5, v);
  TEST_ASSERT_TRUE(parseIntArg("5000", 0, 5000, &v));
  TEST_ASSERT_EQUAL(5000, v);
}

void test_parse_int_rejects_garbage() {
  long v = 123;
  const char* bad[] = {"", "-", "+", "abc", "1a", "1.5", " 1", "1 ", "--1", "0x10", "1e3"};
  for (const char* s : bad) {
    TEST_ASSERT_FALSE_MESSAGE(parseIntArg(s, -100000, 100000, &v), s);
  }
  TEST_ASSERT_EQUAL(123, v);  // 失败时不改写输出
  TEST_ASSERT_FALSE(parseIntArg(nullptr, 0, 1, &v));
}

void test_parse_int_range_and_overflow() {
  long v = 0;
  TEST_ASSERT_FALSE(parseIntArg("11", -10, 10, &v));
  TEST_ASSERT_FALSE(parseIntArg("-11", -10, 10, &v));
  TEST_ASSERT_FALSE(parseIntArg("5001", 0, 5000, &v));
  // 超长数字不能溢出成合法值
  TEST_ASSERT_FALSE(parseIntArg("99999999999999999999", -100, 100, &v));
  TEST_ASSERT_FALSE(parseIntArg("4294967296", 0, 100, &v));
}

void test_parse_drive_ok() {
  DriveCmd c{};
  TEST_ASSERT_TRUE(parseDrive("0,100,70,1", &c));
  TEST_ASSERT_EQUAL(0, c.x);
  TEST_ASSERT_EQUAL(100, c.y);
  TEST_ASSERT_EQUAL(70, c.speed);
  TEST_ASSERT_TRUE(c.avoid);
  TEST_ASSERT_TRUE(parseDrive("-100,-100,0,0", &c));
  TEST_ASSERT_EQUAL(-100, c.x);
  TEST_ASSERT_FALSE(c.avoid);
  TEST_ASSERT_TRUE(parseDrive("1,2,3,1\r\n", &c));  // 串口行尾
  TEST_ASSERT_TRUE(parseDrive("1,2,3,0\n", &c));
}

void test_parse_drive_rejects() {
  DriveCmd c{7, 7, 7, true};
  const char* bad[] = {
      "",            "0,100,70",        "0,100,70,1,",   "0,100,70,1,5", "0,100,70,2",
      "101,0,50,1",  "0,-101,50,1",     "0,0,101,1",     "0,0,-1,1",     " 0,0,0,0",
      "0, 0,0,0",    "0,0,0,0 ",        "0,0,0,0\n\n",   "a,b,c,d",      "0;0;0;0",
      "0,0,0,1x",    "1.5,0,0,0",       "0,0,0,0\r\r\n", "00000000000000000000000000000001,0,0,0",
  };
  for (const char* s : bad) {
    TEST_ASSERT_FALSE_MESSAGE(parseDrive(s, &c), s);
  }
  TEST_ASSERT_EQUAL(7, c.x);  // 失败时不改写输出
  TEST_ASSERT_FALSE(parseDrive(nullptr, &c));
}

void test_parse_drive_length_limit() {
  char buf[64];
  for (size_t i = 0; i < sizeof(buf) - 1; ++i) buf[i] = '0';
  buf[sizeof(buf) - 1] = '\0';
  DriveCmd c{};
  TEST_ASSERT_FALSE(parseDrive(buf, &c));
}

void test_parse_float() {
  float v = 0;
  TEST_ASSERT_TRUE(parseFloatArg("50", -500, 500, &v));
  TEST_ASSERT_EQUAL_FLOAT(50.0f, v);
  TEST_ASSERT_TRUE(parseFloatArg("-12.5", -500, 500, &v));
  TEST_ASSERT_EQUAL_FLOAT(-12.5f, v);
  TEST_ASSERT_TRUE(parseFloatArg("-0.25", -500, 500, &v));
  TEST_ASSERT_EQUAL_FLOAT(-0.25f, v);
  TEST_ASSERT_TRUE(parseFloatArg("+90.125", -1080, 1080, &v));
  TEST_ASSERT_EQUAL_FLOAT(90.125f, v);
  TEST_ASSERT_TRUE(parseFloatArg("500", -500, 500, &v));
  v = 7;
  const char* bad[] = {"", "nan", "NaN", "inf", "-inf", "1e3", "1.", ".5", "1.2345", "1,5",
                       " 1", "1 ", "0x1", "--1", "500.001", "-500.5", "9999999"};
  for (const char* s : bad) {
    TEST_ASSERT_FALSE_MESSAGE(parseFloatArg(s, -500, 500, &v), s);
  }
  TEST_ASSERT_EQUAL_FLOAT(7.0f, v);
  TEST_ASSERT_FALSE(parseFloatArg(nullptr, 0, 1, &v));
}

void test_query_param() {
  char out[16];
  const char* u = "/?token=abc123&x=1";
  TEST_ASSERT_TRUE(queryParam(u, strlen(u), "token", out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("abc123", out);
  TEST_ASSERT_TRUE(queryParam(u, strlen(u), "x", out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("1", out);
  TEST_ASSERT_FALSE(queryParam(u, strlen(u), "tok", out, sizeof(out)));  // 前缀不算
  TEST_ASSERT_EQUAL_STRING("", out);
  const char* v = "/?mytoken=evil&token=good";
  TEST_ASSERT_TRUE(queryParam(v, strlen(v), "token", out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("good", out);
  const char* w = "/path?token=#frag";
  TEST_ASSERT_TRUE(queryParam(w, strlen(w), "token", out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("", out);
  const char* nq = "/token=abc";
  TEST_ASSERT_FALSE(queryParam(nq, strlen(nq), "token", out, sizeof(out)));  // 没有 '?'
  const char* longv = "/?token=0123456789abcdefXYZ";  // gitleaks:allow 测试用的假口令
  TEST_ASSERT_FALSE(queryParam(longv, strlen(longv), "token", out, sizeof(out)));  // 放不下
  TEST_ASSERT_EQUAL_STRING("", out);
  // len 截断：不能读到 len 之后
  const char* t = "/?token=abcdef";
  TEST_ASSERT_TRUE(queryParam(t, 11, "token", out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("abc", out);
  TEST_ASSERT_FALSE(queryParam(nullptr, 0, "token", out, sizeof(out)));
  TEST_ASSERT_FALSE(queryParam(u, strlen(u), "", out, sizeof(out)));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_parse_int_basic);
  RUN_TEST(test_parse_int_rejects_garbage);
  RUN_TEST(test_parse_int_range_and_overflow);
  RUN_TEST(test_parse_drive_ok);
  RUN_TEST(test_parse_drive_rejects);
  RUN_TEST(test_parse_drive_length_limit);
  RUN_TEST(test_parse_float);
  RUN_TEST(test_query_param);
  return UNITY_END();
}
