// 纯逻辑：numeric / timing / filter / pid / text / battery / queue / state / events / analog
#include <math.h>
#include <unity.h>

#include <wyvern_analog.h>
#include <wyvern_battery.h>
#include <wyvern_events.h>
#include <wyvern_filter.h>
#include <wyvern_numeric.h>
#include <wyvern_pid.h>
#include <wyvern_queue.h>
#include <wyvern_relay.h>
#include <wyvern_state.h>
#include <wyvern_text.h>
#include <wyvern_timing.h>
#include <wyvern_tone.h>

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

void test_debouncer_reset_takes_level_without_edge() {
  Debouncer b(2000);
  b.reset(true);  // 开机时浮球已经在“有水”位置
  TEST_ASSERT_TRUE(b.state());
  TEST_ASSERT_FALSE(b.rose());
  TEST_ASSERT_FALSE(b.update(true, 0));  // 不会再报一次“变成有水”
  TEST_ASSERT_FALSE(b.update(false, 100));
  TEST_ASSERT_FALSE(b.update(false, 2099));
  TEST_ASSERT_TRUE(b.update(false, 2100));
  TEST_ASSERT_TRUE(b.fell());
  b.update(true, 2200);  // 变化中途复位：候选状态一起清掉
  b.reset(false);
  TEST_ASSERT_FALSE(b.update(false, 5000));
  TEST_ASSERT_FALSE(b.state());
}

