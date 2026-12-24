// 纯逻辑：按键、矩阵键盘、正交解码、步进规划、热敏电阻、日志、命令行、可调参数表、定时任务
#include <math.h>
#include <string.h>
#include <unity.h>

#include <string>
#include <wyvern_button.h>
#include <wyvern_cli.h>
#include <wyvern_config.h>
#include <wyvern_crc.h>
#include <wyvern_keypad.h>
#include <wyvern_log.h>
#include <wyvern_quadrature.h>
#include <wyvern_scheduler.h>
#include <wyvern_settings.h>
#include <wyvern_stepper.h>
#include <wyvern_thermistor.h>

using namespace wyvern;

void setUp() {}
void tearDown() {}

// ---------- 按键 ----------
// 从 t 开始保持 down 共 ms 毫秒，每 1ms 调一次 update，收集出现过的事件
struct Recorder {
  ButtonLogic& b;
  uint32_t t;
  int counts[7];
  explicit Recorder(ButtonLogic& btn) : b(btn), t(1000), counts() {}
  void hold(bool down, uint32_t ms) {
    for (uint32_t i = 0; i < ms; i++, t++) counts[b.update(down, t)]++;
  }
  int n(ButtonLogic::Event e) const { return counts[e]; }
};

void test_button_click_without_double_click() {
  ButtonLogic b(20, 0, 800);
  Recorder r(b);
  r.hold(false, 50);
  r.hold(true, 100);
  r.hold(false, 100);
  TEST_ASSERT_EQUAL(1, r.n(ButtonLogic::Pressed));
  TEST_ASSERT_EQUAL(1, r.n(ButtonLogic::Click));
  TEST_ASSERT_EQUAL(0, r.n(ButtonLogic::Released));  // 不识别双击时，Click 代替 Released
  TEST_ASSERT_EQUAL(0, r.n(ButtonLogic::LongPress));
}

void test_button_bounce_is_filtered() {
  ButtonLogic b(20, 0, 800);
  Recorder r(b);
  for (int i = 0; i < 5; i++) {  // 5ms 一跳的抖动，达不到 20ms 稳定
    r.hold(true, 5);
    r.hold(false, 5);
  }
  TEST_ASSERT_EQUAL(0, r.n(ButtonLogic::Pressed));
  TEST_ASSERT_EQUAL(0, r.n(ButtonLogic::Click));
}

void test_button_double_click_and_delayed_single() {
  ButtonLogic b(10, 300, 800);
  Recorder r(b);
  r.hold(true, 60);
  r.hold(false, 100);
  r.hold(true, 60);
  r.hold(false, 400);
  TEST_ASSERT_EQUAL(1, r.n(ButtonLogic::DoubleClick));
  TEST_ASSERT_EQUAL(0, r.n(ButtonLogic::Click));

  ButtonLogic b2(10, 300, 800);
  Recorder r2(b2);
  r2.hold(true, 60);
  r2.hold(false, 250);
  TEST_ASSERT_EQUAL(0, r2.n(ButtonLogic::Click));  // 还在双击窗口里
  r2.hold(false, 100);
  TEST_ASSERT_EQUAL(1, r2.n(ButtonLogic::Click));
  TEST_ASSERT_EQUAL(1, r2.n(ButtonLogic::Released));
}

void test_button_reset_ignores_key_held_at_boot() {
  ButtonLogic b(20, 0, 800, 100);
  b.reset(true, 1000);  // 开机时已经按着
  Recorder r(b);
  TEST_ASSERT_TRUE(b.pressed());
  r.hold(true, 2000);                        // 按满长按门槛也不报
  TEST_ASSERT_EQUAL(2000u, b.heldMs(3000));  // 从复位时刻算起
  r.hold(false, 100);                        // 松开不算单击
  TEST_ASSERT_EQUAL(0, r.n(ButtonLogic::Pressed));
  TEST_ASSERT_EQUAL(0, r.n(ButtonLogic::LongPress));
  TEST_ASSERT_EQUAL(0, r.n(ButtonLogic::Repeat));
  TEST_ASSERT_EQUAL(0, r.n(ButtonLogic::Click));
  TEST_ASSERT_EQUAL(1, r.n(ButtonLogic::Released));
  r.hold(true, 100);  // 之后的按键照常识别
  r.hold(false, 100);
  TEST_ASSERT_EQUAL(1, r.n(ButtonLogic::Click));

  ButtonLogic d(10, 300, 800);  // 复位清掉还没报的单击
  Recorder r2(d);
  r2.hold(true, 50);
  r2.hold(false, 50);
  d.reset(false, r2.t);
  r2.hold(false, 400);
  TEST_ASSERT_EQUAL(0, r2.n(ButtonLogic::Click));
}

void test_button_long_press_and_repeat() {
  ButtonLogic b(10, 300, 500, 100);
  Recorder r(b);
  r.hold(true, 1000);  // 10ms 消抖 + 500ms 长按，之后每 100ms 连发
  TEST_ASSERT_EQUAL(1, r.n(ButtonLogic::LongPress));
  TEST_ASSERT_EQUAL(4, r.n(ButtonLogic::Repeat));
  TEST_ASSERT_TRUE(b.pressed());
  TEST_ASSERT_TRUE(b.heldMs(r.t) >= 980);
  r.hold(false, 500);
  TEST_ASSERT_EQUAL(1, r.n(ButtonLogic::Released));
  TEST_ASSERT_EQUAL(0, r.n(ButtonLogic::Click));  // 长按松开不算单击
  TEST_ASSERT_EQUAL(0u, b.heldMs(r.t));
}

