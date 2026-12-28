// 纯逻辑：JSON 输出与小数格式化
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unity.h>

#include <wyvern_json.h>

using namespace wyvern;

void setUp() {}
void tearDown() {}

static const char* fixed(double v, uint8_t decimals) {
  static char buf[48];
  if (formatFixed(buf, sizeof(buf), v, decimals) == 0) return "<none>";
  return buf;
}

void test_format_fixed_rounding_and_sign() {
  TEST_ASSERT_EQUAL_STRING("0", fixed(0.0, 0));
  TEST_ASSERT_EQUAL_STRING("12.3", fixed(12.34, 1));
  TEST_ASSERT_EQUAL_STRING("12.4", fixed(12.35001, 1));
  TEST_ASSERT_EQUAL_STRING("-7.25", fixed(-7.25, 2));
  TEST_ASSERT_EQUAL_STRING("0.05", fixed(0.05, 2));
  TEST_ASSERT_EQUAL_STRING("1.000", fixed(0.9996, 3));
  TEST_ASSERT_EQUAL_STRING("100", fixed(99.5, 0));
  TEST_ASSERT_EQUAL_STRING("0.0", fixed(-0.04, 1));  // 舍入成 0 不写负号
  TEST_ASSERT_EQUAL_STRING("0.0", fixed(-0.0, 1));
  TEST_ASSERT_EQUAL_STRING("3.141592654", fixed(3.14159265358979, 9));
  TEST_ASSERT_EQUAL_STRING("3.141592654", fixed(3.14159265358979, 12));  // 最多 9 位
  TEST_ASSERT_EQUAL_STRING("4294967296.0", fixed(4294967296.0, 1));      // 超过 32 位整数
  TEST_ASSERT_EQUAL_STRING("-123456789012.00", fixed(-123456789012.0, 2));
}

void test_format_fixed_scientific_for_huge_values() {
  TEST_ASSERT_EQUAL_STRING("3.40e38", fixed(3.4e38, 2));
  TEST_ASSERT_EQUAL_STRING("-1.0e20", fixed(-1e20, 1));
  TEST_ASSERT_EQUAL_STRING("1e300", fixed(1e300, 0));
  TEST_ASSERT_EQUAL_STRING("1.00e19", fixed(9.999e18, 2));  // 尾数进位
  // 科学计数法的尾数最多 8 位小数
  TEST_ASSERT_EQUAL_STRING("1.23456789e20", fixed(1.234567891e20, 9));
  double back = strtod(fixed(1.2345e300, 3), nullptr);
  TEST_ASSERT_TRUE(fabs(back - 1.2345e300) / 1.2345e300 < 1e-3);
}

void test_format_fixed_rejects_non_finite_and_small_buffers() {
  char buf[8] = "keep";
  TEST_ASSERT_EQUAL(0, formatFixed(buf, sizeof(buf), static_cast<double>(NAN), 2));  // glibc 的 NAN 是 float
  TEST_ASSERT_EQUAL(0, formatFixed(buf, sizeof(buf), static_cast<double>(INFINITY), 2));
  TEST_ASSERT_EQUAL(0, formatFixed(buf, sizeof(buf), -static_cast<double>(INFINITY), 2));
  TEST_ASSERT_EQUAL_STRING("keep", buf);
  TEST_ASSERT_EQUAL(0, formatFixed(buf, 4, 12.5, 1));  // "12.5" 加结尾要 5 字节
  TEST_ASSERT_EQUAL_STRING("keep", buf);
  TEST_ASSERT_EQUAL(4, formatFixed(buf, 5, 12.5, 1));
  TEST_ASSERT_EQUAL_STRING("12.5", buf);
}

// AVR 上 double 是 32 位：用 float 实例化同一份实现，覆盖只用 32 位整数的路径
static const char* fixed32(float v, uint8_t decimals) {
  static char buf[48];
  if (detail::formatFixedImpl(buf, sizeof(buf), v, decimals) == 0) return "<none>";
  return buf;
}

void test_format_fixed_32bit_float_path() {
  TEST_ASSERT_EQUAL_STRING("12.3", fixed32(12.34f, 1));
  TEST_ASSERT_EQUAL_STRING("-0.50", fixed32(-0.5f, 2));
  TEST_ASSERT_EQUAL_STRING("0.0", fixed32(-0.01f, 1));
  TEST_ASSERT_EQUAL_STRING("3.3000", fixed32(3.3f, 4));
  TEST_ASSERT_EQUAL_STRING("4000000000", fixed32(4.0e9f, 0));   // 32 位整数以内
  TEST_ASSERT_EQUAL_STRING("4.29e9", fixed32(4.294967e9f, 2));  // 超过 4.2e9 改用科学计数法
  TEST_ASSERT_EQUAL_STRING("1.0e10", fixed32(1.0e10f, 1));
  TEST_ASSERT_EQUAL_STRING("3.40e38", fixed32(3.4e38f, 2));
  TEST_ASSERT_EQUAL_STRING("4.2950e5", fixed32(429496.7f, 4));  // 429496.7 × 10^4 超过 4.2e9
  TEST_ASSERT_EQUAL_STRING("<none>", fixed32(NAN, 1));
  TEST_ASSERT_EQUAL_STRING("<none>", fixed32(-INFINITY, 1));
}