void test_uptime_counts_whole_seconds_across_wrap() {
  Uptime up;
  TEST_ASSERT_EQUAL_UINT32(0, up.update(999));
  TEST_ASSERT_EQUAL_UINT32(1, up.update(1000));
  TEST_ASSERT_EQUAL_UINT32(3, up.update(3999));  // 余下的 999 ms 留到下次
  TEST_ASSERT_EQUAL_UINT32(4, up.update(4000));
  TEST_ASSERT_EQUAL_UINT32(4, up.seconds());
  // 从 4 秒走到 millis() 回绕前后，每次间隔不到 49 天都能接上
  uint32_t now = 4000;
  for (int i = 0; i < 4; i++) {
    now += 1500000000UL;  // 约 17 天
    up.update(now);
  }
  TEST_ASSERT_EQUAL_UINT32(6000004UL, up.seconds());  // 回绕后不归零
  TEST_ASSERT_EQUAL_UINT32(1705036704UL, now);        // millis() 已经回绕过一次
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
  p.setOutputLimits(50.0f, -50.0f);                                 // 上下限写反了也按小、大处理
  TEST_ASSERT_EQUAL_FLOAT(50.0f, p.update(1000.0f, 0.0f, 0.01f));
  TEST_ASSERT_EQUAL_FLOAT(-50.0f, p.update(-1000.0f, 0.0f, 0.01f));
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

void test_line_reader_push_reports_too_long_once() {
  LineReader<4> r;
  const char* t = "abc\r\n12345\r\n\nok\n";
  LineResult got[32];
  size_t n = 0;
  for (const char* c = t; *c; c++) {
    LineResult x = r.push(*c);
    if (x != LineResult::None) got[n++] = x;
    if (x == LineResult::Line && n == 1) TEST_ASSERT_EQUAL_STRING("abc", r.line());
  }
  TEST_ASSERT_EQUAL(3, n);  // abc、超长的一行（只报一次）、ok；空行和 "\r\n" 的第二个换行不报
  TEST_ASSERT_TRUE(got[0] == LineResult::Line);
  TEST_ASSERT_TRUE(got[1] == LineResult::TooLong);
  TEST_ASSERT_TRUE(got[2] == LineResult::Line);
  TEST_ASSERT_EQUAL_STRING("ok", r.line());
  TEST_ASSERT_FALSE(r.overflowed());
  TEST_ASSERT_TRUE(r.push('x') == LineResult::None);
  TEST_ASSERT_TRUE(r.push('y') == LineResult::None);
  TEST_ASSERT_TRUE(r.push('z') == LineResult::None);
  TEST_ASSERT_TRUE(r.push('!') == LineResult::None);  // 刚好放不下：到换行才报
  TEST_ASSERT_TRUE(r.push('\n') == LineResult::TooLong);
  TEST_ASSERT_TRUE(r.overflowed());
  TEST_ASSERT_EQUAL_STRING("", r.line());
}

void test_split_words() {
  Word w[3];
  TEST_ASSERT_EQUAL(0, splitWords("", w, 3));
  TEST_ASSERT_EQUAL(0, splitWords(" \t\r\n", w, 3));
  TEST_ASSERT_EQUAL(2, splitWords("  LED\tOn \r", w, 3));
  TEST_ASSERT_EQUAL(3, w[0].n);
  TEST_ASSERT_TRUE(w[0].is("led"));
  TEST_ASSERT_TRUE(w[1].is("on"));
  TEST_ASSERT_FALSE(w[1].is("o"));    // 前缀不算
  TEST_ASSERT_FALSE(w[1].is("one"));  // 更长也不算
  TEST_ASSERT_FALSE(w[0].is("LED"));  // 比较对象要写成小写
  TEST_ASSERT_FALSE(w[0].is("lfd"));
  TEST_ASSERT_EQUAL(4, splitWords("curve 1 2 3 4", w, 3));  // 超过 3 个：返回 4，前 3 个照样填好
  TEST_ASSERT_TRUE(w[0].is("curve"));
  TEST_ASSERT_TRUE(w[2].is("2"));
  TEST_ASSERT_EQUAL(1, splitWords("x", w, 1));
  TEST_ASSERT_EQUAL(2, splitWords("x y", w, 1));
  TEST_ASSERT_EQUAL(1, splitWords("x y", w, 0));  // 0 个也能用来数“有没有词”
  const char* line = "a  bb";
  splitWords(line, w, 3);
  TEST_ASSERT_TRUE(w[1].p == line + 3);  // 指向原串，不复制
  TEST_ASSERT_EQUAL(2, w[1].n);
  Word ch = {"\xC3\x89", 2};  // 非 ASCII 原样比较
  TEST_ASSERT_TRUE(ch.is("\xC3\x89"));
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
  TEST_ASSERT_EQUAL_STRING("ok", batteryLevelName(BatteryLevel::Ok));
  TEST_ASSERT_EQUAL_STRING("low", batteryLevelName(BatteryLevel::Low));
  TEST_ASSERT_EQUAL_STRING("unknown", batteryLevelName(BatteryLevel::Unknown));
  TEST_ASSERT_EQUAL(100, liIonPercent(8.4f, 2));
  TEST_ASSERT_EQUAL(0, liIonPercent(6.4f, 2));
  TEST_ASSERT_EQUAL(50, liIonPercent(3.85f));
  int p = liIonPercent(3.725f);
  TEST_ASSERT_TRUE(p > 20 && p < 30);
}

// ---------- queue ----------
void test_isr_queue_fifo_and_full() {
  IsrQueue<int, 4> q;
  TEST_ASSERT_TRUE(q.empty());
  TEST_ASSERT_EQUAL(4, q.capacity());
  int v = -1;
  TEST_ASSERT_FALSE(q.pop(v));
  TEST_ASSERT_FALSE(q.peek(v));
  TEST_ASSERT_EQUAL(-1, v);  // 空时不改 out
  for (int i = 1; i <= 4; i++) TEST_ASSERT_TRUE(q.push(i));
  TEST_ASSERT_TRUE(q.full());
  TEST_ASSERT_FALSE(q.push(5));  // 满了不覆盖旧数据
  TEST_ASSERT_FALSE(q.push(6));
  TEST_ASSERT_EQUAL(2, q.takeDropped());
  TEST_ASSERT_EQUAL(0, q.takeDropped());  // 只报告上次以来的
  TEST_ASSERT_TRUE(q.peek(v));
  TEST_ASSERT_EQUAL(1, v);
  TEST_ASSERT_EQUAL(4, q.size());
  for (int i = 1; i <= 4; i++) {
    TEST_ASSERT_TRUE(q.pop(v));
    TEST_ASSERT_EQUAL(i, v);
  }
  TEST_ASSERT_TRUE(q.empty());
}

void test_isr_queue_index_wraps() {
  // 8 位下标跑过很多圈（256 不是容量的倍数时也要对）
  IsrQueue<uint16_t, 8> q;
  uint16_t next = 0, expect = 0, v = 0;
  for (int round = 0; round < 1000; round++) {
    uint8_t n = static_cast<uint8_t>(1 + round % 8);
    for (uint8_t i = 0; i < n; i++) TEST_ASSERT_TRUE(q.push(next++));
    TEST_ASSERT_EQUAL(n, q.size());
    while (q.pop(v)) TEST_ASSERT_EQUAL(expect++, v);
  }
  TEST_ASSERT_EQUAL(next, expect);
  TEST_ASSERT_EQUAL(0, q.takeDropped());
}

void test_isr_queue_clear_and_dropped_wrap() {
  IsrQueue<uint8_t, 2> q;
  q.push(1);
  q.push(2);
  for (int i = 0; i < 300; i++) q.push(3);
  TEST_ASSERT_EQUAL(300 % 256, q.takeDropped());
  q.clear();
  TEST_ASSERT_TRUE(q.empty());
  TEST_ASSERT_TRUE(q.push(7));
  uint8_t v = 0;
  TEST_ASSERT_TRUE(q.pop(v));
  TEST_ASSERT_EQUAL(7, v);
}

struct Sample {
  uint32_t t;
  int16_t value;
};

void test_isr_queue_struct_elements() {
  IsrQueue<Sample, 16> q;
  TEST_ASSERT_TRUE(q.push(Sample{100, -5}));
  TEST_ASSERT_TRUE(q.push(Sample{200, 7}));
  Sample s = {0, 0};
  TEST_ASSERT_TRUE(q.pop(s));
  TEST_ASSERT_EQUAL_UINT32(100, s.t);
  TEST_ASSERT_EQUAL(-5, s.value);
}

// ---------- state ----------
enum class Mode : uint8_t { Idle, Run, Stop };

void test_state_machine_entered_and_elapsed() {
  StateMachine<Mode> m(Mode::Idle);
  TEST_ASSERT_TRUE(m.is(Mode::Idle));
  TEST_ASSERT_EQUAL_UINT32(0, m.elapsed(5000));  // 第一次 update 之前不计时
  TEST_ASSERT_TRUE(m.update(1000) == Mode::Idle);
  TEST_ASSERT_TRUE(m.entered());  // 初始状态也算刚进入
  TEST_ASSERT_TRUE(m.entered());  // 同一轮里多次查询一致
  TEST_ASSERT_EQUAL_UINT32(0, m.transitions());
  m.update(1100);
  TEST_ASSERT_FALSE(m.entered());
  TEST_ASSERT_EQUAL_UINT32(100, m.elapsed(1100));

  m.go(Mode::Run, 1200);
  TEST_ASSERT_FALSE(m.entered());  // 新状态从下一轮开始算“刚进入”
  TEST_ASSERT_TRUE(m.is(Mode::Run));
  TEST_ASSERT_TRUE(m.previous() == Mode::Idle);
  TEST_ASSERT_TRUE(m.update(1250) == Mode::Run);
  TEST_ASSERT_TRUE(m.entered());
  TEST_ASSERT_EQUAL_UINT32(50, m.elapsed(1250));
  TEST_ASSERT_FALSE(m.timedOut(1250, 51));
  TEST_ASSERT_TRUE(m.timedOut(1251, 51));
  m.update(1300);
  TEST_ASSERT_FALSE(m.entered());

  m.go(Mode::Run, 1400);  // 同一状态不算切换
  m.update(1400);
  TEST_ASSERT_FALSE(m.entered());
  TEST_ASSERT_EQUAL_UINT32(200, m.elapsed(1400));
  TEST_ASSERT_EQUAL_UINT32(1, m.transitions());

  m.restart(1500);  // 要重新进入用 restart
  m.update(1500);
  TEST_ASSERT_TRUE(m.entered());
  TEST_ASSERT_EQUAL_UINT32(0, m.elapsed(1500));
  TEST_ASSERT_EQUAL_UINT32(2, m.transitions());
}

void test_state_machine_millis_wrap_and_double_go() {
  StateMachine<Mode> m(Mode::Idle);
  m.update(0xFFFFFF00u);
  m.go(Mode::Run, 0xFFFFFFF0u);
  m.go(Mode::Stop, 0xFFFFFFF8u);  // 同一轮里连转两次：previous 是中间那个
  TEST_ASSERT_TRUE(m.previous() == Mode::Run);
  m.update(0x10u);
  TEST_ASSERT_TRUE(m.entered());
  TEST_ASSERT_EQUAL_UINT32(0x18u, m.elapsed(0x10u));  // 跨过 millis() 回绕
}

// ---------- events ----------
struct BusEvent {
  uint8_t topic;
  int32_t value;
};

struct Recorder {
  int calls = 0;
  int32_t sum = 0;
  uint8_t lastTopic = 0;
};

static char callOrder[8];
static uint8_t callCount = 0;

static void recordA(const BusEvent& e, void* ctx) {
  Recorder* r = static_cast<Recorder*>(ctx);
  r->calls++;
  r->sum += e.value;
  r->lastTopic = e.topic;
  if (callCount < sizeof(callOrder)) callOrder[callCount++] = 'A';
}

static void recordB(const BusEvent& e, void* ctx) {
  (void)e;
  static_cast<Recorder*>(ctx)->calls++;
  if (callCount < sizeof(callOrder)) callOrder[callCount++] = 'B';
}

void test_event_bus_subscribe_publish() {
  EventBus<BusEvent, 3, 4> bus;
  Recorder r1, r2, r3;
  callCount = 0;
  TEST_ASSERT_EQUAL(0, bus.publish(BusEvent{1, 5}));  // 没人订阅
  TEST_ASSERT_TRUE(bus.subscribe(recordA, &r1));
  TEST_ASSERT_TRUE(bus.subscribe(recordB, &r2));
  TEST_ASSERT_FALSE(bus.subscribe(recordA, &r1));  // 重复
  TEST_ASSERT_TRUE(bus.subscribe(recordA, &r3));   // 同一函数、不同 context 可以
  TEST_ASSERT_FALSE(bus.subscribe(recordB, &r3));  // 满了
  TEST_ASSERT_FALSE(bus.subscribe(nullptr));
  TEST_ASSERT_EQUAL(3, bus.subscribers());

  TEST_ASSERT_EQUAL(3, bus.publish(BusEvent{7, 10}));
  TEST_ASSERT_EQUAL(1, r1.calls);
  TEST_ASSERT_EQUAL(10, r1.sum);
  TEST_ASSERT_EQUAL(7, r1.lastTopic);
  TEST_ASSERT_EQUAL(1, r2.calls);
  TEST_ASSERT_EQUAL(1, r3.calls);
  TEST_ASSERT_EQUAL_MEMORY("ABA", callOrder, 3);  // 按订阅顺序

  TEST_ASSERT_TRUE(bus.unsubscribe(recordB, &r2));
  TEST_ASSERT_FALSE(bus.unsubscribe(recordB, &r2));
  TEST_ASSERT_FALSE(bus.unsubscribe(nullptr));  // 不会把空位置当成订阅
  TEST_ASSERT_EQUAL(2, bus.subscribers());
  TEST_ASSERT_EQUAL(2, bus.publish(BusEvent{1, 1}));
  TEST_ASSERT_EQUAL(1, r2.calls);
  TEST_ASSERT_TRUE(bus.subscribe(recordB, &r2));  // 空出的位置可以再用
}

void test_event_bus_post_and_dispatch() {
  EventBus<BusEvent, 2, 4> bus;
  Recorder r;
  bus.subscribe(recordA, &r);
  for (int32_t i = 1; i <= 6; i++) bus.post(BusEvent{2, i});  // 队列 4 个，丢 2 个
  TEST_ASSERT_EQUAL(4, bus.pending());
  TEST_ASSERT_EQUAL(2, bus.takeDropped());
  TEST_ASSERT_EQUAL(0, r.calls);  // post 不立即分发
  TEST_ASSERT_EQUAL(4, bus.dispatch());
  TEST_ASSERT_EQUAL(4, r.calls);
  TEST_ASSERT_EQUAL(1 + 2 + 3 + 4, r.sum);
  TEST_ASSERT_EQUAL(0, bus.dispatch());
  TEST_ASSERT_EQUAL(0, bus.pending());
}

static EventBus<BusEvent, 3, 4>* selfBus = nullptr;
static int selfCalls = 0;

static void unsubscribeSelf(const BusEvent& e, void* ctx) {
  (void)e;
  (void)ctx;
  selfCalls++;
  selfBus->unsubscribe(unsubscribeSelf);
}

static void republish(const BusEvent& e, void* ctx) {
  (void)ctx;
  if (e.topic == 1) selfBus->publish(BusEvent{2, e.value + 1});  // 嵌套分发
}

void test_event_bus_reentrancy() {
  EventBus<BusEvent, 3, 4> bus;
  selfBus = &bus;
  selfCalls = 0;
  Recorder r;
  bus.subscribe(unsubscribeSelf);
  bus.subscribe(republish);
  bus.subscribe(recordA, &r);
  bus.publish(BusEvent{1, 10});
  TEST_ASSERT_EQUAL(1, selfCalls);  // 退订自己之后不再被调用
  TEST_ASSERT_EQUAL(2, r.calls);    // 嵌套发布的 {2, 11} 和原来的 {1, 10}
  TEST_ASSERT_EQUAL(21, r.sum);
  TEST_ASSERT_EQUAL(2, bus.subscribers());
  selfBus = nullptr;
}

// ---------- analog ----------
void test_analog_to_millivolts() {
  TEST_ASSERT_EQUAL_UINT32(0, detail::analogToMilliVolts(0, 5000, 10));
  TEST_ASSERT_EQUAL_UINT32(5000, detail::analogToMilliVolts(1023, 5000, 10));
  TEST_ASSERT_EQUAL_UINT32(2502, detail::analogToMilliVolts(512, 5000, 10));      // 2502.44 四舍五入
  TEST_ASSERT_EQUAL_UINT32(1650, detail::analogToMilliVolts(2047, 3300, 12));     // 1649.6
  TEST_ASSERT_EQUAL_UINT32(3300, detail::analogToMilliVolts(9999, 3300, 12));     // 超过满量程按满量程
  TEST_ASSERT_EQUAL_UINT32(65535, detail::analogToMilliVolts(65535, 65535, 16));  // 32 位不溢出
  TEST_ASSERT_EQUAL_UINT32(0, detail::analogToMilliVolts(100, 3300, 0));
  TEST_ASSERT_EQUAL_UINT32(0, detail::analogToMilliVolts(100, 3300, 17));
}

void test_running_stats() {
  RunningStats st;
  TEST_ASSERT_EQUAL_UINT32(0, st.count());
  TEST_ASSERT_EQUAL_FLOAT(0.0f, st.mean());
  TEST_ASSERT_EQUAL_FLOAT(0.0f, st.stddev());
  const float xs[] = {2, 4, 4, 4, 5, 5, 7, 9};
  for (float x : xs) st.add(x);
  st.add(NAN);  // 不计入
  TEST_ASSERT_EQUAL_UINT32(8, st.count());
  TEST_ASSERT_EQUAL_FLOAT(5.0f, st.mean());
  TEST_ASSERT_EQUAL_FLOAT(2.0f, st.lowest());
  TEST_ASSERT_EQUAL_FLOAT(9.0f, st.highest());
  TEST_ASSERT_FLOAT_WITHIN(1e-5f, 32.0f / 7.0f, st.variance());  // 样本方差
  TEST_ASSERT_FLOAT_WITHIN(1e-5f, sqrtf(32.0f / 7.0f), st.stddev());
  st.reset();
  st.add(-3.0f);
  TEST_ASSERT_EQUAL_FLOAT(-3.0f, st.lowest());
  TEST_ASSERT_EQUAL_FLOAT(-3.0f, st.highest());
  TEST_ASSERT_EQUAL_FLOAT(0.0f, st.variance());

  // 大偏移量上的小波动：朴素的 Σx² − n·mean² 在 float 下会算出负数或 0
  RunningStats big;
  for (int i = 0; i < 10000; i++) big.add(100000.0f + static_cast<float>(i % 2));
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.5f, big.stddev());
}