// ---------- 正交解码 ----------
void test_quadrature_directions_and_errors() {
  QuadratureDecoder d;
  d.reset(false, false);
  // 顺时针（A 超前）：00 → 10 → 11 → 01 → 00
  const bool cw[4][2] = {{true, false}, {true, true}, {false, true}, {false, false}};
  int sum = 0;
  for (int turn = 0; turn < 3; turn++)
    for (int i = 0; i < 4; i++) sum += d.update(cw[i][0], cw[i][1]);
  TEST_ASSERT_EQUAL(12, sum);
  // 逆时针：从 00 出发按 01 → 11 → 10 → 00
  d.reset(false, false);
  int back = 0;
  const bool ccw[4][2] = {{false, true}, {true, true}, {true, false}, {false, false}};
  for (int i = 0; i < 4; i++) back += d.update(ccw[i][0], ccw[i][1]);
  TEST_ASSERT_EQUAL(-4, back);
  TEST_ASSERT_EQUAL(0, d.update(false, false));  // 没变化
  TEST_ASSERT_EQUAL(0, d.update(true, true));    // 两相同时跳：非法，不计数
  TEST_ASSERT_TRUE(d.errors() >= 1);
  TEST_ASSERT_EQUAL(2, countToDetents(9, 4));
  TEST_ASSERT_EQUAL(-2, countToDetents(-9, 4));
  TEST_ASSERT_EQUAL(-9, countToDetents(-9, 1));
}

// ---------- 步进规划 ----------
// 模拟 loop()：每 50µs 调一次 poll，直到停下或超时；记录最高速度和最后一步的速度
struct Run {
  long steps = 0;
  float peak = 0;
  uint32_t t = 0;
  bool overshoot = false;
};

Run runPlanner(StepPlanner& p, uint32_t& t, uint32_t limitUs) {
  Run r;
  long target = p.target();
  int8_t firstDir = 0;
  for (uint32_t end = t + limitUs; t != end && p.running(); t += 50) {
    int8_t d = p.poll(t);
    if (d == 0) continue;
    if (firstDir == 0) firstDir = d;
    r.steps++;
    float v = fabsf(p.speed());
    if (v > r.peak) r.peak = v;
    if ((target - p.position()) * firstDir < 0) r.overshoot = true;
  }
  r.t = t;
  return r;
}

void test_stepper_trapezoid_reaches_target() {
  StepPlanner p;
  p.setMaxSpeed(1000);
  p.setAcceleration(2000);
  p.moveTo(2000);
  uint32_t t = 0;
  Run r = runPlanner(p, t, 10000000);
  TEST_ASSERT_FALSE(p.running());
  TEST_ASSERT_EQUAL(2000, p.position());
  TEST_ASSERT_EQUAL(2000, r.steps);
  TEST_ASSERT_FALSE(r.overshoot);
  TEST_ASSERT_TRUE(r.peak <= 1000.0f);
  TEST_ASSERT_TRUE(r.peak > 990.0f);  // 距离够长，能加到最高速度
  // 理论用时：加速 0.5s + 匀速 1.5s + 减速 0.5s = 2.5s，离散化后允许 5% 误差
  TEST_ASSERT_UINT32_WITHIN(125000, 2500000, t);
}

void test_stepper_short_move_is_triangle_and_symmetric() {
  StepPlanner p;
  p.setMaxSpeed(5000);
  p.setAcceleration(1000);
  p.moveTo(-10);
  uint32_t t = 0;
  Run r = runPlanner(p, t, 10000000);
  TEST_ASSERT_EQUAL(-10, p.position());
  TEST_ASSERT_FALSE(r.overshoot);
  TEST_ASSERT_TRUE(r.peak < 5000.0f);  // 太短，加不到最高速度
  TEST_ASSERT_EQUAL_FLOAT(0.0f, p.speed());
}

void test_stepper_constant_speed_and_stop() {
  StepPlanner p;
  p.setMaxSpeed(500);
  p.setAcceleration(0);
  p.moveTo(100);
  uint32_t t = 0;
  TEST_ASSERT_EQUAL(1, p.poll(t));
  TEST_ASSERT_EQUAL_FLOAT(500.0f, p.speed());
  Run r = runPlanner(p, t, 10000000);
  TEST_ASSERT_EQUAL(100, p.position());
  TEST_ASSERT_UINT32_WITHIN(5000, 198000, r.t);  // 99 个间隔 × 2ms

  StepPlanner q;
  q.setMaxSpeed(1000);
  q.setAcceleration(1000);
  q.moveTo(100000);
  uint32_t t2 = 0;
  for (; t2 < 1000000; t2 += 50) q.poll(t2);  // 加速 1 秒，已到最高速度
  long at = q.position();
  q.stop();
  long expected = at + 500;  // 刹车距离 v²/2a = 1000²/2000
  TEST_ASSERT_EQUAL(expected, q.target());
  runPlanner(q, t2, 10000000);
  TEST_ASSERT_EQUAL(expected, q.position());
}

// 极端参数下不做超范围的 float→整数转换（clang 的 UBSan 会报）
void test_stepper_extreme_parameters_stay_defined() {
  StepPlanner p;
  p.setMaxSpeed(1e-9f);  // 取下限 0.001 步/秒：步距 10^9 微秒仍放得进 32 位
  p.setAcceleration(0);
  p.moveTo(3);
  TEST_ASSERT_EQUAL(1, p.poll(0));
  TEST_ASSERT_EQUAL_FLOAT(0.001f, p.speed());
  TEST_ASSERT_EQUAL(0, p.poll(900000000u));
  TEST_ASSERT_EQUAL(1, p.poll(1000000000u));

  StepPlanner q;
  q.setMaxSpeed(1e12f);  // 取上限 10^6 步/秒
  q.setAcceleration(0);
  q.moveTo(10);
  q.poll(0);
  TEST_ASSERT_EQUAL_FLOAT(1e6f, q.speed());
  q.setAcceleration(1e-6f);  // 刹车距离 10^12 / (2 × 10^-6)，超出 long：取上限
  q.stop();
  TEST_ASSERT_EQUAL(1000000000L, q.target() - q.position());
}

