// 硬件层：用 test/mock/Arduino.h 模拟引脚、PWM 和中断。
// 同一份测试在多个 native 环境里跑：通用 analogWrite、ESP32 核心 2.x / 3.x、STM32、ESP8266。
#include <unity.h>

#include <Arduino.h>
#include <Wyvern.h>

using namespace wyvern;

void setUp() {
  mock::reset();
#if defined(MOCK_ESP32_CORE) && MOCK_ESP32_CORE == 2
  wyvern::detail::ledcUsedChannels() = 0;  // 每个用例都从空的 LEDC 通道开始
#endif
}
void tearDown() {}

static int level(int pin) { return mock::state().level[pin]; }
static float frac(int pin) { return mock::dutyFraction(pin); }

// ---------- PwmOut ----------
void test_pwm_begin_and_write() {
  PwmOut p;
  TEST_ASSERT_TRUE(p.begin(25, 20000, 8));
  TEST_ASSERT_EQUAL(OUTPUT, mock::state().mode[25]);
  TEST_ASSERT_EQUAL_FLOAT(0.0f, frac(25));  // begin 后输出 0
  p.write(128);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.5f, frac(25));
  p.write(9999);  // 超过量程被限幅
  TEST_ASSERT_EQUAL_UINT32(p.maxDuty(), p.duty());
  p.write8(255);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 1.0f, frac(25));
}

void test_pwm_resolution_and_frequency() {
  PwmOut p;
  p.begin(5, 1000, 10);
#if defined(MOCK_ESP32_CORE) || defined(MOCK_ARCH_STM32) || defined(MOCK_ARCH_ESP8266)
  TEST_ASSERT_EQUAL_UINT32(1023, p.maxDuty());  // 支持设分辨率的平台
  p.write8(128);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.5f, frac(5));
#else
  TEST_ASSERT_EQUAL_UINT32(255, p.maxDuty());  // 通用平台固定 8 位
#endif
#if defined(MOCK_ESP32_CORE)
  TEST_ASSERT_EQUAL_UINT32(1000, mock::state().freq[5]);
#endif
}

void test_pwm_esp32_v2_channels_use_separate_timers() {
#if defined(MOCK_ESP32_CORE) && MOCK_ESP32_CORE == 2
  // 2.x 核心：相邻通道共用定时器，自动分配只用偶数通道，不同频率的输出互不干扰
  PwmOut a, b, c;
  a.begin(25);
  b.begin(13);
  c.begin(18, 50, 16, 7);  // 手动指定通道
  int chA = -1, chB = -1;
  for (int i = 0; i < 16; i++) {
    if (mock::state().ledcChannelPin[i] == 25) chA = i;
    if (mock::state().ledcChannelPin[i] == 13) chB = i;
  }
  TEST_ASSERT_TRUE(chA >= 0 && chB >= 0);
  TEST_ASSERT_EQUAL(0, chA % 2);
  TEST_ASSERT_EQUAL(0, chB % 2);
  TEST_ASSERT_TRUE(chA / 2 != chB / 2);
  TEST_ASSERT_EQUAL(18, mock::state().ledcChannelPin[7]);
  PwmOut more[8];
  int ok = 0;
  for (int i = 0; i < 8; i++) ok += more[i].begin(static_cast<uint8_t>(30 + i)) ? 1 : 0;
  TEST_ASSERT_EQUAL(6, ok);  // 8 个偶数通道，前面已用 2 个
#else
  TEST_IGNORE_MESSAGE("仅 ESP32 2.x");
#endif
}

// ---------- HBridgeMotor ----------
void test_hbridge_pwm_dir() {
  HBridgeMotor m = HBridgeMotor::pwmDir(25, 26, 27);
  TEST_ASSERT_TRUE(m.begin());
  // 上电即刹车：IN1=IN2=高
  TEST_ASSERT_EQUAL(HIGH, level(26));
  TEST_ASSERT_EQUAL(HIGH, level(27));
  m.set(128);
  TEST_ASSERT_EQUAL(HIGH, level(26));
  TEST_ASSERT_EQUAL(LOW, level(27));
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 128.0f / 255, frac(25));
  m.set(-255);
  TEST_ASSERT_EQUAL(LOW, level(26));
  TEST_ASSERT_EQUAL(HIGH, level(27));
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 1.0f, frac(25));
  m.set(-999);  // 限幅
  TEST_ASSERT_EQUAL(-255, m.duty());
  m.coast();
  TEST_ASSERT_EQUAL(LOW, level(26));
  TEST_ASSERT_EQUAL(LOW, level(27));
  TEST_ASSERT_EQUAL_FLOAT(0.0f, frac(25));
  m.set(0);
  TEST_ASSERT_EQUAL(HIGH, level(26));
  TEST_ASSERT_EQUAL(HIGH, level(27));
}