// ---------- interpolate ----------
void test_interpolate() {
  static const CurvePoint curve[] = {{0.0f, 0.0f}, {10.0f, 100.0f}, {20.0f, 150.0f}, {20.0f, 300.0f}, {30.0f, 300.0f}};
  TEST_ASSERT_EQUAL_FLOAT(0.0f, interpolate(curve, -5.0f));  // 左端以外取端点
  TEST_ASSERT_EQUAL_FLOAT(50.0f, interpolate(curve, 5.0f));
  TEST_ASSERT_EQUAL_FLOAT(125.0f, interpolate(curve, 15.0f));
  TEST_ASSERT_EQUAL_FLOAT(150.0f, interpolate(curve, 20.0f));  // 正好在台阶上：取前一点
  TEST_ASSERT_EQUAL_FLOAT(300.0f, interpolate(curve, 20.5f));
  TEST_ASSERT_EQUAL_FLOAT(300.0f, interpolate(curve, 99.0f));  // 右端以外
  TEST_ASSERT_TRUE(isnan(interpolate(curve, NAN)));
  TEST_ASSERT_EQUAL_FLOAT(0.0f, interpolate(curve, 0, 3.0f));        // 空表
  TEST_ASSERT_EQUAL_FLOAT(100.0f, interpolate(curve + 1, 1, 3.0f));  // 只有一点：都取它
  // y 随 x 下降的曲线，比如夏普红外测距：电压越高距离越近
  static const CurvePoint ir[] = {{0.4f, 80.0f}, {1.0f, 25.0f}, {2.0f, 12.0f}, {3.0f, 7.0f}};
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 18.5f, interpolate(ir, 1.5f));
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 52.5f, interpolate(ir, 0.7f));
}