void test_stepper_reverses_after_stopping() {
  StepPlanner p;
  p.setMaxSpeed(1000);
  p.setAcceleration(4000);
  p.moveTo(1000);
  uint32_t t = 0;
  for (; t < 300000; t += 50) p.poll(t);  // 往正方向跑了一段
  TEST_ASSERT_TRUE(p.speed() > 0.0f);
  p.moveTo(0);  // 目标改到身后：先减速停下，再反向
  long peak = p.position();
  for (uint32_t end = t + 10000000; t != end && p.running(); t += 50) {
    p.poll(t);
    if (p.position() > peak) peak = p.position();
  }
  TEST_ASSERT_EQUAL(0, p.position());
  TEST_ASSERT_TRUE(peak > 0);
  p.setPosition(42);
  TEST_ASSERT_EQUAL(42, p.position());
  TEST_ASSERT_FALSE(p.running());
}

void test_stepper_lowered_max_speed_decelerates() {
  StepPlanner p;
  p.setMaxSpeed(2000);
  p.setAcceleration(1000);
  p.moveTo(100000);
  uint32_t t = 0;
  for (; t < 2000000; t += 50) p.poll(t);  // 2 秒加到 2000 步/秒
  TEST_ASSERT_FLOAT_WITHIN(20.0f, 2000.0f, p.speed());
  p.setMaxSpeed(500);  // 中途调低：按加速度降下来，不是一下跳到 500
  for (uint32_t end = t + 100000; t < end; t += 50) p.poll(t);
  TEST_ASSERT_FLOAT_WITHIN(30.0f, 1900.0f, p.speed());
  for (uint32_t end = t + 2000000; t < end; t += 50) p.poll(t);
  TEST_ASSERT_FLOAT_WITHIN(1.0f, 500.0f, p.speed());

  StepPlanner idle;
  idle.moveTo(5);
  idle.stop();  // 还没动：目标收回到当前位置
  TEST_ASSERT_EQUAL(0, idle.target());
  TEST_ASSERT_FALSE(idle.running());
}

// ---------- 热敏电阻 ----------
void test_thermistor() {
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 10000.0f, ntcResistance(2000, 4000, 10000.0f));
  TEST_ASSERT_FLOAT_WITHIN(1.0f, 30000.0f, ntcResistance(3000, 4000, 10000.0f));
  TEST_ASSERT_FLOAT_WITHIN(1.0f, 3333.3f, ntcResistance(3000, 4000, 10000.0f, false));
  TEST_ASSERT_TRUE(isnan(ntcResistance(0, 4095, 10000.0f)));
  TEST_ASSERT_TRUE(isnan(ntcResistance(4095, 4095, 10000.0f)));
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 25.0f, ntcCelsiusBeta(10000.0f, 10000.0f, 3950.0f));
  // 按 B 值公式，10k B3950 在 0°C 为 33621Ω、100°C 为 698Ω（与规格书分度表相差 1°C 以内）
  TEST_ASSERT_FLOAT_WITHIN(0.05f, 0.0f, ntcCelsiusBeta(33620.6f, 10000.0f, 3950.0f));
  TEST_ASSERT_FLOAT_WITHIN(0.05f, 100.0f, ntcCelsiusBeta(697.5f, 10000.0f, 3950.0f));
  TEST_ASSERT_TRUE(isnan(ntcCelsiusBeta(NAN, 10000.0f, 3950.0f)));
  // 常见 10k NTC 的 Steinhart–Hart 系数
  TEST_ASSERT_FLOAT_WITHIN(0.5f, 25.0f,
                           ntcCelsiusSteinhart(10000.0f, 1.009249522e-3f, 2.378405444e-4f, 2.019202697e-7f));
}

// ---------- 日志 ----------
struct Capture {
  std::string text;
  void print(const char* s) { text += s; }
};

uint32_t fakeClock() { return 12345; }

void test_logger_levels_and_format() {
  Capture out;
  Logger<Capture> log(out, LogLevel::Info, fakeClock);
  log.info("wifi", "ip %d.%d", 192, 168);
  log.debug("pid", "hidden %d", 1);
  TEST_ASSERT_EQUAL_STRING("[   12.345] I wifi: ip 192.168\r\n", out.text.c_str());
  log.setLevel(LogLevel::Debug);
  out.text.clear();
  log.debug("pid", "x");
  TEST_ASSERT_EQUAL_STRING("[   12.345] D pid: x\r\n", out.text.c_str());
  log.setLevel(LogLevel::Off);
  out.text.clear();
  log.error("e", "nothing");
  TEST_ASSERT_EQUAL_STRING("", out.text.c_str());
}

void test_logger_truncates_long_lines() {
  Capture out;
  Logger<Capture, 32> log(out);
  log.warn("t", "%s", "0123456789012345678901234567890123456789");
  TEST_ASSERT_EQUAL(31u + 2u, out.text.size());  // 31 个字符 + "\r\n"
  TEST_ASSERT_EQUAL(0, out.text.compare(0, 6, "W t: 0"));
}

void test_rate_limiter() {
  RateLimiter rl(1000);
  TEST_ASSERT_TRUE(rl.allow(5000));
  TEST_ASSERT_FALSE(rl.allow(5100));
  TEST_ASSERT_FALSE(rl.allow(5900));
  TEST_ASSERT_TRUE(rl.allow(6000));
  TEST_ASSERT_EQUAL(2, rl.suppressed());
  TEST_ASSERT_TRUE(rl.allow(7000));
  TEST_ASSERT_EQUAL(0, rl.suppressed());
}

