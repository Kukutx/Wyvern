// 按键状态机的模糊测试（libFuzzer）：任意的抖动和时间步长下，每次按下最多执行一个动作，
// 没有长按动作的键每次按下恰好执行一次短按，有长按动作的键每次按下恰好执行短按或长按之一。
//
// 运行：python tools/native_fuzz.py projects/macropad/firmware -k keys --time 60

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "keys.h"

#define CHECK(cond)                                                       \
  do {                                                                    \
    if (!(cond)) {                                                        \
      fprintf(stderr, "%s:%d: 不变量不成立：%s\n", __FILE__, __LINE__, #cond); \
      abort();                                                            \
    }                                                                     \
  } while (0)

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  if (size < 4) return 0;
  const uint32_t debounce = data[0] % 40;
  const uint32_t holdMs = debounce + 1 + data[1] * 4U;
  const bool withHold = (data[2] & 1) != 0;
  const pad::KeyDef def = {2, "K", pad::combo(pad::kCtrl, 'c'), withHold ? pad::key('x') : pad::none()};
  uint32_t now = 0xFFFFF000u + data[3] * 16U;  // 从回绕附近开始

  pad::KeyMachine m;
  bool wasDown = false;
  int actionsThisPress = 0;
  for (size_t i = 4; i < size; ++i) {
    const uint8_t b = data[i];
    const bool level = (b & 0x80) != 0;
    const uint32_t step = (b & 0x40) ? (b & 0x3F) * 37U : (b & 0x3F);  // 大部分 0–63 ms，偶尔长一点
    for (uint32_t k = 0; k <= step; k += (step / 8U) + 1U) {
      now += (step / 8U) + 1U;
      const pad::Event e = m.update(now, level, def, debounce, holdMs);
      const bool down = m.down();
      if (down && !wasDown) actionsThisPress = 0;  // 新的一次按下
      if (e != pad::Event::None) {
        ++actionsThisPress;
        CHECK(actionsThisPress == 1);              // 一次按下最多一个动作
        if (!withHold) CHECK(e == pad::Event::Tap && down);
        if (e == pad::Event::Hold) CHECK(withHold && down);
        if (withHold && e == pad::Event::Tap) CHECK(!down && wasDown);  // 有长按的键在松开时才发短按
      }
      if (!down && wasDown) CHECK(actionsThisPress == 1);  // 每次按下都执行了恰好一个动作
      wasDown = down;
    }
  }

  // describe 对任意键码、修饰键都不越界
  char out[24];
  for (size_t i = 0; i + 1 < size && i < 64; i += 2) {
    pad::describe(pad::combo(data[i], data[i + 1]), out, sizeof(out));
    CHECK(strlen(out) < sizeof(out));
  }
  return 0;
}