// ---------- SwitchGuard ----------
void test_switch_guard_min_on_off() {
  SwitchGuard g(1000, 5000);
  TEST_ASSERT_TRUE(g.update(true, 100));   // 刚启动可以立刻开
  TEST_ASSERT_TRUE(g.update(false, 500));  // 不满最短开启：继续开
  TEST_ASSERT_EQUAL_UINT32(600, g.waitMs(500));
  TEST_ASSERT_FALSE(g.update(false, 1100));  // 满 1 秒才关
  TEST_ASSERT_FALSE(g.update(true, 6000));   // 才关了 4.9 秒
  TEST_ASSERT_EQUAL_UINT32(100, g.waitMs(6000));
  TEST_ASSERT_TRUE(g.update(true, 6100));
  TEST_ASSERT_EQUAL_UINT32(400, g.stateMs(6500));
  TEST_ASSERT_TRUE(g.update(true, 600000));  // 没有上限：一直开
  TEST_ASSERT_EQUAL_UINT32(0, g.waitMs(600000));
  TEST_ASSERT_EQUAL_UINT32(0, g.trips());
  TEST_ASSERT_FALSE(g.tripped());
}

void test_switch_guard_max_on_and_rest() {
  SwitchGuard g(0, 1000, 8000, 60000);
  TEST_ASSERT_TRUE(g.update(true, 0));
  TEST_ASSERT_TRUE(g.update(true, 7999));
  TEST_ASSERT_FALSE(g.update(true, 8000));  // 开满 8 秒：不管还想不想开都关
  TEST_ASSERT_TRUE(g.tripped());
  TEST_ASSERT_EQUAL_UINT32(1, g.trips());
  TEST_ASSERT_FALSE(g.update(true, 8000 + 59999));  // 休息 1 分钟（比最短关闭长）
  TEST_ASSERT_EQUAL_UINT32(1, g.waitMs(8000 + 59999));
  TEST_ASSERT_TRUE(g.update(true, 8000 + 60000));
  TEST_ASSERT_FALSE(g.tripped());             // 再次打开时清除
  TEST_ASSERT_FALSE(g.update(false, 70000));  // 正常关闭不算触发
  TEST_ASSERT_EQUAL_UINT32(1, g.trips());
  TEST_ASSERT_FALSE(g.update(true, 70999));  // 正常关闭后只等最短关闭
  TEST_ASSERT_TRUE(g.update(true, 71000));

  SwitchGuard shortRest(0, 5000, 1000, 100);  // 休息时间比最短关闭短：按最短关闭
  shortRest.update(true, 0);
  shortRest.update(true, 1000);
  TEST_ASSERT_FALSE(shortRest.update(true, 4999));
  TEST_ASSERT_TRUE(shortRest.update(true, 6000));

  SwitchGuard both(10000, 0, 3000);  // 最长开启比最短开启优先
  both.update(true, 0);
  TEST_ASSERT_FALSE(both.update(false, 3000));
}