// ---------- 命令行 ----------
int gArgc = 0;
char gArgs[3][16];
void cmdSet(int argc, char** argv) {
  gArgc = argc;
  for (int i = 0; i < argc && i < 3; i++) {
    strncpy(gArgs[i], argv[i], sizeof(gArgs[i]) - 1);
    gArgs[i][sizeof(gArgs[i]) - 1] = '\0';
  }
}

void test_cli_dispatch() {
  const Command table[] = {{"set", "set <k> <v>", cmdSet}, {"get", nullptr, cmdSet}};
  CommandLine cli(table, 2);
  char l1[] = "  set  speed\t80 ";
  TEST_ASSERT_EQUAL(CommandLine::Ok, cli.dispatch(l1));
  TEST_ASSERT_EQUAL(3, gArgc);
  TEST_ASSERT_EQUAL_STRING("set", gArgs[0]);
  TEST_ASSERT_EQUAL_STRING("speed", gArgs[1]);
  TEST_ASSERT_EQUAL_STRING("80", gArgs[2]);
  char l2[] = "   ";
  TEST_ASSERT_EQUAL(CommandLine::Empty, cli.dispatch(l2));
  char l3[] = "SET x";
  TEST_ASSERT_EQUAL(CommandLine::Unknown, cli.dispatch(l3));
  char l4[] = "set 1 2 3 4 5 6 7 8";
  TEST_ASSERT_EQUAL(CommandLine::TooManyArgs, cli.dispatch(l4));
  Capture out;
  cli.printHelp(out);
  TEST_ASSERT_EQUAL_STRING("set <k> <v>\r\nget\r\n", out.text.c_str());
}

void test_cli_parse_args() {
  long v = 0;
  TEST_ASSERT_TRUE(parseLongArg("-42", -100, 100, &v));
  TEST_ASSERT_EQUAL(-42, v);
  TEST_ASSERT_FALSE(parseLongArg("101", -100, 100, &v));
  TEST_ASSERT_FALSE(parseLongArg("12x", -100, 100, &v));
  TEST_ASSERT_FALSE(parseLongArg(" 5", -100, 100, &v));
  TEST_ASSERT_FALSE(parseLongArg("", -100, 100, &v));
  TEST_ASSERT_FALSE(parseLongArg("99999999999999999999", -100, 100, &v));
  float f = 0;
  TEST_ASSERT_TRUE(parseFloatArg("1.5", 0, 2, &f));
  TEST_ASSERT_EQUAL_FLOAT(1.5f, f);
  TEST_ASSERT_FALSE(parseFloatArg("2.5", 0, 2, &f));
  TEST_ASSERT_FALSE(parseFloatArg("nan", 0, 2, &f));
  TEST_ASSERT_FALSE(parseFloatArg("1.0.0", 0, 2, &f));
  // 各平台 strtol / strtod 宽松程度不同，这些一律不接受
  TEST_ASSERT_FALSE(parseLongArg("\n5", -100, 100, &v));
  TEST_ASSERT_FALSE(parseLongArg("+", -100, 100, &v));
  TEST_ASSERT_FALSE(parseFloatArg("0x1", -100, 100, &f));
  TEST_ASSERT_FALSE(parseFloatArg("inf", -INFINITY, INFINITY, &f));
  TEST_ASSERT_FALSE(parseFloatArg("1e999", -INFINITY, INFINITY, &f));
  TEST_ASSERT_FALSE(parseFloatArg("1e", 0, 2000, &f));
  TEST_ASSERT_TRUE(parseFloatArg("1e3", 0, 2000, &f));
  TEST_ASSERT_EQUAL_FLOAT(1000.0f, f);
  TEST_ASSERT_TRUE(parseFloatArg(".5", 0, 1, &f));
  TEST_ASSERT_TRUE(parseFloatArg("-2.", -3, 0, &f));
  TEST_ASSERT_EQUAL_FLOAT(-2.0f, f);
}

// ---------- 定时任务 ----------
int gA = 0, gB = 0;
void taskA() { gA++; }
void taskB() { gB++; }

void test_scheduler() {
  gA = gB = 0;
  Scheduler<2> s;
  int8_t a = s.every(100, taskA);
  int8_t b = s.every(250, taskB, false);
  TEST_ASSERT_EQUAL(-1, s.every(10, taskA));  // 满了
  for (uint32_t t = 1000; t <= 2000; t += 10) s.run(t);
  TEST_ASSERT_EQUAL(11, gA);  // 立即一次 + 每 100ms 一次
  TEST_ASSERT_EQUAL(4, gB);   // 不立即执行：1250、1500、1750、2000
  TEST_ASSERT_EQUAL(0u, s.maxLateMs());
  s.setEnabled(a, false);
  s.run(5000);  // 落后很多：B 只执行一次，不连发
  TEST_ASSERT_EQUAL(11, gA);
  TEST_ASSERT_EQUAL(5, gB);
  TEST_ASSERT_TRUE(s.maxLateMs() >= 2700u);
  s.setEnabled(a, true);
  s.run(5001);
  TEST_ASSERT_EQUAL(12, gA);
  s.remove(b);
  TEST_ASSERT_FALSE(s.enabled(b));
  TEST_ASSERT_EQUAL(1, s.every(10, taskB));  // 空出来的位可以再用
}

// ---------- 设置记录 ----------
void test_crc32_known_values() {
  TEST_ASSERT_EQUAL_HEX32(0xCBF43926u, crc32("123456789", 9));  // CRC-32/IEEE 的标准校验值
  TEST_ASSERT_EQUAL_HEX32(0x00000000u, crc32("", 0));
  uint32_t part = crc32("1234", 4);
  TEST_ASSERT_EQUAL_HEX32(0xCBF43926u, crc32("56789", 5, part));  // 分段计算结果相同
}

