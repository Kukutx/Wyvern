// keys.h（消抖、短按 / 长按、动作描述、配置检查）的单元测试：pio test -e native
#include <string.h>
#include <unity.h>

#include "keys.h"

using pad::Event;

void setUp() {}
void tearDown() {}

static const uint32_t kDebounce = 15;
static const uint32_t kHold = 500;

static const pad::KeyDef kPlain = {2, "A", pad::combo(pad::kCtrl, 'c'), pad::none()};
static const pad::KeyDef kTapHold = {3, "B", pad::combo(pad::kCtrl, 'v'), pad::combo(pad::kCtrl | pad::kShift, 'v')};

// 从 t 开始保持电平 level 共 ms 毫秒，每毫秒调用一次，统计事件
struct Run {
  pad::KeyMachine m;
  uint32_t t = 0;
  int taps = 0;
  int holds = 0;
  void hold(bool level, uint32_t ms, const pad::KeyDef& def) {
    for (uint32_t i = 0; i < ms; ++i, ++t) {
      const Event e = m.update(t, level, def, kDebounce, kHold);
      taps += e == Event::Tap;
      holds += e == Event::Hold;
    }
  }
};

static void test_plain_key_fires_on_press_after_debounce() {
  Run r;
  r.hold(false, 50, kPlain);
  r.hold(true, 14, kPlain);
  TEST_ASSERT_EQUAL(0, r.taps);  // 还没稳定 15 ms
  r.hold(true, 2, kPlain);
  TEST_ASSERT_EQUAL(1, r.taps);
  r.hold(true, 2000, kPlain);    // 按住不重复
  r.hold(false, 50, kPlain);
  TEST_ASSERT_EQUAL(1, r.taps);
  TEST_ASSERT_EQUAL(0, r.holds);
}

static void test_bounce_is_ignored() {
  Run r;
  for (int i = 0; i < 10; ++i) {  // 按下瞬间抖动：每 3 ms 翻转一次
    r.hold(true, 3, kPlain);
    r.hold(false, 3, kPlain);
  }
  TEST_ASSERT_EQUAL(0, r.taps);
  r.hold(true, 30, kPlain);
  TEST_ASSERT_EQUAL(1, r.taps);
}

static void test_short_press_is_tap_long_press_is_hold() {
  Run r;
  r.hold(true, 200, kTapHold);
  TEST_ASSERT_EQUAL(0, r.taps);   // 有长按动作：按下时先不发
  r.hold(false, 50, kTapHold);
  TEST_ASSERT_EQUAL(1, r.taps);
  TEST_ASSERT_EQUAL(0, r.holds);

  r.hold(true, 600, kTapHold);
  TEST_ASSERT_EQUAL(1, r.holds);  // 到 500 ms 发长按
  r.hold(false, 50, kTapHold);
  TEST_ASSERT_EQUAL(1, r.taps);   // 松开后不再补发短按
  TEST_ASSERT_EQUAL(1, r.holds);
}

static void test_timing_across_millis_wraparound() {
  Run r;
  r.t = 0xFFFFFF00u;
  r.hold(true, 600, kTapHold);  // 中途 millis() 回绕
  TEST_ASSERT_EQUAL(1, r.holds);
}

static void test_describe() {
  char out[64];
  pad::describe(pad::combo(pad::kCtrl | pad::kShift, 'v'), out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("Ctrl+Shift+v", out);
  pad::describe(pad::key(0xF0), out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("F13", out);
  pad::describe(pad::combo(pad::kGui, 0xC2), out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("Gui+F1", out);
  pad::describe(pad::key(0xB0), out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("Enter", out);
  pad::describe(pad::text("hi"), out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("文字 \"hi\"", out);
  pad::describe(pad::media(0xE9), out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("媒体 0x00E9", out);
  pad::describe(pad::none(), out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("-", out);
  char tiny[4];
  pad::describe(pad::text("a long text"), tiny, sizeof(tiny));  // 截断，不越界
  TEST_ASSERT_EQUAL(3, static_cast<int>(strlen(tiny)));
}

static void test_find_bad_key() {
  const pad::KeyDef ok[] = {kPlain, kTapHold};
  TEST_ASSERT_EQUAL(-1, pad::findBadKey(ok, 2));
  const pad::KeyDef dupPin[] = {kPlain, {2, "C", pad::key('a'), pad::none()}};
  TEST_ASSERT_EQUAL(1, pad::findBadKey(dupPin, 2));
  const pad::KeyDef noTap[] = {{4, "D", pad::none(), pad::key('a')}};
  TEST_ASSERT_EQUAL(0, pad::findBadKey(noTap, 1));
  const pad::KeyDef emptyText[] = {{5, "E", pad::text(""), pad::none()}};
  TEST_ASSERT_EQUAL(0, pad::findBadKey(emptyText, 1));
  const pad::KeyDef noKey[] = {{6, "F", pad::combo(pad::kCtrl, 0), pad::none()}};
  TEST_ASSERT_EQUAL(0, pad::findBadKey(noKey, 1));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_plain_key_fires_on_press_after_debounce);
  RUN_TEST(test_bounce_is_ignored);
  RUN_TEST(test_short_press_is_tap_long_press_is_hold);
  RUN_TEST(test_timing_across_millis_wraparound);
  RUN_TEST(test_describe);
  RUN_TEST(test_find_bad_key);
  return UNITY_END();
}