void test_hbridge_invert() {
  HBridgeMotor m = HBridgeMotor::pwmDir(25, 26, 27, true);
  m.begin();
  m.set(100);  // 装反的电机：前进指令输出反向
  TEST_ASSERT_EQUAL(LOW, level(26));
  TEST_ASSERT_EQUAL(HIGH, level(27));
  TEST_ASSERT_EQUAL(100, m.duty());  // duty() 返回调用方给的值
}

void test_hbridge_in_in() {
  HBridgeMotor m = HBridgeMotor::inIn(16, 17);
  TEST_ASSERT_TRUE(m.begin());
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 1.0f, frac(16));  // 刹车：两路都满
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 1.0f, frac(17));
  m.set(51);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.2f, frac(16));
  TEST_ASSERT_EQUAL_FLOAT(0.0f, frac(17));
  m.set(-51);
  TEST_ASSERT_EQUAL_FLOAT(0.0f, frac(16));
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.2f, frac(17));
  m.coast();
  TEST_ASSERT_EQUAL_FLOAT(0.0f, frac(16));
  TEST_ASSERT_EQUAL_FLOAT(0.0f, frac(17));
}

// ---------- HcSr04 ----------
void test_sonar_interrupt_mode_does_not_block() {
  HcSr04 s(18, 19);
  TEST_ASSERT_TRUE(s.begin());
  TEST_ASSERT_TRUE(s.interruptDriven());
  TEST_ASSERT_FALSE(s.update(millis()));  // 发出测距脉冲，立即返回
  TEST_ASSERT_EQUAL(0, mock::state().pulseInCalls);
  mock::advanceUs(500);
  mock::setInput(19, HIGH);
  mock::advanceUs(20 * 58);  // 20cm 的回波
  TEST_ASSERT_FALSE(s.hasReading());
  mock::setInput(19, LOW);
  TEST_ASSERT_TRUE(s.update(millis()));
  TEST_ASSERT_FLOAT_WITHIN(0.1f, 20.0f, s.cm());
  TEST_ASSERT_FALSE(s.update(millis()));  // 周期没到不再触发
  mock::advanceMs(60);
  TEST_ASSERT_FALSE(s.update(millis()));  // 下一次测距开始
}

void test_sonar_timeout_means_no_reading() {
  HcSr04 s(18, 19, 200);
  s.begin();
  s.update(millis());
  mock::advanceUs(200 * 58 + 1500);  // 超过量程对应的时间仍无回波
  TEST_ASSERT_TRUE(s.update(millis()));
  TEST_ASSERT_FALSE(s.hasReading());
  TEST_ASSERT_EQUAL_FLOAT(-1.0f, s.cm());
}

void test_sonar_ignores_stale_echo() {
  HcSr04 s(18, 19);
  mock::state().level[19] = HIGH;  // 上一次的长回波还没结束
  s.begin();
  s.update(millis());
  mock::setInput(19, LOW);  // 旧回波的下降沿：没有对应的上升沿，忽略
  TEST_ASSERT_FALSE(s.update(millis()));
  mock::setInput(19, HIGH);
  mock::advanceUs(50 * 58);
  mock::setInput(19, LOW);
  TEST_ASSERT_TRUE(s.update(millis()));
  TEST_ASSERT_FLOAT_WITHIN(0.1f, 50.0f, s.cm());
}