void test_crc8_crc16_known_values() {
  // 各算法对 "123456789" 的标准校验值（reveng CRC 目录）
  TEST_ASSERT_EQUAL_HEX8(0xF4, crc8Smbus("123456789", 9));
  TEST_ASSERT_EQUAL_HEX8(0xA1, crc8Maxim("123456789", 9));
  TEST_ASSERT_EQUAL_HEX8(0xF7, crc8Sensirion("123456789", 9));
  TEST_ASSERT_EQUAL_HEX16(0x4B37, crc16Modbus("123456789", 9));
  TEST_ASSERT_EQUAL_HEX16(0x29B1, crc16Ccitt("123456789", 9));
  TEST_ASSERT_EQUAL_HEX16(0x31C3, crc16Xmodem("123456789", 9));
  // 数据手册里的例子
  const uint8_t sht[] = {0xBE, 0xEF};  // Sensirion SHT3x 数据手册：0xBEEF → 0x92
  TEST_ASSERT_EQUAL_HEX8(0x92, crc8Sensirion(sht, 2));
  const uint8_t rom[] = {0x02, 0x1C, 0xB8, 0x01, 0x00, 0x00, 0x00};  // Maxim 应用笔记 27 的 ROM 编码，CRC 0xA2
  TEST_ASSERT_EQUAL_HEX8(0xA2, crc8Maxim(rom, sizeof(rom)));
  const uint8_t frame[] = {0x01, 0x03, 0x00, 0x00, 0x00, 0x0A};  // Modbus RTU 读保持寄存器，帧尾 C5 CD
  TEST_ASSERT_EQUAL_HEX16(0xCDC5, crc16Modbus(frame, sizeof(frame)));
  // 分段计算和一次算完相同；空数据返回初值
  TEST_ASSERT_EQUAL_HEX16(0x4B37, crc16Modbus("56789", 5, crc16Modbus("1234", 4)));
  TEST_ASSERT_EQUAL_HEX8(0xF7, crc8Sensirion("6789", 4, crc8Sensirion("12345", 5)));
  TEST_ASSERT_EQUAL_HEX16(0xFFFF, crc16Ccitt("", 0));
}

void test_settings_codec() {
  struct P {
    int32_t a;
    uint8_t b;
  };
  P in = {-123456, 7}, out = {0, 0};
  uint8_t rec[settingsRecordSize(sizeof(P))];
  TEST_ASSERT_EQUAL(sizeof(rec), encodeSettings(3, &in, sizeof(P), rec));
  TEST_ASSERT_EQUAL_MEMORY("WYVS", rec, 4);
  TEST_ASSERT_EQUAL((int)SettingsStatus::Ok, (int)decodeSettings(rec, sizeof(rec), 3, &out, sizeof(P)));
  TEST_ASSERT_EQUAL(-123456, out.a);
  TEST_ASSERT_EQUAL(7, out.b);

  TEST_ASSERT_EQUAL((int)SettingsStatus::BadVersion, (int)decodeSettings(rec, sizeof(rec), 4, &out, sizeof(P)));
  TEST_ASSERT_EQUAL((int)SettingsStatus::BadSize, (int)decodeSettings(rec, sizeof(rec), 3, &out, sizeof(P) - 1));
  TEST_ASSERT_EQUAL((int)SettingsStatus::BadSize, (int)decodeSettings(rec, 5, 3, &out, sizeof(P)));
  rec[sizeof(rec) - 1] ^= 0x80;
  out.a = 99;
  TEST_ASSERT_EQUAL((int)SettingsStatus::BadCrc, (int)decodeSettings(rec, sizeof(rec), 3, &out, sizeof(P)));
  TEST_ASSERT_EQUAL(99, out.a);  // 校验不过时不改动输出
  memset(rec, 0xFF, sizeof(rec));
  TEST_ASSERT_EQUAL((int)SettingsStatus::Empty, (int)decodeSettings(rec, sizeof(rec), 3, &out, sizeof(P)));
  memset(rec, 0x00, sizeof(rec));
  TEST_ASSERT_EQUAL((int)SettingsStatus::Empty, (int)decodeSettings(rec, sizeof(rec), 3, &out, sizeof(P)));
  rec[0] = 'X';
  TEST_ASSERT_EQUAL((int)SettingsStatus::BadMagic, (int)decodeSettings(rec, sizeof(rec), 3, &out, sizeof(P)));
  TEST_ASSERT_EQUAL_STRING("bad-crc", settingsStatusName(SettingsStatus::BadCrc));
  TEST_ASSERT_EQUAL_STRING("ok", settingsStatusName(SettingsStatus::Ok));
  TEST_ASSERT_EQUAL_STRING("empty", settingsStatusName(SettingsStatus::Empty));
  TEST_ASSERT_EQUAL_STRING("bad-magic", settingsStatusName(SettingsStatus::BadMagic));
  TEST_ASSERT_EQUAL_STRING("bad-version", settingsStatusName(SettingsStatus::BadVersion));
  TEST_ASSERT_EQUAL_STRING("bad-size", settingsStatusName(SettingsStatus::BadSize));
  TEST_ASSERT_EQUAL_STRING("no-storage", settingsStatusName(SettingsStatus::NoStorage));
}