void test_switch_guard_force_off_reset_and_wrap() {
  SwitchGuard g(5000, 2000);
  g.update(true, 0);
  g.forceOff(100);  // 不受最短开启限制
  TEST_ASSERT_FALSE(g.isOn());
  TEST_ASSERT_FALSE(g.tripped());
  g.forceOff(1000);                         // 已经关着：不重新计时
  TEST_ASSERT_FALSE(g.update(true, 2099));  // 之后照常遵守最短关闭
  TEST_ASSERT_TRUE(g.update(true, 2100));
  g.reset();
  TEST_ASSERT_FALSE(g.isOn());
  TEST_ASSERT_TRUE(g.update(true, 5));  // 回到刚启动：可以立刻开

  SwitchGuard boot(0, 3000);  // 上电后也要先等的负载：setup() 里先 holdOff
  boot.holdOff(10);
  TEST_ASSERT_FALSE(boot.update(true, 3009));
  TEST_ASSERT_TRUE(boot.update(true, 3010));
  boot.holdOff(4000);  // 开着时：立刻关并重新计
  TEST_ASSERT_FALSE(boot.isOn());
  boot.holdOff(6000);  // 关着时：从 6000 重新计（比如缺水期间每轮调用）
  TEST_ASSERT_FALSE(boot.update(true, 8999));
  TEST_ASSERT_TRUE(boot.update(true, 9000));

  SwitchGuard resting(0, 1000, 500, 60000);  // 正在休息、剩余更长：holdOff 不缩短休息
  resting.update(true, 0);
  resting.update(true, 500);
  TEST_ASSERT_TRUE(resting.tripped());
  resting.holdOff(1000);
  TEST_ASSERT_TRUE(resting.tripped());
  TEST_ASSERT_FALSE(resting.update(true, 60499));
  TEST_ASSERT_TRUE(resting.update(true, 60500));

  // millis() 回绕：跨过 0 的时间差照样算对
  SwitchGuard w(1000, 1000);
  const uint32_t t = 0xFFFFFF00u;
  TEST_ASSERT_TRUE(w.update(true, t));
  TEST_ASSERT_TRUE(w.update(false, t + 500u));
  TEST_ASSERT_FALSE(w.update(false, t + 1000u));
  // 满足最短关闭后锁存：之后时间差再回绕到很小，也不会当成“刚关”
  TEST_ASSERT_FALSE(w.update(false, t + 2000u));
  TEST_ASSERT_TRUE(w.update(true, t + 1001u));

  SwitchGuard tune(0, 0);  // 运行中改参数
  tune.setLimits(0, 0, 500);
  tune.update(true, 0);
  TEST_ASSERT_FALSE(tune.update(true, 500));
  TEST_ASSERT_TRUE(tune.update(true, 501));  // 休息时间为 0：马上可以再开
}

