// light.h 的模糊测试（libFuzzer）：随机的参数、光线读数、有人/没人、模式和时间推进下，
// 夜灯的不变量都成立。
//
// 运行：python tools/native_fuzz.py projects/motion-light/firmware -k light --time 60

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "light.h"

#define CHECK(cond)                                                       \
  do {                                                                    \
    if (!(cond)) {                                                        \
      fprintf(stderr, "%s:%d: 不变量不成立：%s\n", __FILE__, __LINE__, #cond); \
      abort();                                                            \
    }                                                                     \
  } while (0)

namespace {

struct Reader {
  const uint8_t* p;
  size_t n;
  uint8_t u8() {
    if (n == 0) return 0;
    --n;
    return *p++;
  }
  uint16_t u16() { return static_cast<uint16_t>(u8() | (u8() << 8)); }
};

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  Reader in = {data, size};

  // 参数：阈值 0..1023，时间 0..约 65 秒；渐变时间一半概率为 0（直接开关）
  light::Params p;
  p.darkBelow = static_cast<uint16_t>(in.u16() % 1024);
  p.brightAbove = static_cast<uint16_t>(in.u16() % 1024);
  if (!light::validParams(p)) return 0;
  p.confirmMs = in.u16();
  p.holdMs = static_cast<uint32_t>(in.u16()) * 4;
  p.settleMs = in.u16();
  const uint16_t fade = in.u16();
  p.fadeMs = (fade & 1) ? fade : 0;

  light::Controller c(p);
  uint32_t now = static_cast<uint32_t>(in.u16()) << 16;  // 从任意时刻开始，可能很快跨过回绕
  uint8_t prevLevel = 0;
  bool prevDark = false;
  bool first = true;

  // 每 4 字节一步：时间推进（偶尔很大）、光线读数、有人、模式
  while (in.n >= 4) {
    const uint16_t t = in.u16();
    const uint32_t dt = (t & 0x8000) ? static_cast<uint32_t>(t & 0x7FFF) * 100000UL : t;  // 最大约 38 天
    const uint8_t b = in.u8();
    const uint8_t r = in.u8();
    const uint16_t reading = static_cast<uint16_t>(((b & 0x03) << 8) | r);
    const bool motion = (b & 0x04) != 0;
    const light::Mode mode = static_cast<light::Mode>((b >> 3) % 3);
    if (!first) now += dt;

    const uint8_t level = c.update(now, reading, motion, mode);
    CHECK(level == c.level());

    // 1. 明暗判断只在灯全灭（上一步亮度为 0）时改变，并且和读数一致
    if (!first && c.dark() != prevDark) {
      CHECK(prevLevel == 0);
      if (c.dark()) CHECK(reading < p.darkBelow);
      if (!c.dark()) CHECK(reading > p.brightAbove);
    }

    // 2. 目标：手动模式听手动的；自动模式只在天黑时亮，有人时一定亮
    if (mode == light::Mode::On) CHECK(c.on());
    if (mode == light::Mode::Off) CHECK(!c.on());
    if (mode == light::Mode::Auto) {
      if (c.on()) CHECK(c.dark());
      if (c.dark() && motion) CHECK(c.on());
    }

    // 3. 亮度朝目标走，不越过；不渐变时一步到位；渐变速度不超过 255 / fadeMs
    if (p.fadeMs == 0) {
      CHECK(level == (c.on() ? light::kFull : 0));
    } else if (!first) {
      if (c.on()) CHECK(level >= prevLevel);
      if (!c.on()) CHECK(level <= prevLevel);
      const uint64_t step = dt > 60000 ? 60000 : dt;
      const uint64_t maxMove = (step * light::kFull) / p.fadeMs + 1;
      const uint32_t move = level > prevLevel ? level - prevLevel : prevLevel - level;
      CHECK(move <= maxMove);
    }

    // 4. 剩余延时不超过设定值
    CHECK(c.holdLeftMs() <= p.holdMs);

    prevLevel = level;
    prevDark = c.dark();
    first = false;
  }
  return 0;
}