// ---------- 可调参数表 ----------
struct TunedConfig {
  uint16_t period;
  int8_t offset;
  long big;
  float gain;
  bool beep;
  char name[8];
};
TunedConfig tuned = {500, -3, 100000L, 1.5f, true, "abc"};
const ConfigField kTunedFields[] = {
    intField("period", tuned.period, 20, 10000),
    intField("offset", tuned.offset, 100, -100),  // 上下限写反也行
    intField("big", tuned.big, -2000000000L, 2000000000L),
    floatField("gain", tuned.gain, 0.0f, 10.0f, 2),
    boolField("beep", tuned.beep),
    textField("name", tuned.name),
};
ConfigTable tunedTable(kTunedFields, sizeof(kTunedFields) / sizeof(kTunedFields[0]));

void test_config_set_and_validate() {
  TEST_ASSERT_EQUAL(6, tunedTable.count());
  TEST_ASSERT_TRUE(tunedTable.find("gain") == &kTunedFields[3]);
  TEST_ASSERT_NULL(tunedTable.find("nope"));
  TEST_ASSERT_NULL(tunedTable.find(nullptr));

  TEST_ASSERT_EQUAL(ConfigStatus::Ok, tunedTable.set("period", "250"));
  TEST_ASSERT_EQUAL(250, tuned.period);
  TEST_ASSERT_EQUAL(ConfigStatus::OutOfRange, tunedTable.set("period", "5"));
  TEST_ASSERT_EQUAL(ConfigStatus::BadValue, tunedTable.set("period", "25x"));
  TEST_ASSERT_EQUAL(ConfigStatus::BadValue, tunedTable.set("period", " 25"));
  TEST_ASSERT_EQUAL(ConfigStatus::BadValue, tunedTable.set("period", nullptr));
  TEST_ASSERT_EQUAL(250, tuned.period);  // 失败时不改动
  TEST_ASSERT_EQUAL(ConfigStatus::UnknownField, tunedTable.set("nope", "1"));

  TEST_ASSERT_EQUAL(ConfigStatus::Ok, tunedTable.set("offset", "-100"));
  TEST_ASSERT_EQUAL(-100, tuned.offset);
  TEST_ASSERT_EQUAL(ConfigStatus::OutOfRange, tunedTable.set("offset", "101"));
  TEST_ASSERT_EQUAL(ConfigStatus::Ok, tunedTable.set("big", "-2000000000"));
  TEST_ASSERT_EQUAL(-2000000000L, tuned.big);
  TEST_ASSERT_EQUAL(ConfigStatus::BadValue, tunedTable.set("big", "99999999999"));

  // 范围比成员类型宽时，按成员类型再拦一次
  uint8_t small = 7;
  unsigned long counter = 3;
  const ConfigField narrow[] = {intField("small", small, 0, 1000), intField("counter", counter, -5, 5)};
  ConfigTable narrowTable(narrow, 2);
  TEST_ASSERT_EQUAL(ConfigStatus::Ok, narrowTable.set("small", "255"));
  TEST_ASSERT_EQUAL(255, small);
  TEST_ASSERT_EQUAL(ConfigStatus::OutOfRange, narrowTable.set("small", "256"));
  TEST_ASSERT_EQUAL(255, small);
  TEST_ASSERT_EQUAL(ConfigStatus::OutOfRange, narrowTable.set("counter", "-1"));
  TEST_ASSERT_EQUAL(ConfigStatus::Ok, narrowTable.set("counter", "5"));
  TEST_ASSERT_EQUAL(5, counter);
  char nb[8];
  TEST_ASSERT_TRUE(ConfigTable::format(narrow[0], nb, sizeof(nb)));
  TEST_ASSERT_EQUAL_STRING("255", nb);
  TEST_ASSERT_TRUE(ConfigTable::format(narrow[1], nb, sizeof(nb)));
  TEST_ASSERT_EQUAL_STRING("5", nb);

  TEST_ASSERT_EQUAL(ConfigStatus::Ok, tunedTable.set("gain", "2.25"));
  TEST_ASSERT_EQUAL_FLOAT(2.25f, tuned.gain);
  TEST_ASSERT_EQUAL(ConfigStatus::OutOfRange, tunedTable.set("gain", "10.5"));
  TEST_ASSERT_EQUAL(ConfigStatus::BadValue, tunedTable.set("gain", "nan"));
  TEST_ASSERT_EQUAL(ConfigStatus::BadValue, tunedTable.set("gain", "1e999"));

  TEST_ASSERT_EQUAL(ConfigStatus::Ok, tunedTable.set("beep", "off"));
  TEST_ASSERT_FALSE(tuned.beep);
  TEST_ASSERT_EQUAL(ConfigStatus::Ok, tunedTable.set("beep", "true"));
  TEST_ASSERT_TRUE(tuned.beep);
  TEST_ASSERT_EQUAL(ConfigStatus::BadValue, tunedTable.set("beep", "yes"));

  TEST_ASSERT_EQUAL(ConfigStatus::TooLong, tunedTable.set("name", "toolong!"));  // 8 个字节放不下 8 个字符
  TEST_ASSERT_EQUAL_STRING("abc", tuned.name);
  TEST_ASSERT_EQUAL(ConfigStatus::Ok, tunedTable.set("name", "1234567"));
  TEST_ASSERT_EQUAL_STRING("1234567", tuned.name);
  TEST_ASSERT_EQUAL(ConfigStatus::Ok, tunedTable.set("name", ""));
  TEST_ASSERT_EQUAL_STRING("", tuned.name);
  tunedTable.set("name", "1234567");

  bool b = false;
  TEST_ASSERT_TRUE(ConfigTable::parseBool("1", &b) && b);
  TEST_ASSERT_TRUE(ConfigTable::parseBool("on", &b) && b);
  TEST_ASSERT_TRUE(ConfigTable::parseBool("0", &b) && !b);
  TEST_ASSERT_TRUE(ConfigTable::parseBool("false", &b) && !b);
  TEST_ASSERT_FALSE(ConfigTable::parseBool("ON", &b));
  TEST_ASSERT_FALSE(ConfigTable::parseBool(nullptr, &b));

  TEST_ASSERT_EQUAL_STRING("ok", configStatusName(ConfigStatus::Ok));
  TEST_ASSERT_EQUAL_STRING("unknown-field", configStatusName(ConfigStatus::UnknownField));
  TEST_ASSERT_EQUAL_STRING("bad-value", configStatusName(ConfigStatus::BadValue));
  TEST_ASSERT_EQUAL_STRING("out-of-range", configStatusName(ConfigStatus::OutOfRange));
  TEST_ASSERT_EQUAL_STRING("too-long", configStatusName(ConfigStatus::TooLong));
}

