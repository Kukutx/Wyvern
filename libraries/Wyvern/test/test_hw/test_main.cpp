// 硬件层：用 test/mock/Arduino.h 模拟引脚、PWM 和中断。
// 同一份测试在多个 native 环境里跑：AVR（通用 analogWrite）、ESP32 核心 2.x / 3.x、STM32、ESP8266、Arduino mbed。
#include <unity.h>

#include <Arduino.h>
#include <Wyvern.h>
#include <Wire.h>
#include <mock_watchdog.h>

using namespace wyvern;

#if defined(MOCK_ESP32_CORE)
#include <Preferences.h>
#else
#include <EEPROM.h>
#endif

void setUp() {
  mock::reset();
  mock::resetWatchdog();
#if defined(MOCK_ESP32_CORE)
  mock::resetNvs();
#else
  mock::resetEeprom();
#endif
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
#if !defined(MOCK_ARCH_AVR)
  TEST_ASSERT_EQUAL_UINT32(1023, p.maxDuty());  // 支持设分辨率的平台
  p.write8(128);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.5f, frac(5));
#else
  TEST_ASSERT_EQUAL_UINT32(255, p.maxDuty());  // 通用平台固定 8 位
#endif
#if defined(MOCK_ESP32_CORE) || defined(MOCK_ARCH_MBED)
  TEST_ASSERT_EQUAL_UINT32(1000, mock::state().freq[5]);  // 按引脚设频率的平台
#endif
}

void test_pwm_mbed_per_pin_frequency() {
#if defined(MOCK_ARCH_MBED)
  // mbed 核心每个引脚一个 PwmOut：电机 20kHz 和舵机 50Hz 互不影响，分辨率也各算各的
  PwmOut motor, servo;
  TEST_ASSERT_TRUE(motor.begin(10, 20000, 8));
  TEST_ASSERT_TRUE(servo.begin(11, 50, 16));
  TEST_ASSERT_EQUAL(50, mock::mbedPwm(10)->periodUs());
  TEST_ASSERT_EQUAL(20000, mock::mbedPwm(11)->periodUs());
  motor.write(255);
  servo.write(32768);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 1.0f, frac(10));
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.5f, frac(11));
#else
  TEST_IGNORE_MESSAGE("仅 mbed");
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

void test_sonar_temperature_compensation() {
  HcSr04 s(18, 19, 100);
  s.begin();
  TEST_ASSERT_EQUAL_FLOAT(58.0f, s.usPerCm());  // 默认值不变
  s.setTemperature(0.0f);                       // 331.3 m/s：往返约 60.37 µs/cm
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 60.37f, s.usPerCm());
  s.update(millis());
  mock::setInput(19, HIGH);
  mock::advanceUs(6037);
  mock::setInput(19, LOW);
  TEST_ASSERT_TRUE(s.update(millis()));
  TEST_ASSERT_FLOAT_WITHIN(0.05f, 100.0f, s.cm());  // 按 58 换算会读成 104cm
  s.setTemperature(NAN);                            // 读失败不改
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 60.37f, s.usPerCm());
  s.setTemperature(500.0f);  // 限制在 85°C
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 20000.0f / (331.3f + 0.606f * 85.0f), s.usPerCm());
  // 量程上限和超时也跟着声速变：100cm 在 85°C 约 5228µs
  mock::advanceMs(60);
  s.update(millis());
  mock::setInput(19, HIGH);
  mock::advanceUs(5300);
  mock::setInput(19, LOW);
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