// ---------- TonePlayer ----------
void test_tone_player_sequence_and_timing() {
  static const Note kTune[] = {{1000, 100}, {0, 50}, {2000, 100}};
  TonePlayer p;
  TEST_ASSERT_FALSE(p.update(0));  // 没放过：什么也不变
  p.play(kTune, 3, 0);
  TEST_ASSERT_TRUE(p.update(0));
  TEST_ASSERT_EQUAL_UINT16(1000, p.hz());
  TEST_ASSERT_FALSE(p.update(99));
  TEST_ASSERT_TRUE(p.update(130));  // 第二个音（停顿）从理论时刻 100 开始算
  TEST_ASSERT_EQUAL_UINT16(0, p.hz());
  TEST_ASSERT_TRUE(p.update(150));
  TEST_ASSERT_EQUAL_UINT16(2000, p.hz());
  TEST_ASSERT_TRUE(p.playing());
  TEST_ASSERT_TRUE(p.update(250));
  TEST_ASSERT_EQUAL_UINT16(0, p.hz());
  TEST_ASSERT_FALSE(p.playing());
  TEST_ASSERT_FALSE(p.update(10000));

  p.play(kTune, 3, 1000);  // 很久没调用 update：直接跳到结尾，只报告一次变化
  TEST_ASSERT_TRUE(p.update(5000));
  TEST_ASSERT_EQUAL_UINT16(0, p.hz());
  TEST_ASSERT_FALSE(p.playing());

  const uint32_t t = 0xFFFFFFC0u;  // millis() 回绕
  p.play(kTune, 3, t);
  p.update(t);
  TEST_ASSERT_TRUE(p.update(t + 100u));
  TEST_ASSERT_EQUAL_UINT16(0, p.hz());
}