void test_json_object_with_nested_containers() {
  JsonBuffer<128> j;
  j.beginObject();
  j.field("l", -120).field("r", 255u).field("d", 12.34, 1).field("on", true).field("ip", "192.168.4.1");
  j.beginObject("goal").field("k", "move").field("p", 500).end();
  j.beginArray("odo").value(1.25, 1).value(-3.0, 1).value(90.0, 0).end();
  j.beginArray("empty").end();
  j.key("none").null();
  j.end();
  TEST_ASSERT_TRUE(j.ok());
  TEST_ASSERT_EQUAL_STRING(
      "{\"l\":-120,\"r\":255,\"d\":12.3,\"on\":true,\"ip\":\"192.168.4.1\","
      "\"goal\":{\"k\":\"move\",\"p\":500},\"odo\":[1.3,-3.0,90],\"empty\":[],\"none\":null}",
      j.c_str());
  TEST_ASSERT_EQUAL(strlen(j.c_str()), j.length());
}

void test_json_integer_extremes() {
  JsonBuffer<128> j;
  j.beginArray().value(LONG_MIN).value(LONG_MAX).value(ULONG_MAX).value(LLONG_MIN).value(ULLONG_MAX).value(0).end();
  TEST_ASSERT_TRUE(j.ok());
  char expect[128];
  snprintf(expect, sizeof(expect), "[%ld,%ld,%lu,%lld,%llu,0]", LONG_MIN, LONG_MAX, ULONG_MAX, LLONG_MIN, ULLONG_MAX);
  TEST_ASSERT_EQUAL_STRING(expect, j.c_str());
}

void test_json_small_types_are_numbers() {
  JsonBuffer<64> j;
  j.beginArray()
      .value(static_cast<uint8_t>(200))
      .value(static_cast<int8_t>(-5))
      .value('A')
      .value(static_cast<uint16_t>(65535));
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdouble-promotion"  // 这里专门测 float 实参落到 double 重载，不是 bool / int
#endif
  j.value(static_cast<float>(0.5f)).end();
#if defined(__clang__)
#pragma clang diagnostic pop
#endif
  TEST_ASSERT_TRUE(j.ok());
  TEST_ASSERT_EQUAL_STRING("[200,-5,65,65535,0.50]", j.c_str());
}

void test_json_escapes_strings() {
  JsonBuffer<96> j;
  j.beginObject()
      .field("s", "a\"b\\c\nd\re\tf\x01g\x1f/中")
      .field("k\"ey", "")
      .field("n", static_cast<const char*>(nullptr));
  j.end();
  TEST_ASSERT_TRUE(j.ok());
  TEST_ASSERT_EQUAL_STRING("{\"s\":\"a\\\"b\\\\c\\nd\\re\\tf\\u0001g\\u001f/中\",\"k\\\"ey\":\"\",\"n\":null}",
                           j.c_str());
}

void test_json_non_finite_numbers_become_null() {
  JsonBuffer<64> j;
  const double inf = static_cast<double>(INFINITY);
  j.beginArray().value(static_cast<double>(NAN), 1).value(inf).value(-inf, 3).value(1.5, 1).end();
  TEST_ASSERT_TRUE(j.ok());
  TEST_ASSERT_EQUAL_STRING("[null,null,null,1.5]", j.c_str());
}

void test_json_overflow_is_reported_and_terminated() {
  JsonBuffer<16> j;
  j.beginObject().field("name", "0123456789").end();
  TEST_ASSERT_FALSE(j.ok());
  TEST_ASSERT_TRUE(j.overflowed());
  TEST_ASSERT_TRUE(j.failed());
  TEST_ASSERT_EQUAL(15, j.length());
  TEST_ASSERT_EQUAL(15, strlen(j.c_str()));
  TEST_ASSERT_EQUAL(15, j.capacity());

  // 正好写满也算成功
  JsonBuffer<8> k;
  k.value("abcd");  // "\"abcd\"" 6 字节
  TEST_ASSERT_TRUE(k.ok());
  JsonBuffer<7> exact;
  exact.value("abcd");
  TEST_ASSERT_TRUE(exact.ok());
  JsonBuffer<6> small;
  small.value("abcd");
  TEST_ASSERT_FALSE(small.ok());
  TEST_ASSERT_TRUE(small.overflowed());
}

