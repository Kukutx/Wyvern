// 纯逻辑：numeric / timing / filter / pid / text / battery
#include <unity.h>

#include <wyvern_battery.h>
#include <wyvern_filter.h>
#include <wyvern_numeric.h>
#include <wyvern_pid.h>
#include <wyvern_text.h>
#include <wyvern_timing.h>

using namespace wyvern;

void setUp() {}
void tearDown() {}

// ---------- numeric ----------
void test_clamp_sign_abs() {
  TEST_ASSERT_EQUAL(5, clamp(5, 0, 10));
  TEST_ASSERT_EQUAL(0, clamp(-3, 0, 10));
  TEST_ASSERT_EQUAL(10, clamp(42, 0, 10));
  TEST_ASSERT_EQUAL_FLOAT(1.5f, clamp(1.5f, 0.0f, 2.0f));
  TEST_ASSERT_EQUAL(-1, signOf(-7));
  TEST_ASSERT_EQUAL(0, signOf(0));
  TEST_ASSERT_EQUAL(1, signOf(0.25f));
  TEST_ASSERT_EQUAL(7, absOf(-7));
}

void test_deadzone_rescales() {
  TEST_ASSERT_EQUAL(0, applyDeadzone(8, 8));
  TEST_ASSERT_EQUAL(0, applyDeadzone(-8, 8));
  TEST_ASSERT_EQUAL(1, applyDeadzone(9, 8));  // 出死区从 1 开始，不跳变
  TEST_ASSERT_EQUAL(100, applyDeadzone(100, 8));
  TEST_ASSERT_EQUAL(-100, applyDeadzone(-150, 8));  // 先限幅
  TEST_ASSERT_EQUAL(50, applyDeadzone(50, 0));
  TEST_ASSERT_EQUAL(1000, applyDeadzone(1000, 50, 1000));  // 自定义量程
  TEST_ASSERT_EQUAL(0, applyDeadzone(10, 200));            // 死区大于量程也不会除以 0
}

void test_ramp_and_map() {
  TEST_ASSERT_EQUAL(12, rampToward(0, 200, 12));
  TEST_ASSERT_EQUAL(195, rampToward(190, 195, 12));
  TEST_ASSERT_EQUAL(-12, rampToward(0, -200, 12));
  TEST_ASSERT_EQUAL(50, rampToward(50, 50, 12));
  TEST_ASSERT_EQUAL(80, rampToward(3, 80, 0));  // step<=0 直接到位
  TEST_ASSERT_EQUAL(512, mapRange(50, 0, 100, 0, 1024));
  TEST_ASSERT_EQUAL(1024, mapRange(150, 0, 100, 0, 1024));  // 结果限幅
  TEST_ASSERT_EQUAL(0, mapRange(-5, 0, 100, 0, 1024));
  TEST_ASSERT_EQUAL(100, mapRange(0, 0, 1023, 100, 0));  // 反向区间
  TEST_ASSERT_EQUAL(7, mapRange(3, 5, 5, 7, 9));         // 空区间不除以 0
  // 大区间：32 位 long 上 2048 * 1000000 会溢出，这里不会
  TEST_ASSERT_EQUAL(500122L, mapRange(2048, 0, 4095, 0, 1000000L));
  TEST_ASSERT_EQUAL(-2147483647L, mapRange(2147483647L, -2147483647L, 2147483647L, 2147483647L, -2147483647L));
  TEST_ASSERT_EQUAL(0L, mapRange(0, -2147483647L, 2147483647L, 2147483647L, -2147483647L));
  TEST_ASSERT_FLOAT_WITHIN(1e-4f, 0.25f, mapRangef(1.0f, 0.0f, 4.0f, 0.0f, 1.0f));
}

// ---------- timing ----------
void test_every_fixed_cadence() {
  Every tick(100);
  TEST_ASSERT_TRUE(tick.due(1000));  // 第一次立即触发
  TEST_ASSERT_FALSE(tick.due(1050));
  TEST_ASSERT_TRUE(tick.due(1130));  // 晚到 30ms
  TEST_ASSERT_TRUE(tick.due(1200));  // 节拍仍是 1100、1200，不累积漂移
  TEST_ASSERT_FALSE(tick.due(1250));
  TEST_ASSERT_TRUE(tick.due(1900));   // 落后多个周期：只触发一次
  TEST_ASSERT_FALSE(tick.due(1950));  // 从 1900 重新计时
  TEST_ASSERT_TRUE(tick.due(2000));

  Every later(50, false);
  TEST_ASSERT_FALSE(later.due(10));
  TEST_ASSERT_TRUE(later.due(60));
}