void test_tone_player_repeat_loop_stop_and_restart() {
  static const Note kBeep[] = {{3000, 10}, {0, 10}};
  TonePlayer p;
  p.play(kBeep, 2, 0, 3);  // 三遍
  uint8_t on = 0;
  for (uint32_t now = 0; now < 100; now++) {
    if (p.update(now) && p.hz() != 0) on++;
  }
  TEST_ASSERT_EQUAL(3, on);
  TEST_ASSERT_FALSE(p.playing());

  p.play(kBeep, 2, 0, 0);  // 一直循环
  p.update(0);
  p.update(3600005u);  // 一小时后还在放，相位不变（每 20 ms 一个周期，前 10 ms 响）
  TEST_ASSERT_EQUAL_UINT16(3000, p.hz());
  TEST_ASSERT_TRUE(p.update(3600015u));
  TEST_ASSERT_EQUAL_UINT16(0, p.hz());
  TEST_ASSERT_TRUE(p.playing());
  p.update(3600021u);
  TEST_ASSERT_EQUAL_UINT16(3000, p.hz());
  p.stop();
  TEST_ASSERT_TRUE(p.update(3600022u));
  TEST_ASSERT_EQUAL_UINT16(0, p.hz());
  TEST_ASSERT_FALSE(p.update(3600023u));

  p.play(kBeep, 1, 0);
  p.update(0);
  p.play(kBeep, 1, 5);  // 同一个音重新开始：也要报告，时长从头算
  TEST_ASSERT_TRUE(p.update(5));
  TEST_ASSERT_FALSE(p.update(14));
  TEST_ASSERT_TRUE(p.update(15));

  static const Note kZero[] = {{500, 0}, {600, 0}, {700, 20}};
  p.play(kZero, 3, 0);  // 时长为 0 的音跳过
  p.update(0);
  TEST_ASSERT_EQUAL_UINT16(700, p.hz());
  p.play(kZero, 2, 0, 0);  // 全是 0 时长：不放，也不会死循环
  TEST_ASSERT_FALSE(p.playing());
  p.play(nullptr, 3, 0);
  TEST_ASSERT_FALSE(p.playing());
  p.update(0);
  TEST_ASSERT_EQUAL_UINT16(0, p.hz());
}