void test_json_misuse_is_reported() {
  {
    JsonBuffer<32> j;  // 对象里缺键名
    j.beginObject().value(1).end();
    TEST_ASSERT_FALSE(j.ok());
    TEST_ASSERT_FALSE(j.overflowed());
    TEST_ASSERT_TRUE(j.failed());
  }
  {
    JsonBuffer<32> j;  // 数组里写键名
    j.beginArray().key("x");
    TEST_ASSERT_TRUE(j.failed());
  }
  {
    JsonBuffer<32> j;  // 键名后面直接结束
    j.beginObject().key("x").end();
    TEST_ASSERT_TRUE(j.failed());
  }
  {
    JsonBuffer<32> j;  // 多余的 end
    j.beginArray().end().end();
    TEST_ASSERT_TRUE(j.failed());
  }
  {
    JsonBuffer<32> j;  // 没写完
    j.beginObject().field("a", 1);
    TEST_ASSERT_FALSE(j.failed());
    TEST_ASSERT_FALSE(j.ok());
  }
  {
    JsonBuffer<32> j;  // 根上写两个值
    j.value(1).value(2);
    TEST_ASSERT_TRUE(j.failed());
    TEST_ASSERT_EQUAL_STRING("1", j.c_str());
  }
  {
    JsonBuffer<64> j;  // 嵌套超过上限
    for (int i = 0; i <= JsonWriter::kMaxDepth; ++i) j.beginArray();
    TEST_ASSERT_TRUE(j.failed());
    TEST_ASSERT_FALSE(j.overflowed());
  }
  {
    JsonBuffer<64> j;  // 正好到上限可以
    for (int i = 0; i < JsonWriter::kMaxDepth; ++i) j.beginArray();
    for (int i = 0; i < JsonWriter::kMaxDepth; ++i) j.end();
    TEST_ASSERT_TRUE(j.ok());
  }
  {
    JsonBuffer<32> j;  // 什么都没写
    TEST_ASSERT_FALSE(j.ok());
    TEST_ASSERT_EQUAL_STRING("", j.c_str());
  }
}

void test_json_reset_and_external_buffer() {
  char buf[24];
  JsonWriter j(buf, sizeof(buf));
  j.beginArray().value(1).end();
  TEST_ASSERT_TRUE(j.ok());
  TEST_ASSERT_EQUAL_STRING("[1]", buf);
  j.reset();
  TEST_ASSERT_FALSE(j.ok());
  j.beginObject().field("x", 2).end();
  TEST_ASSERT_TRUE(j.ok());
  TEST_ASSERT_EQUAL_STRING("{\"x\":2}", buf);

  JsonWriter none(nullptr, 0);
  none.value(1);
  TEST_ASSERT_FALSE(none.ok());
  TEST_ASSERT_TRUE(none.overflowed());
  TEST_ASSERT_EQUAL_STRING("", none.c_str());
}

void test_json_bool_and_null_values() {
  JsonBuffer<48> j;
  j.beginArray().value(true).value(false).null().end();
  TEST_ASSERT_TRUE(j.ok());
  TEST_ASSERT_EQUAL_STRING("[true,false,null]", j.c_str());
}

// 传 float 走专门的重载（调用处没有隐式提升，-Wdouble-promotion 不报警告），结果和传 double 一样；
// 整数带小数位数时仍按 double 处理，不会有重载歧义
void test_float_arguments_match_double() {
  const float samples[] = {0.1f, -2.675f, 1234.5678f, 3.4e38f, 1e-7f, 0.0f};
  for (float f : samples) {
    for (uint8_t d = 0; d <= 9; d += 3) {
      char a[48], b[48];
      size_t na = formatFixed(a, sizeof(a), f, d);
      size_t nb = formatFixed(b, sizeof(b), static_cast<double>(f), d);
      TEST_ASSERT_EQUAL(nb, na);
      TEST_ASSERT_EQUAL_STRING(b, a);
    }
  }
  char buf[96];
  JsonWriter j(buf, sizeof(buf));
  const float half = 1.5f;
  j.beginArray().value(half).value(half, 0).value(5, 1).value(5).value(2.5).end();
  TEST_ASSERT_EQUAL_STRING("[1.50,2,5.0,5,2.50]", j.c_str());
  JsonWriter o(buf, sizeof(buf));
  o.beginObject().field("t", 21.25f, 1).field("u", 0.5f).field("n", 3, 1).end();
  TEST_ASSERT_EQUAL_STRING("{\"t\":21.3,\"u\":0.50,\"n\":3.0}", o.c_str());
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_format_fixed_rounding_and_sign);
  RUN_TEST(test_format_fixed_scientific_for_huge_values);
  RUN_TEST(test_format_fixed_rejects_non_finite_and_small_buffers);
  RUN_TEST(test_format_fixed_32bit_float_path);
  RUN_TEST(test_json_object_with_nested_containers);
  RUN_TEST(test_json_integer_extremes);
  RUN_TEST(test_json_small_types_are_numbers);
  RUN_TEST(test_json_escapes_strings);
  RUN_TEST(test_json_non_finite_numbers_become_null);
  RUN_TEST(test_json_overflow_is_reported_and_terminated);
  RUN_TEST(test_json_misuse_is_reported);
  RUN_TEST(test_json_reset_and_external_buffer);
  RUN_TEST(test_json_bool_and_null_values);
  RUN_TEST(test_float_arguments_match_double);
  return UNITY_END();
}