void test_every_survives_millis_wrap() {
  Every tick(100);
  uint32_t t = 0xFFFFFFF0u;
  TEST_ASSERT_TRUE(tick.due(t));
  TEST_ASSERT_FALSE(tick.due(t + 50));  // 已回绕
  TEST_ASSERT_TRUE(tick.due(t + 100));
}

void test_lease() {
  Lease l;
  TEST_ASSERT_FALSE(l.active(0));
  l.grant(1000, 500);
  TEST_ASSERT_TRUE(l.active(1000));
  TEST_ASSERT_EQUAL_UINT32(200, l.remaining(1300));
  TEST_ASSERT_FALSE(l.active(1500));
  TEST_ASSERT_EQUAL_UINT32(0, l.remaining(1600));
  // 过期一旦被发现就清掉，millis() 回绕一圈回到原窗口（1100 ≡ 1100 + 2^32）也不会复活
  TEST_ASSERT_FALSE(l.active(1100));
  l.grant(0xFFFFFF00u, 0x200);
  TEST_ASSERT_TRUE(l.active(0x80));  // 跨回绕仍有效
  l.revoke();
  TEST_ASSERT_FALSE(l.active(0x81));
  l.grant(5, 0);
  TEST_ASSERT_FALSE(l.active(5));  // 时长 0 = 不生效
}

void test_debouncer() {
  Debouncer b(20);
  TEST_ASSERT_FALSE(b.update(true, 0));
  TEST_ASSERT_FALSE(b.update(false, 5));  // 抖动
  TEST_ASSERT_FALSE(b.update(true, 10));
  TEST_ASSERT_FALSE(b.update(true, 25));  // 才稳定 15ms
  TEST_ASSERT_TRUE(b.update(true, 30));
  TEST_ASSERT_TRUE(b.rose());
  TEST_ASSERT_FALSE(b.fell());
  TEST_ASSERT_FALSE(b.update(true, 40));
  TEST_ASSERT_FALSE(b.rose());  // rose 只在变化那次为真
  b.update(false, 50);
  TEST_ASSERT_TRUE(b.update(false, 70));
  TEST_ASSERT_TRUE(b.fell());
  TEST_ASSERT_FALSE(b.state());
}

void test_blinker() {
  Blinker slow = Blinker::slow();
  TEST_ASSERT_TRUE(slow.level(0));
  TEST_ASSERT_TRUE(slow.level(499));
  TEST_ASSERT_FALSE(slow.level(500));
  TEST_ASSERT_TRUE(slow.level(1000));
  TEST_ASSERT_TRUE(Blinker::on().level(12345));
  TEST_ASSERT_FALSE(Blinker::off().level(12345));
  Blinker hb = Blinker::heartbeat();  // 亮 灭 亮 灭 灭 ...
  TEST_ASSERT_TRUE(hb.level(0));
  TEST_ASSERT_FALSE(hb.level(100));
  TEST_ASSERT_TRUE(hb.level(200));
  TEST_ASSERT_FALSE(hb.level(300));
  TEST_ASSERT_FALSE(hb.level(900));
  TEST_ASSERT_TRUE(hb.level(1000));
}

// ---------- filter ----------
void test_ema() {
  Ema e(0.5f);
  TEST_ASSERT_FALSE(e.primed());
  TEST_ASSERT_EQUAL_FLOAT(10.0f, e.update(10.0f));  // 第一个样本直接作初值
  TEST_ASSERT_EQUAL_FLOAT(15.0f, e.update(20.0f));
  e.setAlpha(3.0f);  // 限幅到 1
  TEST_ASSERT_EQUAL_FLOAT(4.0f, e.update(4.0f));
  e.reset();
  TEST_ASSERT_EQUAL_FLOAT(-2.0f, e.update(-2.0f));
}