void test_sonar_falls_back_to_pulse_in() {
  mock::state().irqCapable[7] = false;
  HcSr04 s(6, 7, 300);
  TEST_ASSERT_FALSE(s.begin());
  mock::state().pulseInResult = 30 * 58;
  TEST_ASSERT_TRUE(s.update(millis()));
  TEST_ASSERT_FLOAT_WITHIN(0.1f, 30.0f, s.cm());
  TEST_ASSERT_EQUAL_UINT32(300 * 58 + 1000, mock::state().pulseInTimeout);  // 超时按量程算
  mock::state().pulseInResult = 0;
  mock::advanceMs(60);
  TEST_ASSERT_TRUE(s.update(millis()));
  TEST_ASSERT_FALSE(s.hasReading());
}

void test_sonar_measure_now_blocks_until_timeout_without_echo() {
  HcSr04 s(18, 19, 100);
  s.begin();
  uint32_t t0 = micros();
  TEST_ASSERT_EQUAL_FLOAT(-1.0f, s.measureNow());
  TEST_ASSERT_TRUE(micros() - t0 >= 100u * 58u);
}

// ---------- PulseCounter ----------
void test_pulse_counter_with_debounce() {
  PulseCounter c(34, 300);
  TEST_ASSERT_TRUE(c.begin());
  mock::setInput(34, HIGH);
  TEST_ASSERT_EQUAL(1, c.count());
  mock::advanceUs(50);
  mock::setInput(34, LOW);  // 50µs 内的边沿：抖动
  TEST_ASSERT_EQUAL(1, c.count());
  mock::advanceUs(1000);
  mock::setInput(34, HIGH);
  TEST_ASSERT_EQUAL(2, c.count());
  TEST_ASSERT_EQUAL(0, mock::state().interruptsDisabled);  // 关中断与开中断成对
  c.reset();
  TEST_ASSERT_EQUAL(0, c.count());
  c.end();
  mock::advanceUs(1000);
  mock::setInput(34, LOW);
  TEST_ASSERT_EQUAL(0, c.count());
}

void test_pulse_counter_rising_only_and_slots() {
  PulseCounter a(2, 0, RISING), b(3, 0, RISING);
  TEST_ASSERT_TRUE(a.begin());
  TEST_ASSERT_TRUE(b.begin());
  mock::setInput(2, HIGH);
  mock::setInput(2, LOW);
  mock::setInput(2, HIGH);
  mock::setInput(3, HIGH);
  TEST_ASSERT_EQUAL(2, a.count());
  TEST_ASSERT_EQUAL(1, b.count());
  a.end();
  b.end();
  mock::state().irqCapable[9] = false;
  PulseCounter bad(9);
  TEST_ASSERT_FALSE(bad.begin());
}

// ---------- ServoOut ----------
void test_servo() {
  ServoOut s;
#if defined(MOCK_ESP32_CORE) || defined(MOCK_ARCH_STM32) || defined(MOCK_ARCH_ESP8266)
  TEST_ASSERT_TRUE(s.begin(23, 1000, 2000));
  s.writeMicros(1500);
  TEST_ASSERT_FLOAT_WITHIN(0.0005f, 1500.0f / 20000.0f, frac(23));
  s.writeAngle(180);
  TEST_ASSERT_EQUAL(2000, s.pulseUs());
  s.writeMicros(100);  // 限幅到 minUs
  TEST_ASSERT_EQUAL(1000, s.pulseUs());
#else
  TEST_ASSERT_FALSE(s.begin(23));  // 通用平台不能设 50Hz
#endif
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_pwm_begin_and_write);
  RUN_TEST(test_pwm_resolution_and_frequency);
  RUN_TEST(test_pwm_esp32_v2_channels_use_separate_timers);
  RUN_TEST(test_hbridge_pwm_dir);
  RUN_TEST(test_hbridge_invert);
  RUN_TEST(test_hbridge_in_in);
  RUN_TEST(test_sonar_interrupt_mode_does_not_block);
  RUN_TEST(test_sonar_timeout_means_no_reading);
  RUN_TEST(test_sonar_ignores_stale_echo);
  RUN_TEST(test_sonar_falls_back_to_pulse_in);
  RUN_TEST(test_sonar_measure_now_blocks_until_timeout_without_echo);
  RUN_TEST(test_pulse_counter_with_debounce);
  RUN_TEST(test_pulse_counter_rising_only_and_slots);
  RUN_TEST(test_servo);
  return UNITY_END();
}