// ---------- JSON + Arduino String ----------
void test_json_accepts_arduino_string() {
  JsonBuffer<64> j;
  String ip("192.168.4.1"), empty("");
  j.beginObject().field("ip", ip).field("e", empty).key("v").value(String("x")).end();
  TEST_ASSERT_TRUE(j.ok());
  TEST_ASSERT_EQUAL_STRING("{\"ip\":\"192.168.4.1\",\"e\":\"\",\"v\":\"x\"}", j.c_str());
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
#if !defined(MOCK_ARCH_AVR)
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

// ---------- Relay ----------
namespace fake_relay {
int levelWhenOutput = -1;
void onMode(uint8_t pin, uint8_t mode) {
  if (pin == 12 && mode == OUTPUT) levelWhenOutput = mock::state().level[12];
}
}  // namespace fake_relay

void test_relay_active_low_and_high() {
  mock::state().level[12] = LOW;
  mock::state().modeHook = fake_relay::onMode;
  Relay low(12, true);  // 低电平触发
  low.begin();
  mock::state().modeHook = nullptr;
  TEST_ASSERT_EQUAL(OUTPUT, mock::state().mode[12]);
  TEST_ASSERT_EQUAL(HIGH, mock::state().level[12]);  // 关 = 高电平
#if !defined(MOCK_ESP32_CORE)
  TEST_ASSERT_EQUAL(HIGH, fake_relay::levelWhenOutput);  // 切成输出的瞬间已经是“关”
#endif
  TEST_ASSERT_FALSE(low.isOn());
  low.set(true);
  TEST_ASSERT_EQUAL(LOW, mock::state().level[12]);
  TEST_ASSERT_TRUE(low.isOn());

  Relay high(13);
  high.begin();
  TEST_ASSERT_EQUAL(LOW, mock::state().level[13]);
  high.set(true);
  TEST_ASSERT_EQUAL(HIGH, mock::state().level[13]);
  high.set(false);
  TEST_ASSERT_EQUAL(LOW, mock::state().level[13]);
  TEST_ASSERT_EQUAL(13, high.pin());
}

// ---------- Buzzer ----------
void test_buzzer_passive_beep_and_tune() {
#if defined(MOCK_ESP32_CORE) && MOCK_ESP32_CORE == 2
  PwmOut motor;
  motor.begin(5, 20000, 8);  // 先占了 LEDC 通道 0
#endif
  Buzzer b(9);
  b.begin();
  TEST_ASSERT_EQUAL(OUTPUT, mock::state().mode[9]);
#if defined(MOCK_ESP32_CORE) && MOCK_ESP32_CORE == 2
  TEST_ASSERT_EQUAL(2, mock::state().toneChannel);  // tone() 改用另一个通道，不和电机抢
#endif
  TEST_ASSERT_EQUAL(0, mock::state().noToneIdle);
  b.beep(2000, 30, 0);
  TEST_ASSERT_EQUAL_UINT32(2000, mock::state().toneHz[9]);
  TEST_ASSERT_TRUE(b.playing());
  b.update(29);
  TEST_ASSERT_EQUAL_UINT32(2000, mock::state().toneHz[9]);
  b.update(30);
  TEST_ASSERT_EQUAL_UINT32(0, mock::state().toneHz[9]);
  TEST_ASSERT_FALSE(b.playing());
  b.update(40);
  TEST_ASSERT_EQUAL(1, mock::state().noToneCalls);  // 静音后不再重复调用
  TEST_ASSERT_EQUAL(0, mock::state().noToneIdle);

  static const Note kTune[] = {{0, 20}, {1500, 20}};
  b.play(kTune, 2, 100);  // 开头是停顿：不发 tone，也不对空闲引脚调用 noTone
  TEST_ASSERT_EQUAL_UINT32(0, mock::state().toneHz[9]);
  TEST_ASSERT_EQUAL(0, mock::state().noToneIdle);
  b.update(120);
  TEST_ASSERT_EQUAL_UINT32(1500, mock::state().toneHz[9]);
  b.stop();
  TEST_ASSERT_EQUAL_UINT32(0, mock::state().toneHz[9]);
  TEST_ASSERT_EQUAL(0, mock::state().noToneIdle);
}

void test_buzzer_active_low() {
  Buzzer b(10, false, true);  // 有源蜂鸣器，低电平响
  b.begin();
  TEST_ASSERT_EQUAL(HIGH, mock::state().level[10]);
  b.beep(4000, 50, 0);
  TEST_ASSERT_EQUAL(LOW, mock::state().level[10]);
  TEST_ASSERT_EQUAL(0, mock::state().toneCalls);  // 有源蜂鸣器不用 tone()
  b.update(50);
  TEST_ASSERT_EQUAL(HIGH, mock::state().level[10]);
}

// ---------- Button ----------
void test_button_active_low_with_pullup() {
  Button b(4, true, true, 10);
  b.begin();
  TEST_ASSERT_EQUAL(INPUT_PULLUP, mock::state().mode[4]);
  mock::setInput(4, HIGH);  // 上拉：松开时是高电平
  TEST_ASSERT_EQUAL((int)Button::None, (int)b.update(millis()));
  mock::setInput(4, LOW);
  b.update(millis());
  mock::advanceMs(15);
  TEST_ASSERT_EQUAL((int)Button::Pressed, (int)b.update(millis()));
  TEST_ASSERT_TRUE(b.pressed());
  mock::setInput(4, HIGH);
  b.update(millis());
  mock::advanceMs(15);
  TEST_ASSERT_EQUAL((int)Button::Click, (int)b.update(millis()));  // 不识别双击时，松开即单击
  TEST_ASSERT_FALSE(b.pressed());
}

void test_button_active_high_without_pullup() {
  Button b(5, false, false, 10);
  b.begin();
  TEST_ASSERT_EQUAL(INPUT, mock::state().mode[5]);
  mock::setInput(5, HIGH);
  b.update(millis());
  mock::advanceMs(15);
  TEST_ASSERT_EQUAL((int)Button::Pressed, (int)b.update(millis()));
}

// ---------- RotaryEncoder ----------
// 顺时针一格：A 先变，B 跟上（00 → 10 → 11 → 01 → 00 按 AB 记）
static void turnCw(int a, int b) {
  mock::setInput(a, HIGH);
  mock::setInput(b, HIGH);
  mock::setInput(a, LOW);
  mock::setInput(b, LOW);
}
static void turnCcw(int a, int b) {
  mock::setInput(b, HIGH);
  mock::setInput(a, HIGH);
  mock::setInput(b, LOW);
  mock::setInput(a, LOW);
}

void test_rotary_encoder_interrupts() {
  mock::setInput(32, LOW);
  mock::setInput(33, LOW);
  RotaryEncoder knob(32, 33);
  TEST_ASSERT_TRUE(knob.begin());
  TEST_ASSERT_TRUE(knob.interruptDriven());
  TEST_ASSERT_EQUAL(INPUT_PULLUP, mock::state().mode[32]);
  turnCw(32, 33);
  turnCw(32, 33);
  TEST_ASSERT_EQUAL(8, knob.count());
  TEST_ASSERT_EQUAL(2, knob.readDetentDelta());
  turnCcw(32, 33);
  TEST_ASSERT_EQUAL(-1, knob.readDetentDelta());
  TEST_ASSERT_EQUAL(0, knob.readDetentDelta());
  TEST_ASSERT_EQUAL(0, knob.errors());
  knob.end();
  TEST_ASSERT_FALSE(knob.interruptDriven());
  turnCw(32, 33);  // 停用后不再计数
  TEST_ASSERT_EQUAL(4, knob.count());
}

void test_rotary_encoder_polling_fallback() {
  mock::state().irqCapable[12] = false;
  RotaryEncoder knob(12, 13, 1);
  TEST_ASSERT_FALSE(knob.begin(false));
  TEST_ASSERT_EQUAL(INPUT, mock::state().mode[12]);
  const int seq[4][2] = {{HIGH, LOW}, {HIGH, HIGH}, {LOW, HIGH}, {LOW, LOW}};
  for (int i = 0; i < 4; i++) {
    mock::setInput(12, seq[i][0]);
    mock::setInput(13, seq[i][1]);
    knob.update();
  }
  TEST_ASSERT_EQUAL(4, knob.count());
  TEST_ASSERT_EQUAL(4, knob.detents());
  knob.reset();
  TEST_ASSERT_EQUAL(0, knob.count());
}

// ---------- Stepper ----------
static long runFor(Stepper& m, uint32_t ms) {
  long steps = 0;
  for (uint32_t t = 0; t < ms * 10u; t++) {  // 每 100µs 调一次 run，相当于很快的 loop()
    if (m.run(micros())) steps++;
    mock::advanceUs(100);
  }
  return steps;
}

void test_stepper_step_dir_pulses() {
  Stepper m = Stepper::stepDir(26, 27, 14);
  m.begin();
  TEST_ASSERT_EQUAL(OUTPUT, mock::state().mode[26]);
  TEST_ASSERT_EQUAL(LOW, level(14));  // EN 低电平使能
  m.setMaxSpeed(2000);
  m.setAcceleration(4000);
  m.moveTo(200);
  runFor(m, 2000);
  TEST_ASSERT_EQUAL(200, m.position());
  TEST_ASSERT_FALSE(m.running());
  TEST_ASSERT_EQUAL_UINT32(200, mock::state().rises[26]);
  TEST_ASSERT_EQUAL(HIGH, level(27));
  TEST_ASSERT_EQUAL(LOW, level(26));  // 脉冲结束后 STEP 回到低电平
  m.moveTo(150);
  runFor(m, 2000);
  TEST_ASSERT_EQUAL(150, m.position());
  TEST_ASSERT_EQUAL_UINT32(250, mock::state().rises[26]);
  TEST_ASSERT_EQUAL(LOW, level(27));
  m.enable(false);
  TEST_ASSERT_EQUAL(HIGH, level(14));
}

void test_stepper_invert_dir() {
  Stepper m = Stepper::stepDir(26, 27, 0xFF, true);
  m.begin();
  m.move(10);
  runFor(m, 500);
  TEST_ASSERT_EQUAL(10, m.position());
  TEST_ASSERT_EQUAL(LOW, level(27));
  m.move(-10);
  runFor(m, 500);
  TEST_ASSERT_EQUAL(HIGH, level(27));
}

static uint8_t coils() {
  return static_cast<uint8_t>(level(8) | (level(9) << 1) | (level(10) << 2) | (level(11) << 3));
}

void test_stepper_four_wire_phases() {
  Stepper m = Stepper::fourWire(8, 9, 10, 11);
  m.begin();
  TEST_ASSERT_EQUAL_HEX8(0x1, coils());  // 上电保持在第 0 相
  m.setAcceleration(0);
  m.setMaxSpeed(1000);
  const uint8_t expect[8] = {0x3, 0x2, 0x6, 0x4, 0xC, 0x8, 0x9, 0x1};
  m.moveTo(8);
  for (int i = 0; i < 8; i++) {
    while (!m.run(micros())) mock::advanceUs(100);
    TEST_ASSERT_EQUAL_HEX8(expect[i], coils());
  }
  m.enable(false);
  TEST_ASSERT_EQUAL_HEX8(0x0, coils());
}

void test_stepper_full_step_and_disable_holds_position() {
  Stepper m = Stepper::fourWire(8, 9, 10, 11, false);
  m.begin();
  TEST_ASSERT_EQUAL_HEX8(0x3, coils());
  m.moveTo(-1);
  m.setAcceleration(0);
  while (!m.run(micros())) mock::advanceUs(100);
  TEST_ASSERT_EQUAL_HEX8(0x9, coils());
  m.moveTo(100);
  m.enable(false);
  TEST_ASSERT_EQUAL(0, runFor(m, 200));  // 断电时不走步、位置不变
  TEST_ASSERT_EQUAL(-1, m.position());
  m.enable(true);
  TEST_ASSERT_EQUAL_HEX8(0x9, coils());
  runFor(m, 1000);
  TEST_ASSERT_EQUAL(100, m.position());
}

// ---------- Settings ----------
struct Cfg {
  int16_t trim;
  uint16_t obstacleCm;
  char name[8];
};
static const Cfg kDefaults = {0, 25, "car"};

#if !defined(MOCK_ARCH_MBED)
// 实际写入存储的次数：NVS 是 putBytes 次数，EEPROM 是改写的字节数或 commit 次数
static int storageWrites() {
#if defined(MOCK_ESP32_CORE)
  return mock::nvsWrites();
#elif defined(MOCK_ARCH_STM32) || defined(MOCK_ARCH_ESP8266) || defined(MOCK_ARCH_RP2040)
  return mock::eeprom().commits;
#else
  return mock::eeprom().byteWrites;
#endif
}
#endif

#if defined(MOCK_ARCH_MBED)
void test_settings_no_storage_on_mbed() {
  Settings<Cfg> s(1);
  TEST_ASSERT_FALSE(s.begin());
  Cfg c;
  TEST_ASSERT_EQUAL((int)SettingsStatus::NoStorage, (int)s.load(c, kDefaults));
  TEST_ASSERT_EQUAL(25, c.obstacleCm);  // 仍然得到默认值
  TEST_ASSERT_FALSE(s.save(c));
}
#else
void test_settings_roundtrip_and_no_redundant_writes() {
  Settings<Cfg> s(1, 16);
  TEST_ASSERT_TRUE(s.begin());
#if defined(MOCK_ARCH_ESP8266) || defined(MOCK_ARCH_RP2040)
  TEST_ASSERT_EQUAL(16 + Settings<Cfg>::kRecordSize, mock::eeprom().length);  // 按需申请模拟 EEPROM
#endif
  Cfg c;
  TEST_ASSERT_EQUAL((int)SettingsStatus::Empty, (int)s.load(c, kDefaults));
  TEST_ASSERT_EQUAL(25, c.obstacleCm);
  TEST_ASSERT_EQUAL_STRING("car", c.name);

  c.trim = -7;
  c.obstacleCm = 40;
  TEST_ASSERT_TRUE(s.save(c));
  int writes = storageWrites();
  TEST_ASSERT_TRUE(writes > 0);
  TEST_ASSERT_TRUE(s.save(c));  // 内容没变：不写
  TEST_ASSERT_EQUAL(writes, storageWrites());

  Cfg back;
  TEST_ASSERT_EQUAL((int)SettingsStatus::Ok, (int)s.load(back, kDefaults));
  TEST_ASSERT_EQUAL(-7, back.trim);
  TEST_ASSERT_EQUAL(40, back.obstacleCm);

  TEST_ASSERT_TRUE(s.erase());
  TEST_ASSERT_EQUAL((int)SettingsStatus::Empty, (int)s.load(back, kDefaults));
  TEST_ASSERT_EQUAL(25, back.obstacleCm);
}

void test_settings_version_change_uses_defaults() {
  Settings<Cfg> v1(1);
  v1.begin();
  Cfg c = kDefaults;
  c.trim = 3;
  v1.save(c);
  Settings<Cfg> v2(2);  // 固件升级后改了设置格式
  v2.begin();
  Cfg out;
  TEST_ASSERT_EQUAL((int)SettingsStatus::BadVersion, (int)v2.load(out, kDefaults));
  TEST_ASSERT_EQUAL(0, out.trim);
}

#endif

#if !defined(MOCK_ESP32_CORE) && !defined(MOCK_ARCH_MBED)
void test_settings_detects_corruption_and_fits_eeprom() {
  Settings<Cfg> s(1);
  s.begin();
  Cfg c = kDefaults;
  s.save(c);
  mock::eeprom().data[9] ^= 0x01;  // 数据区翻转一位：比如写到一半断电
  Cfg out;
  TEST_ASSERT_EQUAL((int)SettingsStatus::BadCrc, (int)s.load(out, kDefaults));
#if !defined(MOCK_ARCH_ESP8266) && !defined(MOCK_ARCH_RP2040)
  Settings<Cfg> tooFar(1, 1020);  // 超出 1KB 的 EEPROM
  TEST_ASSERT_FALSE(tooFar.begin());
  TEST_ASSERT_FALSE(tooFar.save(c));
  TEST_ASSERT_EQUAL((int)SettingsStatus::NoStorage, (int)tooFar.load(out, kDefaults));
#endif
}
#endif

#if defined(MOCK_ARCH_AVR)
void test_settings_avr_updates_only_changed_bytes() {
  Settings<Cfg> s(1);
  s.begin();
  Cfg c = kDefaults;
  s.save(c);
  int before = mock::eeprom().byteWrites;
  c.trim = 1;  // 改一个字段：只有它和 CRC 的字节会被改写
  s.save(c);
  TEST_ASSERT_TRUE(mock::eeprom().byteWrites - before <= 6);
}
#endif

// ---------- 看门狗 ----------
void test_watchdog_begin_feed_and_platform_timeouts() {
  Watchdog wdt;
  TEST_ASSERT_TRUE(Watchdog::supported());
  TEST_ASSERT_FALSE(wdt.running());
  wdt.feed();  // begin 之前什么也不做
  TEST_ASSERT_EQUAL_UINT32(0, mock::watchdog().feeds);
  TEST_ASSERT_FALSE(wdt.begin(0));

  TEST_ASSERT_TRUE(wdt.begin(3000));
  TEST_ASSERT_TRUE(wdt.running());
  TEST_ASSERT_TRUE(mock::watchdog().enabled);
#if defined(MOCK_ARCH_AVR)
  TEST_ASSERT_EQUAL(WDTO_4S, mock::watchdog().avrSlot);  // 不小于 3 s 的最近一档
  TEST_ASSERT_EQUAL_UINT32(4000, wdt.timeoutMs());
#elif defined(MOCK_ARCH_ESP8266)
  TEST_ASSERT_EQUAL_UINT32(3200, wdt.timeoutMs());  // 固定的软件看门狗
#else
  TEST_ASSERT_EQUAL_UINT32(3000, wdt.timeoutMs());
  TEST_ASSERT_EQUAL_UINT32(3000, mock::watchdog().timeoutMs);
#endif
  wdt.feed();
  wdt.feed();
  TEST_ASSERT_EQUAL_UINT32(2, mock::watchdog().feeds);

  // 超过上限取上限，低于下限取下限
#if defined(MOCK_ARCH_AVR)
  TEST_ASSERT_TRUE(wdt.begin(60000));
  TEST_ASSERT_EQUAL(WDTO_8S, mock::watchdog().avrSlot);
  TEST_ASSERT_EQUAL_UINT32(8000, wdt.timeoutMs());
  TEST_ASSERT_TRUE(wdt.begin(1));
  TEST_ASSERT_EQUAL(WDTO_15MS, mock::watchdog().avrSlot);
#elif defined(MOCK_ARCH_STM32)
  TEST_ASSERT_TRUE(wdt.begin(100000));
  TEST_ASSERT_EQUAL_UINT32(IWDG_TIMEOUT_MAX / 1000u, wdt.timeoutMs());
  TEST_ASSERT_TRUE(wdt.begin(4294967u));  // ms 换成 µs 会超出 32 位
  TEST_ASSERT_EQUAL_UINT32(IWDG_TIMEOUT_MAX / 1000u, wdt.timeoutMs());
#elif defined(MOCK_ARCH_MBED) || defined(MOCK_ARCH_RP2040)
  TEST_ASSERT_TRUE(wdt.begin(20000));
  TEST_ASSERT_EQUAL_UINT32(8388, wdt.timeoutMs());
  TEST_ASSERT_EQUAL_UINT32(8388, mock::watchdog().timeoutMs);
#endif
}

void test_watchdog_end_and_reset_reason() {
  Watchdog wdt;
  TEST_ASSERT_TRUE(wdt.end());  // 没开启时关闭算成功
  TEST_ASSERT_FALSE(Watchdog::causedLastReset());
  wdt.begin(2000);
#if defined(MOCK_ARCH_AVR) || defined(MOCK_ESP32_CORE)
  TEST_ASSERT_TRUE(wdt.end());
  TEST_ASSERT_FALSE(wdt.running());
  TEST_ASSERT_FALSE(mock::watchdog().enabled);
  wdt.feed();
  TEST_ASSERT_EQUAL_UINT32(0, mock::watchdog().feeds);
#else
  TEST_ASSERT_FALSE(wdt.end());  // 一旦开启不能关闭
  TEST_ASSERT_TRUE(wdt.running());
#endif
  mock::watchdog().resetByWatchdog = true;
#if defined(MOCK_ARCH_AVR)
  TEST_ASSERT_FALSE(Watchdog::causedLastReset());  // 引导程序清掉了复位原因
#else
  TEST_ASSERT_TRUE(Watchdog::causedLastReset());
#endif
}

#if defined(MOCK_ESP32_CORE)
void test_watchdog_esp32_task_wdt() {
  Watchdog wdt;
#if MOCK_ESP32_CORE >= 3
  // 核心已初始化 TWDT：改用 reconfigure，保留 CPU0 空闲任务的订阅，超时触发复位
  mock::watchdog().twdtInitialized = true;
  TEST_ASSERT_TRUE(wdt.begin(2500));
  TEST_ASSERT_EQUAL(1, mock::watchdog().twdtReconfigureCalls);
  TEST_ASSERT_EQUAL(0, mock::watchdog().twdtInitCalls);
  TEST_ASSERT_EQUAL_UINT32(2500, wdt.timeoutMs());
  TEST_ASSERT_EQUAL_UINT32(1, mock::watchdog().twdtIdleMask);
  TEST_ASSERT_TRUE(mock::watchdog().twdtPanic);
  // 没初始化时退回 init
  mock::resetWatchdog();
  Watchdog other;
  TEST_ASSERT_TRUE(other.begin(1500));
  TEST_ASSERT_EQUAL(1, mock::watchdog().twdtInitCalls);
  TEST_ASSERT_EQUAL_UINT32(1500, mock::watchdog().timeoutMs);
#else
  TEST_ASSERT_TRUE(wdt.begin(2500));  // IDF 4.4 按秒，向上取整
  TEST_ASSERT_EQUAL_UINT32(3000, wdt.timeoutMs());
  TEST_ASSERT_EQUAL_UINT32(3000, mock::watchdog().timeoutMs);
  TEST_ASSERT_TRUE(mock::watchdog().twdtPanic);
#endif
  TEST_ASSERT_TRUE(mock::watchdog().taskSubscribed);
  // 再次 begin：任务已订阅也算成功
  Watchdog again;
  TEST_ASSERT_TRUE(again.begin(5000));
  TEST_ASSERT_EQUAL_UINT32(5000, again.timeoutMs());
}
#endif

// ---------- 模拟输入 ----------
void test_analog_defaults_and_millivolts() {
#if defined(MOCK_ESP32_CORE)
  TEST_ASSERT_EQUAL(12, kAnalogBits);
  TEST_ASSERT_EQUAL(4095, kAnalogMax);
  mock::state().level[34] = 1234;  // 走核心的 analogReadMilliVolts
  TEST_ASSERT_EQUAL_UINT32(1234, readMilliVolts(34));
  TEST_ASSERT_EQUAL_UINT32(1234, readMilliVolts(34, 8, 5000, 10));  // ESP32 上参考电压、位数不用
#else
  TEST_ASSERT_EQUAL(10, kAnalogBits);
  TEST_ASSERT_EQUAL(1023, kAnalogMax);
#if defined(MOCK_ARCH_AVR)
  TEST_ASSERT_EQUAL(5000, kAnalogRefMilliVolts);
#else
  TEST_ASSERT_EQUAL(3300, kAnalogRefMilliVolts);
#endif
  mock::state().level[5] = 512;
  TEST_ASSERT_EQUAL_UINT32((512u * kAnalogRefMilliVolts + 511u) / 1023u, readMilliVolts(5));
  TEST_ASSERT_EQUAL_UINT32(1652, readMilliVolts(5, 4, 3300));     // 自己给参考电压
  TEST_ASSERT_EQUAL_UINT32(413, readMilliVolts(5, 0, 3300, 12));  // 0 次按 1 次；12 位量程
#endif
}

// ---------- I2C ----------
// 假从机：SDA 被它拉低，直到收到 releaseAfter 个 SCL 上升沿；sclStuck 时 SCL 一直是低
namespace fake_i2c {
const uint8_t kSda = 20, kScl = 21;
int releaseAfter = 0;
int clocks = 0;
bool sclStuck = false;
bool stopSeen = false;
uint8_t lastMode[mock::kPins];

int read(uint8_t pin) {
  const mock::State& s = mock::state();
  bool drivenLow = s.mode[pin] == OUTPUT && s.level[pin] == LOW;
  if (pin == kScl) return drivenLow || sclStuck ? LOW : HIGH;
  if (pin == kSda) return drivenLow || clocks < releaseAfter ? LOW : HIGH;
  return s.level[pin];
}

void mode(uint8_t pin, uint8_t m) {
  bool released = m == INPUT_PULLUP && lastMode[pin] == OUTPUT;
  if (pin == kScl && released) clocks++;
  if (pin == kSda && released && read(kScl) == HIGH) stopSeen = true;  // SCL 高时 SDA 上升 = STOP
  lastMode[pin] = m;
}

void install(int release, bool stuck) {
  releaseAfter = release;
  clocks = 0;
  sclStuck = stuck;
  stopSeen = false;
  memset(lastMode, 0xFF, sizeof(lastMode));
  mock::state().readHook = read;
  mock::state().modeHook = mode;
}
}  // namespace fake_i2c

void test_i2c_recover_bus() {
  using namespace fake_i2c;
  install(0, false);  // 总线空闲：不打时钟
  TEST_ASSERT_TRUE(i2cRecoverBus(kSda, kScl));
  TEST_ASSERT_EQUAL(0, clocks);
  TEST_ASSERT_EQUAL(INPUT_PULLUP, mock::state().mode[kSda]);  // 结束时两根线都释放
  TEST_ASSERT_EQUAL(INPUT_PULLUP, mock::state().mode[kScl]);

  install(3, false);  // 从机还差 3 位
  TEST_ASSERT_TRUE(i2cRecoverBus(kSda, kScl));
  TEST_ASSERT_EQUAL(3 + 1, clocks);  // 3 个时钟 + STOP 里的一次
  TEST_ASSERT_TRUE(stopSeen);
  TEST_ASSERT_EQUAL(INPUT_PULLUP, mock::state().mode[kSda]);
  TEST_ASSERT_EQUAL(INPUT_PULLUP, mock::state().mode[kScl]);

  install(100, false);  // 一直不放：最多 9 个时钟，然后报告失败
  TEST_ASSERT_FALSE(i2cRecoverBus(kSda, kScl));
  TEST_ASSERT_EQUAL(9 + 1, clocks);

  install(0, true);  // SCL 一直低：等满 2 ms 后放弃，不打时钟
  uint32_t before = micros();
  TEST_ASSERT_FALSE(i2cRecoverBus(kSda, kScl));
  TEST_ASSERT_TRUE(micros() - before >= 2000u);
  TEST_ASSERT_EQUAL(0, clocks);
}

void test_i2c_scan() {
  TwoWire bus;
  bus.present[0x03] = true;  // 保留地址，不扫
  bus.present[0x3C] = true;
  bus.present[0x76] = true;
  uint8_t found[4] = {};
  TEST_ASSERT_EQUAL(2, i2cScan(bus, found, sizeof(found)));
  TEST_ASSERT_EQUAL_HEX8(0x3C, found[0]);
  TEST_ASSERT_EQUAL_HEX8(0x76, found[1]);
  TEST_ASSERT_EQUAL(0x77 - 0x08 + 1, bus.transmissions);
  uint8_t one[1] = {};
  TEST_ASSERT_EQUAL(2, i2cScan(bus, one, 1));  // 只写得下一个，但如实报告总数
  TEST_ASSERT_EQUAL_HEX8(0x3C, one[0]);
  TEST_ASSERT_EQUAL(2, i2cScan(bus));
}

// SHT4x：收到测量命令后过 conversionMs 才有数据，提前读不应答（按模拟的 millis() 计时）
struct TimedSht4x : MockI2cDevice {
  uint32_t readyAt = 0;
  bool measuring = false;
  bool onWrite(const uint8_t* data, size_t len) override {
    if (len == 1 && data[0] == 0xFD) {
      measuring = true;
      readyAt = millis() + 9;  // 高精度档最长 8.3 ms
    }
    return true;
  }
  size_t onRead(uint8_t* out, size_t len) override {
    if (!measuring || len != 6 || static_cast<int32_t>(millis() - readyAt) < 0) return 0;
    measuring = false;
    const uint8_t words[6] = {0x66, 0x66, 0, 0x80, 0x00, 0};  // 25 °C 左右、56.5 %RH
    memcpy(out, words, 6);
    out[2] = crc8Sensirion(out, 2);
    out[5] = crc8Sensirion(out + 3, 2);
    return 6;
  }
};

void test_measure_now() {
  TwoWire bus;
  TimedSht4x dev;
  bus.devices[0x44] = &dev;
  Sht4x sht(0x44, HumidityPrecision::High, 60000);
  TEST_ASSERT_TRUE(sht.begin(bus, millis()));
  const uint32_t t0 = millis();
  TEST_ASSERT_TRUE(measureNow(sht, bus));  // 不等 60 秒的周期
  TEST_ASSERT_TRUE(millis() - t0 >= 9 && millis() - t0 <= 12);
  TEST_ASSERT_FLOAT_WITHIN(0.1f, 25.0f, sht.celsius());
  TEST_ASSERT_TRUE(measureNow(sht, bus));  // 马上再测一次也行

  bus.devices[0x44] = nullptr;  // 拔掉：发命令失败，立刻返回 false，不等超时
  const uint32_t t1 = millis();
  TEST_ASSERT_FALSE(measureNow(sht, bus));
  TEST_ASSERT_TRUE(millis() - t1 < 5);
}

// 4×3 键盘：按下的键把所在列接到所在行；只有输出低电平的行能把列拉低
namespace fake_keypad {
const uint8_t kRows[] = {30, 31, 32, 33};
const uint8_t kCols[] = {34, 35, 36};
bool down[4][3];

int read(uint8_t pin) {
  const mock::State& s = mock::state();
  for (uint8_t c = 0; c < 3; c++) {
    if (pin != kCols[c]) continue;
    for (uint8_t r = 0; r < 4; r++) {
      if (down[r][c] && s.mode[kRows[r]] == OUTPUT && s.level[kRows[r]] == LOW) return LOW;
    }
    return s.mode[pin] == INPUT_PULLUP ? HIGH : LOW;  // 没开上拉时悬空，按读到低处理
  }
  return s.level[pin];
}

void install() {
  memset(down, 0, sizeof(down));
  mock::state().readHook = read;
}
}  // namespace fake_keypad

void test_keypad_scan_and_keys() {
  using namespace fake_keypad;
  install();
  Keypad<4, 3> kp(kRows, kCols, "123456789*0#", 10);
  kp.begin();
  for (uint8_t r : kRows) TEST_ASSERT_EQUAL(INPUT, mock::state().mode[r]);
  for (uint8_t c : kCols) TEST_ASSERT_EQUAL(INPUT_PULLUP, mock::state().mode[c]);
  TEST_ASSERT_FALSE(kp.update(millis()));
  TEST_ASSERT_EQUAL(0, kp.getKey());

  down[2][1] = true;  // '8'
  TEST_ASSERT_FALSE(kp.update(millis()));
  mock::advanceMs(10);
  TEST_ASSERT_TRUE(kp.update(millis()));
  for (uint8_t r : kRows) TEST_ASSERT_EQUAL(INPUT, mock::state().mode[r]);  // 扫完每行都回到高阻
  TEST_ASSERT_TRUE(kp.isPressed('8'));
  TEST_ASSERT_FALSE(kp.isPressed('5'));
  TEST_ASSERT_EQUAL('8', kp.getKey());
  TEST_ASSERT_EQUAL(0, kp.getKey());

  // 同一列两个键一起按：两行轮流输出，互不干扰
  down[2][1] = false;
  down[0][0] = true;
  down[3][0] = true;
  kp.update(millis());
  mock::advanceMs(10);
  TEST_ASSERT_TRUE(kp.update(millis()));
  TEST_ASSERT_EQUAL('1', kp.getKey());  // '8' 的松开事件被跳过
  TEST_ASSERT_EQUAL('*', kp.getKey());
  TEST_ASSERT_EQUAL(2, kp.logic().pressedCount());
  TEST_ASSERT_EQUAL('#', kp.keyAt(3, 2));
  TEST_ASSERT_EQUAL(0, kp.keyAt(4, 0));

  // 不给 keymap：用事件取行列号
  Keypad<4, 3> raw(kRows, kCols);
  raw.begin();
  raw.update(millis());
  mock::advanceMs(10);
  TEST_ASSERT_TRUE(raw.update(millis()));
  KeyEvent e;
  TEST_ASSERT_TRUE(raw.nextEvent(e));
  TEST_ASSERT_EQUAL(0, e.row);
  TEST_ASSERT_EQUAL(0, e.col);
  TEST_ASSERT_TRUE(e.down);
  TEST_ASSERT_EQUAL(0, raw.getKey());  // 剩下的 '*' 事件没有字符
  TEST_ASSERT_FALSE(raw.isPressed('1'));
  const Keypad<4, 3>& constRaw = raw;
  TEST_ASSERT_EQUAL(2, constRaw.logic().pressedCount());
}

struct LogCapture {
  char text[160] = "";
  void print(const char* s) { strncat(text, s, sizeof(text) - strlen(text) - 1); }
};

void test_logger_flash_format_strings() {
  LogCapture out;
  Logger<LogCapture, 48> logger(out, LogLevel::Info, nullptr);
  logger.info("cfg", F("period=%u name=%s"), 250u, "kitchen");
  TEST_ASSERT_EQUAL_STRING("I cfg: period=250 name=kitchen\r\n", out.text);
  out.text[0] = '\0';
  logger.debug("pid", F("不输出 %d"), 1);  // 级别不够
  TEST_ASSERT_EQUAL_STRING("", out.text);
  logger.warn("w", F("%s"), "012345678901234567890123456789012345678901234567890123456789");  // 超长截断
  TEST_ASSERT_EQUAL(47u + 2u, strlen(out.text));
  out.text[0] = '\0';
  logger.error(nullptr, F("x"));
  TEST_ASSERT_EQUAL_STRING("E -: x\r\n", out.text);
  Logger<LogCapture> timed(out, LogLevel::Debug, clockMs);
  out.text[0] = '\0';
  mock::advanceMs(1234);
  timed.debug("t", F("ok"));
  char expect[40];
  snprintf(expect, sizeof(expect), "[%5lu.%03u] D t: ok\r\n", static_cast<unsigned long>(millis() / 1000u),
           static_cast<unsigned>(millis() % 1000u));
  TEST_ASSERT_EQUAL_STRING(expect, out.text);
}

// ---------- Modbus ----------
namespace {
// 假的 RS485 串口：记下发出的字节和发送时 DE 脚的电平，测试往里塞回复
struct FakeRs485 : Stream {
  uint8_t rx[32];
  size_t rxHead = 0, rxTail = 0;
  uint8_t tx[64];
  size_t txLen = 0;
  int dePin = -1;
  int deLowWrites = 0;  // DE 为低时发出的字节数（应为 0）
  int flushes = 0;
  int deAtFlush = -1;
  int available() override { return static_cast<int>(rxTail - rxHead); }
  int read() override { return rxHead < rxTail ? rx[rxHead++] : -1; }
  using Stream::write;
  size_t write(uint8_t b) override {
    if (txLen < sizeof(tx)) tx[txLen++] = b;
    if (dePin >= 0 && mock::state().level[dePin] != HIGH) deLowWrites++;
    return 1;
  }
  void flush() override {
    flushes++;
    if (dePin >= 0) deAtFlush = mock::state().level[dePin];
  }
  void inject(const uint8_t* b, size_t n) {
    if (rxHead == rxTail) rxHead = rxTail = 0;
    for (size_t i = 0; i < n && rxTail < sizeof(rx); i++) rx[rxTail++] = b[i];
  }
};
}  // namespace

void test_modbus_master_de_pin_gap_and_reply() {
  FakeRs485 io;
  io.dePin = 5;
  ModbusMaster<4> bus(io, 9600, 5, 100);
  bus.begin();
  TEST_ASSERT_EQUAL(OUTPUT, mock::state().mode[5]);
  TEST_ASSERT_EQUAL(LOW, level(5));

  const uint8_t req[] = {0x01, 0x04, 0x00, 0x01, 0x00, 0x02, 0x20, 0x0B};
  TEST_ASSERT_TRUE(bus.readInput(1, 1, 2));
  TEST_ASSERT_FALSE(bus.poll());  // 刚 begin()，帧间隔（9600 波特 5 + 1 ms）没到
  TEST_ASSERT_EQUAL(0, io.txLen);
  mock::advanceMs(6);
  const uint8_t stale = 0x99;
  io.inject(&stale, 1);  // 上一轮迟到的字节
  TEST_ASSERT_FALSE(bus.poll());
  TEST_ASSERT_EQUAL(sizeof(req), io.txLen);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(req, io.tx, sizeof(req));
  TEST_ASSERT_EQUAL(0, io.deLowWrites);   // 发送期间 DE 为高
  TEST_ASSERT_EQUAL(1, io.flushes);       // 等最后一个字节发完
  TEST_ASSERT_EQUAL(HIGH, io.deAtFlush);  // 之后才松开
  TEST_ASSERT_EQUAL(LOW, level(5));       // 切回接收
  TEST_ASSERT_EQUAL(0, io.available());   // 旧字节在发送前清掉了
  TEST_ASSERT_TRUE(bus.busy());

  const uint8_t reply[] = {0x01, 0x04, 0x04, 0x01, 0x31, 0x02, 0x22, 0x2A, 0xCE};
  mock::advanceMs(30);
  io.inject(reply, sizeof(reply));
  TEST_ASSERT_TRUE(bus.poll());
  TEST_ASSERT_TRUE(bus.ok());
  TEST_ASSERT_EQUAL_UINT16(305, bus.reg(0));
  TEST_ASSERT_EQUAL_UINT16(546, bus.reg(1));
  TEST_ASSERT_FALSE(bus.poll());

  // 下一个请求要等回复之后安静满一个帧间隔
  io.txLen = 0;
  TEST_ASSERT_TRUE(bus.readInput(1, 1, 2));
  mock::advanceMs(5);
  TEST_ASSERT_FALSE(bus.poll());
  TEST_ASSERT_EQUAL(0, io.txLen);
  mock::advanceMs(1);
  TEST_ASSERT_FALSE(bus.poll());
  TEST_ASSERT_EQUAL(sizeof(req), io.txLen);

  // 没有回复：发完 100 ms 超时
  mock::advanceMs(99);
  TEST_ASSERT_FALSE(bus.poll());
  mock::advanceMs(1);
  TEST_ASSERT_TRUE(bus.poll());
  TEST_ASSERT_EQUAL(ModbusRtu::Timeout, bus.status());
}

void test_modbus_master_without_de_pin_and_broadcast() {
  FakeRs485 io;
  ModbusMaster<> bus(io, 9600, -1, 100);
  bus.begin();
  mock::advanceMs(10);
  TEST_ASSERT_TRUE(bus.writeRegister(ModbusRtu::kBroadcast, 2, 1));
  TEST_ASSERT_TRUE(bus.poll());  // 广播发完就算成功
  TEST_ASSERT_TRUE(bus.ok());
  TEST_ASSERT_EQUAL(8, io.txLen);
  TEST_ASSERT_EQUAL(0, io.flushes);  // 不接 DE 脚就不等发送完毕

  // 广播之后留 100 ms 给从站处理，再加上 8 字节的发送时间（9600 波特约 11 ms）
  io.txLen = 0;
  TEST_ASSERT_TRUE(bus.readHolding(1, 0, 1));
  mock::advanceMs(110);
  TEST_ASSERT_FALSE(bus.poll());
  TEST_ASSERT_EQUAL(0, io.txLen);
  mock::advanceMs(1);
  TEST_ASSERT_FALSE(bus.poll());
  TEST_ASSERT_EQUAL(8, io.txLen);

  // 超时也把发送时间算进去：100 + 11 ms
  mock::advanceMs(110);
  TEST_ASSERT_FALSE(bus.poll());
  mock::advanceMs(1);
  TEST_ASSERT_TRUE(bus.poll());
  TEST_ASSERT_EQUAL(ModbusRtu::Timeout, bus.status());
}

void test_modbus_master_waits_for_quiet_bus_but_not_forever() {
  FakeRs485 io;
  ModbusMaster<> bus(io, 9600, -1, 50);
  bus.begin();
  const uint8_t noise = 0x00;
  // 每毫秒一个杂波字节，总线一直不安静（比如没接偏置电阻的空线）
  for (int i = 0; i < 10; i++) {
    io.inject(&noise, 1);
    bus.poll();
    mock::advanceMs(1);
  }
  TEST_ASSERT_TRUE(bus.readHolding(1, 0, 1));
  for (int i = 0; i < 56; i++) {
    io.inject(&noise, 1);
    bus.poll();
    TEST_ASSERT_EQUAL(0, io.txLen);
    mock::advanceMs(1);
  }
  io.inject(&noise, 1);
  bus.poll();  // 等满超时 50 ms + 帧间隔 6 ms，照发
  TEST_ASSERT_EQUAL(8, io.txLen);
  TEST_ASSERT_EQUAL(ModbusRtu::Waiting, bus.status());
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_pwm_begin_and_write);
  RUN_TEST(test_pwm_resolution_and_frequency);
  RUN_TEST(test_pwm_esp32_v2_channels_use_separate_timers);
  RUN_TEST(test_pwm_mbed_per_pin_frequency);
  RUN_TEST(test_hbridge_pwm_dir);
  RUN_TEST(test_hbridge_invert);
  RUN_TEST(test_hbridge_in_in);
  RUN_TEST(test_sonar_interrupt_mode_does_not_block);
  RUN_TEST(test_sonar_timeout_means_no_reading);
  RUN_TEST(test_sonar_ignores_stale_echo);
  RUN_TEST(test_sonar_falls_back_to_pulse_in);
  RUN_TEST(test_sonar_temperature_compensation);
  RUN_TEST(test_json_accepts_arduino_string);
  RUN_TEST(test_sonar_measure_now_blocks_until_timeout_without_echo);
  RUN_TEST(test_pulse_counter_with_debounce);
  RUN_TEST(test_pulse_counter_rising_only_and_slots);
  RUN_TEST(test_servo);
  RUN_TEST(test_relay_active_low_and_high);
  RUN_TEST(test_buzzer_passive_beep_and_tune);
  RUN_TEST(test_buzzer_active_low);
  RUN_TEST(test_button_active_low_with_pullup);
  RUN_TEST(test_button_active_high_without_pullup);
  RUN_TEST(test_rotary_encoder_interrupts);
  RUN_TEST(test_rotary_encoder_polling_fallback);
  RUN_TEST(test_stepper_step_dir_pulses);
  RUN_TEST(test_stepper_invert_dir);
  RUN_TEST(test_stepper_four_wire_phases);
  RUN_TEST(test_stepper_full_step_and_disable_holds_position);
#if defined(MOCK_ARCH_MBED)
  RUN_TEST(test_settings_no_storage_on_mbed);
#else
  RUN_TEST(test_settings_roundtrip_and_no_redundant_writes);
  RUN_TEST(test_settings_version_change_uses_defaults);
#endif
#if !defined(MOCK_ESP32_CORE) && !defined(MOCK_ARCH_MBED)
  RUN_TEST(test_settings_detects_corruption_and_fits_eeprom);
#endif
#if defined(MOCK_ARCH_AVR)
  RUN_TEST(test_settings_avr_updates_only_changed_bytes);
#endif
  RUN_TEST(test_analog_defaults_and_millivolts);
  RUN_TEST(test_i2c_recover_bus);
  RUN_TEST(test_i2c_scan);
  RUN_TEST(test_measure_now);
  RUN_TEST(test_keypad_scan_and_keys);
  RUN_TEST(test_logger_flash_format_strings);
  RUN_TEST(test_modbus_master_de_pin_gap_and_reply);
  RUN_TEST(test_modbus_master_without_de_pin_and_broadcast);
  RUN_TEST(test_modbus_master_waits_for_quiet_bus_but_not_forever);
  RUN_TEST(test_watchdog_begin_feed_and_platform_timeouts);
  RUN_TEST(test_watchdog_end_and_reset_reason);
#if defined(MOCK_ESP32_CORE)
  RUN_TEST(test_watchdog_esp32_task_wdt);
#endif
  return UNITY_END();
}