void test_backoff_doubles_until_max_and_resets() {
  Backoff b(1000, 5000);
  TEST_ASSERT_TRUE(b.due(0));
  b.fail(0);
  TEST_ASSERT_FALSE(b.due(999));
  TEST_ASSERT_TRUE(b.due(1000));
  b.fail(1000);  // 等 2000
  TEST_ASSERT_FALSE(b.due(2999));
  TEST_ASSERT_TRUE(b.due(3000));
  b.fail(3000);  // 4000
  TEST_ASSERT_EQUAL_UINT32(4000, b.waitMs());
  b.fail(7000);  // 5000（封顶）
  TEST_ASSERT_EQUAL_UINT32(5000, b.waitMs());
  TEST_ASSERT_EQUAL_UINT32(5000, b.nextDelayMs());
  TEST_ASSERT_FALSE(b.due(11999));
  TEST_ASSERT_TRUE(b.due(12000));
  b.reset();
  TEST_ASSERT_TRUE(b.due(12001));
  TEST_ASSERT_EQUAL_UINT32(1000, b.nextDelayMs());
}

void test_backoff_survives_millis_wraparound() {
  Backoff b(1000, 8000);
  const uint32_t nearWrap = 0xFFFFFF00u;
  b.fail(nearWrap);
  TEST_ASSERT_FALSE(b.due(nearWrap + 500));
  TEST_ASSERT_TRUE(b.due(nearWrap + 1000));  // 已回绕到小数值
  // 失败后很久才再检查（比如 WiFi 断了一个月，期间不尝试 MQTT）：仍然立即可以重试
  Backoff c(1000, 8000);
  c.fail(5000);
  const uint32_t month = 30UL * 24UL * 3600UL * 1000UL;  // 超过 2^31 毫秒
  TEST_ASSERT_TRUE(c.due(5000 + month));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_clamp_sign_abs);
  RUN_TEST(test_deadzone_rescales);
  RUN_TEST(test_ramp_and_map);
  RUN_TEST(test_interpolate);
  RUN_TEST(test_every_fixed_cadence);
  RUN_TEST(test_every_survives_millis_wrap);
  RUN_TEST(test_lease);
  RUN_TEST(test_debouncer);
  RUN_TEST(test_debouncer_reset_takes_level_without_edge);
  RUN_TEST(test_uptime_counts_whole_seconds_across_wrap);
  RUN_TEST(test_blinker);
  RUN_TEST(test_tone_player_sequence_and_timing);
  RUN_TEST(test_tone_player_repeat_loop_stop_and_restart);
  RUN_TEST(test_ema);
  RUN_TEST(test_median);
  RUN_TEST(test_hysteresis);
  RUN_TEST(test_switch_guard_min_on_off);
  RUN_TEST(test_switch_guard_max_on_and_rest);
  RUN_TEST(test_switch_guard_force_off_reset_and_wrap);
  RUN_TEST(test_pid_basic_and_limits);
  RUN_TEST(test_pid_integral_antiwindup);
  RUN_TEST(test_pid_derivative_on_measurement);
  RUN_TEST(test_line_reader);
  RUN_TEST(test_line_reader_overflow_drops_whole_line);
  RUN_TEST(test_line_reader_push_reports_too_long_once);
  RUN_TEST(test_split_words);
  RUN_TEST(test_parse_ints);
  RUN_TEST(test_running_stats);
  RUN_TEST(test_battery);
  RUN_TEST(test_analog_to_millivolts);
  RUN_TEST(test_isr_queue_fifo_and_full);
  RUN_TEST(test_isr_queue_index_wraps);
  RUN_TEST(test_isr_queue_clear_and_dropped_wrap);
  RUN_TEST(test_isr_queue_struct_elements);
  RUN_TEST(test_state_machine_entered_and_elapsed);
  RUN_TEST(test_state_machine_millis_wrap_and_double_go);
  RUN_TEST(test_event_bus_subscribe_publish);
  RUN_TEST(test_event_bus_post_and_dispatch);
  RUN_TEST(test_event_bus_reentrancy);
  RUN_TEST(test_backoff_doubles_until_max_and_resets);
  RUN_TEST(test_backoff_survives_millis_wraparound);
  return UNITY_END();
}
