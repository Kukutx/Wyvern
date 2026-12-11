// fan.h 和 settings.h 的模糊测试（libFuzzer）：随机的温度、转速、时间推进、手动/自动切换、
// 曲线和参数下，控制器的安全不变量都成立。
//
// 运行：python tools/native_fuzz.py projects/fan-controller/firmware -k fan --time 60

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "fan.h"
#include "settings.h"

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

  // 1. 前 kSize 字节当作闪存内容：解码成功时一定是有效设置，编码后能原样解出
  uint8_t raw[settings::kSize];
  for (size_t i = 0; i < settings::kSize; ++i) raw[i] = in.u8();
  settings::Settings s = {};
  s.curve.count = 2;
  s.curve.pts[0] = {25, 20};
  s.curve.pts[1] = {55, 100};
  s.minDuty = 20;
  if (settings::decode(raw, sizeof(raw), s)) {
    CHECK(settings::valid(s));
    uint8_t again[settings::kSize];
    settings::encode(s, again);
    settings::Settings back = {};
    CHECK(settings::decode(again, sizeof(again), back));
    CHECK(back.minDuty == s.minDuty && back.curve.count == s.curve.count);
  }

  // 2. 曲线：有效曲线的输出在首尾两点的占空比之间，且随温度单调不减
  for (int t = -40; t < 130; ++t) {
    const uint8_t a = fan::curveDuty(s.curve, static_cast<float>(t));
    const uint8_t b = fan::curveDuty(s.curve, static_cast<float>(t) + 0.5f);
    CHECK(a <= b);
    CHECK(a >= s.curve.pts[0].duty && b <= s.curve.pts[s.curve.count - 1].duty);
  }

  // 3. 控制器：随机参数
  fan::Policy p = {};
  p.minDuty = static_cast<uint8_t>(in.u8() % (fan::kMaxMinDuty + 1));
  p.allowStop = (in.u8() & 1) != 0;
  p.stopBelowC = static_cast<float>(static_cast<int8_t>(in.u8()));
  p.startAboveC = p.stopBelowC + static_cast<float>(in.u8() % 10);
  p.kickMs = in.u16();
  p.fallStepMs = in.u16() % 2000;
  p.stallRpm = in.u16() % 1000;
  p.spinUpMs = in.u16();
  p.stallMs = in.u16();
  fan::Controller ctrl(s.curve, p);

  uint32_t now = 0xFFFF0000u + static_cast<uint32_t>(in.u16()) * 16u;  // 从回绕附近开始
  uint8_t prevDuty = 0;
  fan::State prevState = fan::State::Stopped;
  bool prevStalled = false;
  while (in.n >= 6) {
    const uint32_t dt = in.u16();
    const uint8_t tb = in.u8();
    const uint16_t rpm = in.u16();
    const uint8_t mb = in.u8();
    now += dt;
    const float temp = tb == 0xFF ? NAN : static_cast<float>(static_cast<int>(tb) - 40) * 0.75f;
    const int16_t manual = mb < 200 ? fan::kAuto : static_cast<int16_t>((mb - 200) * 2);  // 0..110
    const uint8_t d = ctrl.update(now, temp, rpm, manual);
    const fan::State st = ctrl.state();

    CHECK(d <= 100);
    CHECK(d == ctrl.duty());
    if (st == fan::State::Stopped) CHECK(d == 0);
    if (st == fan::State::Kick) CHECK(d == 100);
    if (manual < 0) {
      if (isnan(temp)) CHECK(d == 100);                                     // 读不到温度：全速，绝不停转
      if (prevStalled && st == fan::State::Running) CHECK(d == 100);       // 堵转：全速
      if (st == fan::State::Running) CHECK(d >= p.minDuty);                 // 转着时不低于最低占空比
      // 降速限速：同一运转状态下，一次最多降 dt / fallStepMs + 1 个百分点（余数留到下次）
      if (p.fallStepMs > 0 && prevState == fan::State::Running && st == fan::State::Running && d < prevDuty) {
        CHECK(static_cast<uint32_t>(prevDuty - d) <= dt / p.fallStepMs + 1);
      }
    } else if (st == fan::State::Running) {
      CHECK(d == (manual > 100 ? 100 : manual));                            // 手动：给多少就是多少
    }
    prevDuty = d;
    prevState = st;
    prevStalled = ctrl.stalled();
  }
  return 0;
}
