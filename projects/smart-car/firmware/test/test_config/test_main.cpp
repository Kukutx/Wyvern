// config.h 的默认值能通过 config_check.h 的编译期检查（编译通过即说明），
// 并验证检查用到的引脚规则本身是对的。
#include <unity.h>
#include "config_check.h"

using namespace cfgcheck;

void setUp() {}
void tearDown() {}

void test_gpio_rules() {
  TEST_ASSERT_TRUE(validGpio(0));
  TEST_ASSERT_TRUE(validGpio(39));
  TEST_ASSERT_FALSE(validGpio(6));  // Flash
  TEST_ASSERT_FALSE(validGpio(11));
  TEST_ASSERT_FALSE(validGpio(20));  // 不存在
  TEST_ASSERT_FALSE(validGpio(40));
  TEST_ASSERT_TRUE(canOutput(33));
  TEST_ASSERT_FALSE(canOutput(34));  // 只能输入
  TEST_ASSERT_TRUE(isAdc1(36));
  TEST_ASSERT_FALSE(isAdc1(25));  // ADC2，WiFi 开启时不可用
}

void test_distinct() {
  const int ok[] = {1, 2, 3, -1, -2};
  const int dup[] = {1, 2, 3, 2};
  TEST_ASSERT_TRUE(allDistinct(ok, 5));
  TEST_ASSERT_FALSE(allDistinct(dup, 4));
  TEST_ASSERT_TRUE(allDistinct(dup, 1));
}

void test_default_pins_distinct_and_valid() {
  TEST_ASSERT_TRUE(allDistinct(kPins, kPinCount));
  TEST_ASSERT_TRUE(allValid(kPins, kPinCount));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_gpio_rules);
  RUN_TEST(test_distinct);
  RUN_TEST(test_default_pins_distinct_and_valid);
  return UNITY_END();
}