void test_median() {
  MedianFilter<float, 3> m;
  TEST_ASSERT_EQUAL_FLOAT(0.0f, m.value());
  TEST_ASSERT_EQUAL_FLOAT(30.0f, m.update(30.0f));
  m.update(31.0f);
  TEST_ASSERT_EQUAL_FLOAT(31.0f, m.update(400.0f));  // 偶发跳变被滤掉
  TEST_ASSERT_EQUAL_FLOAT(31.0f, m.update(29.0f));
  TEST_ASSERT_EQUAL(3, (int)m.size());
  MedianFilter<int, 5> mi;
  int seq[] = {5, 1, 4, 2, 3};
  for (int v : seq) mi.update(v);
  TEST_ASSERT_EQUAL(3, mi.value());
}

void test_hysteresis() {
  Hysteresis h(30.0f, 45.0f);
  TEST_ASSERT_FALSE(h.update(40.0f));
  TEST_ASSERT_TRUE(h.update(46.0f));
  TEST_ASSERT_TRUE(h.update(35.0f));  // 在区间内保持
  TEST_ASSERT_FALSE(h.update(29.0f));
  Hysteresis swapped(45.0f, 30.0f, true);  // 参数写反也能用
  TEST_ASSERT_TRUE(swapped.update(31.0f));
  TEST_ASSERT_FALSE(swapped.update(29.0f));
}

// ---------- pid ----------
void test_pid_basic_and_limits() {
  Pid p(2.0f, 0.0f, 0.0f, -100.0f, 100.0f);
  TEST_ASSERT_EQUAL_FLOAT(20.0f, p.update(10.0f, 0.0f, 0.01f));
  TEST_ASSERT_EQUAL_FLOAT(100.0f, p.update(1000.0f, 0.0f, 0.01f));  // 输出限幅
  TEST_ASSERT_EQUAL_FLOAT(100.0f, p.update(1000.0f, 0.0f, 0.0f));   // dt<=0 保持上次输出
}

void test_pid_integral_antiwindup() {
  Pid p(0.0f, 10.0f, 0.0f, 0.0f, 50.0f);
  for (int i = 0; i < 1000; i++) p.update(100.0f, 0.0f, 0.1f);  // 长时间饱和
  TEST_ASSERT_EQUAL_FLOAT(50.0f, p.integral());                 // 积分不超过输出上限
  float out = p.update(-100.0f, 0.0f, 0.1f);                    // 反向误差一来立刻退饱和
  TEST_ASSERT_TRUE(out < 50.0f);
  p.reset();
  TEST_ASSERT_EQUAL_FLOAT(0.0f, p.integral());
}

void test_pid_derivative_on_measurement() {
  Pid p(0.0f, 0.0f, 1.0f, -100.0f, 100.0f);
  TEST_ASSERT_EQUAL_FLOAT(0.0f, p.update(0.0f, 5.0f, 0.1f));     // 第一次没有微分
  TEST_ASSERT_EQUAL_FLOAT(0.0f, p.update(50.0f, 5.0f, 0.1f));    // 改设定值不会突跳
  TEST_ASSERT_EQUAL_FLOAT(-10.0f, p.update(50.0f, 6.0f, 0.1f));  // 测量值上升 → 负的微分
}

// ---------- text ----------
struct FakeStream {
  const char* data;
  size_t pos;
  int available() { return data[pos] ? 1 : 0; }
  int read() { return data[pos] ? data[pos++] : -1; }
};

void test_line_reader() {
  LineReader<8> r;
  FakeStream s = {"ab\r\ncd\nxyz", 0};
  TEST_ASSERT_TRUE(r.poll(s));
  TEST_ASSERT_EQUAL_STRING("ab", r.line());
  TEST_ASSERT_TRUE(r.poll(s));  // \r\n 不会多出空行
  TEST_ASSERT_EQUAL_STRING("cd", r.line());
  TEST_ASSERT_FALSE(r.poll(s));  // xyz 还没换行
  TEST_ASSERT_TRUE(r.feed('\n'));
  TEST_ASSERT_EQUAL_STRING("xyz", r.line());
}

void test_line_reader_overflow_drops_whole_line() {
  LineReader<4> r;
  FakeStream s = {"toolong\r\nok\n", 0};
  TEST_ASSERT_TRUE(r.poll(s));  // 超长的整行丢弃，下一行正常
  TEST_ASSERT_EQUAL_STRING("ok", r.line());
  LineReader<4> r2;
  const char* t = "12345\r\n";
  for (const char* c = t; *c; c++) r2.feed(*c);
  TEST_ASSERT_TRUE(r2.overflowed());  // "\r\n" 的第二个换行不覆盖标志
}