void test_config_format_json_and_command() {
  tuned = TunedConfig{300, -100, -2000000000L, 2.25f, false, "1234567"};
  char buf[24];
  const char* expect[] = {"300", "-100", "-2000000000", "2.25", "0", "1234567"};
  for (uint8_t i = 0; i < tunedTable.count(); i++) {
    TEST_ASSERT_TRUE(ConfigTable::format(tunedTable.at(i), buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_STRING(expect[i], buf);
    TEST_ASSERT_EQUAL(ConfigStatus::Ok, ConfigTable::set(tunedTable.at(i), buf));  // 格式化结果能原样读回
  }
  TEST_ASSERT_FALSE(ConfigTable::format(tunedTable.at(0), buf, 3));  // "300" 放不下
  TEST_ASSERT_FALSE(ConfigTable::format(tunedTable.at(4), buf, 1));
  TEST_ASSERT_FALSE(ConfigTable::format(tunedTable.at(5), buf, 7));
  TEST_ASSERT_FALSE(ConfigTable::format(tunedTable.at(0), nullptr, 8));
  TEST_ASSERT_FALSE(ConfigTable::format(tunedTable.at(3), buf, 0));
  strcpy(tuned.name, "");
  TEST_ASSERT_TRUE(ConfigTable::format(tunedTable.at(5), buf, 1));  // 空文本也算成功
  TEST_ASSERT_EQUAL_STRING("", buf);
  strcpy(tuned.name, "1234567");

  JsonBuffer<160> j;
  j.beginObject();
  tunedTable.toJson(j);
  j.end();
  TEST_ASSERT_TRUE(j.ok());
  TEST_ASSERT_EQUAL_STRING(
      "{\"period\":300,\"offset\":-100,\"big\":-2000000000,\"gain\":2.25,\"beep\":false,\"name\":\"1234567\"}",
      j.c_str());

  Capture out;
  char set[] = "set", get[] = "get", period[] = "period", gain[] = "gain", v400[] = "400", v1[] = "1", name[] = "name",
       longName[] = "too-long-name", zzz[] = "zzz";
  char* a1[] = {set, period, v400};
  TEST_ASSERT_TRUE(tunedTable.command(3, a1, out));
  TEST_ASSERT_EQUAL_STRING("period = 400\n", out.text.c_str());
  TEST_ASSERT_EQUAL(400, tuned.period);
  out.text.clear();
  char* a2[] = {get, gain};
  TEST_ASSERT_TRUE(tunedTable.command(2, a2, out));
  TEST_ASSERT_EQUAL_STRING("gain = 2.25\n", out.text.c_str());
  out.text.clear();
  char* a3[] = {get};
  TEST_ASSERT_TRUE(tunedTable.command(1, a3, out));
  TEST_ASSERT_EQUAL_STRING("period = 400\noffset = -100\nbig = -2000000000\ngain = 2.25\nbeep = 0\nname = 1234567\n",
                           out.text.c_str());
  out.text.clear();
  char* a4[] = {set, period, v1};
  TEST_ASSERT_FALSE(tunedTable.command(3, a4, out));
  TEST_ASSERT_EQUAL_STRING("period: out-of-range（20 .. 10000）\n", out.text.c_str());
  out.text.clear();
  char* a5[] = {set, name, longName};
  TEST_ASSERT_FALSE(tunedTable.command(3, a5, out));
  TEST_ASSERT_EQUAL_STRING("name: too-long（最多 7 个字节）\n", out.text.c_str());
  out.text.clear();
  char v11[] = "11", beep[] = "beep", maybe[] = "maybe";
  char* a8[] = {set, gain, v11};
  TEST_ASSERT_FALSE(tunedTable.command(3, a8, out));
  TEST_ASSERT_EQUAL_STRING("gain: out-of-range（0.00 .. 10.00）\n", out.text.c_str());
  out.text.clear();
  char* a9[] = {set, beep, maybe};
  TEST_ASSERT_FALSE(tunedTable.command(3, a9, out));
  TEST_ASSERT_EQUAL_STRING("beep: bad-value（1/0、true/false、on/off）\n", out.text.c_str());
  out.text.clear();
  char* a6[] = {set, zzz, v1};
  TEST_ASSERT_FALSE(tunedTable.command(3, a6, out));
  TEST_ASSERT_EQUAL_STRING("zzz: unknown-field\n", out.text.c_str());
  out.text.clear();
  char* a7[] = {set, gain, v1, v1};
  TEST_ASSERT_FALSE(tunedTable.command(4, a7, out));  // 参数太多
  TEST_ASSERT_EQUAL_STRING("用法：set [名字 [值]]\n", out.text.c_str());
  out.text.clear();
  TEST_ASSERT_FALSE(tunedTable.command(0, a7, out));
  TEST_ASSERT_EQUAL_STRING("", out.text.c_str());
}

// ---------- 矩阵键盘 ----------
void test_keymatrix_debounce_and_events() {
  KeyMatrixLogic<4, 3> m(10);
  uint16_t f[4] = {0, 0, 0, 0};
  TEST_ASSERT_FALSE(m.update(f, 0));
  f[1] = 0x2;  // (1,1) 按下
  TEST_ASSERT_FALSE(m.update(f, 100));
  TEST_ASSERT_FALSE(m.update(f, 105));
  f[1] = 0;  // 抖动：重新计时
  TEST_ASSERT_FALSE(m.update(f, 106));
  f[1] = 0x2;
  TEST_ASSERT_FALSE(m.update(f, 107));
  TEST_ASSERT_FALSE(m.update(f, 116));
  TEST_ASSERT_FALSE(m.isPressed(1, 1));
  TEST_ASSERT_EQUAL(0, m.pending());
  TEST_ASSERT_TRUE(m.update(f, 117));  // 稳定 10 ms
  TEST_ASSERT_TRUE(m.isPressed(1, 1));
  TEST_ASSERT_EQUAL(1, m.pressedCount());
  TEST_ASSERT_FALSE(m.update(f, 500));  // 一直按着不再出事件
  KeyEvent e;
  TEST_ASSERT_TRUE(m.nextEvent(e));
  TEST_ASSERT_EQUAL(1, e.row);
  TEST_ASSERT_EQUAL(1, e.col);
  TEST_ASSERT_TRUE(e.down);
  TEST_ASSERT_FALSE(m.nextEvent(e));

  // 同一帧里几个键一起变：按行、列顺序出事件；超出列数的位忽略
  f[1] = 0;
  f[3] = static_cast<uint16_t>(0x5 | 0xFFF8);
  TEST_ASSERT_FALSE(m.update(f, 600));
  TEST_ASSERT_TRUE(m.update(f, 610));
  TEST_ASSERT_EQUAL(3, m.pending());
  const KeyEvent expect[] = {{1, 1, false}, {3, 0, true}, {3, 2, true}};
  for (const KeyEvent& x : expect) {
    TEST_ASSERT_TRUE(m.nextEvent(e));
    TEST_ASSERT_EQUAL(x.row, e.row);
    TEST_ASSERT_EQUAL(x.col, e.col);
    TEST_ASSERT_EQUAL(x.down, e.down);
  }
  TEST_ASSERT_EQUAL(2, m.pressedCount());
  TEST_ASSERT_TRUE(m.isPressed(3, 2));
  TEST_ASSERT_FALSE(m.isPressed(3, 1));
  TEST_ASSERT_FALSE(m.isPressed(9, 0));
  TEST_ASSERT_FALSE(m.isPressed(0, 9));

  // millis() 回绕
  m.clear();
  TEST_ASSERT_EQUAL(0, m.pressedCount());
  f[3] = 0;
  f[0] = 0x1;
  TEST_ASSERT_FALSE(m.update(f, 0xFFFFFFFAu));
  TEST_ASSERT_FALSE(m.update(f, 0x00000003u));  // 经过 9 ms
  TEST_ASSERT_TRUE(m.update(f, 0x00000004u));
  TEST_ASSERT_TRUE(m.isPressed(0, 0));
  TEST_ASSERT_EQUAL(4, m.rows());
  TEST_ASSERT_EQUAL(3, m.cols());
}

void test_keymatrix_queue_overflow_and_zero_debounce() {
  KeyMatrixLogic<4, 4> m(0);  // 不消抖：下一次 update 就确认
  uint16_t all[4] = {0xF, 0xF, 0xF, 0xF}, none[4] = {0, 0, 0, 0};
  m.update(all, 1);
  TEST_ASSERT_TRUE(m.update(all, 1));
  TEST_ASSERT_EQUAL(16, m.pressedCount());
  TEST_ASSERT_EQUAL(16, m.pending());
  m.update(none, 2);
  TEST_ASSERT_TRUE(m.update(none, 2));  // 16 个松开事件放不下
  TEST_ASSERT_EQUAL(0, m.pressedCount());
  TEST_ASSERT_EQUAL(16, m.pending());
  TEST_ASSERT_EQUAL(16, m.takeDropped());
  TEST_ASSERT_EQUAL(0, m.takeDropped());
  m.setDebounce(5);
  m.update(all, 10);
  TEST_ASSERT_FALSE(m.update(all, 14));
  TEST_ASSERT_TRUE(m.update(all, 15));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_button_click_without_double_click);
  RUN_TEST(test_button_bounce_is_filtered);
  RUN_TEST(test_button_double_click_and_delayed_single);
  RUN_TEST(test_button_long_press_and_repeat);
  RUN_TEST(test_button_reset_ignores_key_held_at_boot);
  RUN_TEST(test_quadrature_directions_and_errors);
  RUN_TEST(test_stepper_trapezoid_reaches_target);
  RUN_TEST(test_stepper_short_move_is_triangle_and_symmetric);
  RUN_TEST(test_stepper_constant_speed_and_stop);
  RUN_TEST(test_stepper_extreme_parameters_stay_defined);
  RUN_TEST(test_stepper_reverses_after_stopping);
  RUN_TEST(test_stepper_lowered_max_speed_decelerates);
  RUN_TEST(test_thermistor);
  RUN_TEST(test_logger_levels_and_format);
  RUN_TEST(test_logger_truncates_long_lines);
  RUN_TEST(test_rate_limiter);
  RUN_TEST(test_cli_dispatch);
  RUN_TEST(test_cli_parse_args);
  RUN_TEST(test_scheduler);
  RUN_TEST(test_crc32_known_values);
  RUN_TEST(test_crc8_crc16_known_values);
  RUN_TEST(test_settings_codec);
  RUN_TEST(test_config_set_and_validate);
  RUN_TEST(test_config_format_json_and_command);
  RUN_TEST(test_keymatrix_debounce_and_events);
  RUN_TEST(test_keymatrix_queue_overflow_and_zero_debounce);
  return UNITY_END();
}