void test_parse_ints() {
  int v[4];
  TEST_ASSERT_EQUAL(4, parseInts("0,100,70,1", v, 4));
  TEST_ASSERT_EQUAL(100, v[1]);
  TEST_ASSERT_EQUAL(3, parseInts(" -5 , 6,7 ", v, 4));
  TEST_ASSERT_EQUAL(-5, v[0]);
  TEST_ASSERT_EQUAL(0, parseInts("", v, 4));
  TEST_ASSERT_EQUAL(-1, parseInts("1,,2", v, 4));
  TEST_ASSERT_EQUAL(-1, parseInts("1,2,", v, 4));
  TEST_ASSERT_EQUAL(-1, parseInts("1,x", v, 4));
  TEST_ASSERT_EQUAL(-1, parseInts("1;2", v, 4));
  TEST_ASSERT_EQUAL(-1, parseInts("1,2,3,4,5", v, 4));  // 太多
  TEST_ASSERT_EQUAL(-1, parseInts("99999999999999999999", v, 4));
  TEST_ASSERT_EQUAL(2, parseInts("3 4", v, 4, ' '));
  TEST_ASSERT_EQUAL(-1, parseInts("3  4", v, 4, ' '));  // 分隔符是空格时，连续两个就是空字段
  TEST_ASSERT_EQUAL(-1, parseInts("1,\v2", v, 4));      // 只把空格和制表符当填充
}

// ---------- battery ----------
void test_battery() {
  TEST_ASSERT_FLOAT_WITHIN(0.02f, 8.4f, batteryVolts(2686, 100, 47));  // 100k / 47k 分压
  TEST_ASSERT_EQUAL_FLOAT(0.0f, batteryVolts(1000, 100, 0));
  BatteryLevel l = classifyBattery(7.4f, BatteryLevel::Unknown, 6.8f, 6.4f, 0.2f);
  TEST_ASSERT_EQUAL(BatteryLevel::Ok, l);
  l = classifyBattery(6.3f, l, 6.8f, 6.4f, 0.2f);
  TEST_ASSERT_EQUAL(BatteryLevel::Critical, l);
  l = classifyBattery(6.5f, l, 6.8f, 6.4f, 0.2f);  // 回差内仍为 Critical
  TEST_ASSERT_EQUAL(BatteryLevel::Critical, l);
  l = classifyBattery(6.7f, l, 6.8f, 6.4f, 0.2f);
  TEST_ASSERT_EQUAL(BatteryLevel::Low, l);
  TEST_ASSERT_EQUAL(BatteryLevel::Unknown, classifyBattery(0.0f, l, 6.8f, 6.4f, 0.2f));
  TEST_ASSERT_EQUAL_STRING("critical", batteryLevelName(BatteryLevel::Critical));
  TEST_ASSERT_EQUAL(100, liIonPercent(8.4f, 2));
  TEST_ASSERT_EQUAL(0, liIonPercent(6.4f, 2));
  TEST_ASSERT_EQUAL(50, liIonPercent(3.85f));
  int p = liIonPercent(3.725f);
  TEST_ASSERT_TRUE(p > 20 && p < 30);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_clamp_sign_abs);
  RUN_TEST(test_deadzone_rescales);
  RUN_TEST(test_ramp_and_map);
  RUN_TEST(test_every_fixed_cadence);
  RUN_TEST(test_every_survives_millis_wrap);
  RUN_TEST(test_lease);
  RUN_TEST(test_debouncer);
  RUN_TEST(test_blinker);
  RUN_TEST(test_ema);
  RUN_TEST(test_median);
  RUN_TEST(test_hysteresis);
  RUN_TEST(test_pid_basic_and_limits);
  RUN_TEST(test_pid_integral_antiwindup);
  RUN_TEST(test_pid_derivative_on_measurement);
  RUN_TEST(test_line_reader);
  RUN_TEST(test_line_reader_overflow_drops_whole_line);
  RUN_TEST(test_parse_ints);
  RUN_TEST(test_battery);
  return UNITY_END();
}
