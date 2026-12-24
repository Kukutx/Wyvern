// 控制与运动相关纯逻辑的模糊测试（libFuzzer）：参数和输入序列都由模糊器给出，
// 检查输出始终有限、在限幅内，步进规划走到目标正好停下，解码、按键事件和开关保护与参考模型一致，
// 折线查表的结果落在相邻两点之间，音符播放器任意时刻的输出和按公式算出的一致，开机秒数不倒退、不丢秒。
//
// 运行：python tools/native_fuzz.py libraries/Wyvern -k motion --time 60

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include <algorithm>
#include <limits>
#include <vector>

#include "wyvern_button.h"
#include "wyvern_diff_drive.h"
#include "wyvern_drive_goal.h"
#include "wyvern_filter.h"
#include "wyvern_numeric.h"
#include "wyvern_odometry.h"
#include "wyvern_pid.h"
#include "wyvern_quadrature.h"
#include "wyvern_relay.h"
#include "wyvern_stepper.h"
#include "wyvern_timing.h"
#include "wyvern_tone.h"

#define CHECK(cond)                                                            \
  do {                                                                         \
    if (!(cond)) {                                                             \
      fprintf(stderr, "%s:%d: 不变量不成立：%s\n", __FILE__, __LINE__, #cond); \
      abort();                                                                 \
    }                                                                          \
  } while (0)

using namespace wyvern;

namespace {

// 按 libFuzzer 的 FuzzedDataProvider 的取值方式从输入里取参数（整数从末尾取字节，浮点按比例落在区间内）。
// 不直接用它：clang 19 起它的头文件要求 C++17，而库和测试都按 C++11 编译。
class FuzzInput {
 public:
  FuzzInput(const uint8_t* data, size_t size) : data_(data), size_(size) {}

  size_t remaining_bytes() const { return size_; }

  template <typename T>
  T ConsumeIntegralInRange(T lo, T hi) {
    if (lo > hi) abort();
    const uint64_t range = static_cast<uint64_t>(hi) - static_cast<uint64_t>(lo);
    uint64_t result = 0;
    size_t bits = 0;
    while (bits < sizeof(T) * 8 && (range >> bits) > 0 && size_ != 0) {
      --size_;
      result = (result << 8) | data_[size_];
      bits += 8;
    }
    if (range != std::numeric_limits<uint64_t>::max()) result = result % (range + 1);
    return static_cast<T>(static_cast<uint64_t>(lo) + result);
  }

  template <typename T>
  T ConsumeIntegral() {
    return ConsumeIntegralInRange<T>(std::numeric_limits<T>::min(), std::numeric_limits<T>::max());
  }

  bool ConsumeBool() { return (ConsumeIntegral<uint8_t>() & 1) != 0; }

  template <typename T>
  T ConsumeFloatingPointInRange(T lo, T hi) {
    if (lo > hi) abort();
    T range;
    T result = lo;
    if (hi > 0 && lo < 0 && hi > lo + std::numeric_limits<T>::max()) {
      range = hi / 2 - lo / 2;
      if (ConsumeBool()) result += range;
    } else {
      range = hi - lo;
    }
    const T p = static_cast<T>(ConsumeIntegral<uint32_t>()) / static_cast<T>(std::numeric_limits<uint32_t>::max());
    return result + range * p;
  }

 private:
  const uint8_t* data_;
  size_t size_;
};

// 走一次 poll，检查返回值与位置变化一致、速度有限
int8_t pollChecked(StepPlanner& p, uint32_t now, float speedCap) {
  long before = p.position();
  int8_t d = p.poll(now);
  CHECK(d == -1 || d == 0 || d == 1);
  CHECK(p.position() - before == d);
  CHECK(isfinite(p.speed()));
  CHECK(fabsf(p.speed()) <= speedCap * 1.0001f + 0.01f);
  return d;
}

// 从静止出发、参数不变：单调走向目标，不越过，到达时速度为 0
void fuzzStepperTrip(FuzzInput& fdp) {
  StepPlanner p;
  float maxSpeed = static_cast<float>(fdp.ConsumeIntegralInRange<int>(50, 5000));
  int accelPick = fdp.ConsumeIntegralInRange<int>(0, 20000);
  float accel = accelPick < 100 ? 0.0f : static_cast<float>(accelPick);
  p.setMaxSpeed(maxSpeed);
  p.setAcceleration(accel);
  long start = fdp.ConsumeIntegralInRange<long>(-1000, 1000);
  long target = start + fdp.ConsumeIntegralInRange<long>(-300, 300);
  p.setPosition(start);
  p.moveTo(target);
  uint32_t now = fdp.ConsumeIntegral<uint32_t>();  // 任意起点，覆盖 micros() 回绕
  uint32_t dtMax = fdp.ConsumeIntegralInRange<uint32_t>(200, 3000);
  long lo = std::min(start, target), hi = std::max(start, target);
  // 最慢的情况（50 步/秒走 300 步）约 6 秒，给 20 秒模拟时间
  uint64_t elapsed = 0;
  for (uint32_t i = 0; elapsed < 20000000u && p.running(); ++i) {
    uint32_t dt = 1u + (i * 2654435761u) % dtMax;  // 有抖动的 loop() 周期
    now += dt;
    elapsed += dt;
    pollChecked(p, now, maxSpeed);
    CHECK(p.position() >= lo && p.position() <= hi);
  }
  CHECK(!p.running());
  CHECK(p.position() == target);
  CHECK(p.speed() == 0.0f);
}

// 运动中随意改目标、改速度、减速停、急停，最后参数不再变时一定能停在目标上
void fuzzStepperCommands(FuzzInput& fdp) {
  StepPlanner p;
  float maxSpeed = 1000.0f, cap = maxSpeed;
  p.setMaxSpeed(maxSpeed);
  p.setAcceleration(2000.0f);
  uint32_t now = fdp.ConsumeIntegral<uint32_t>();
  for (int cmd = 0; cmd < 16 && fdp.remaining_bytes() > 0; ++cmd) {
    switch (fdp.ConsumeIntegralInRange<int>(0, 5)) {
      case 0:
        p.moveTo(fdp.ConsumeIntegralInRange<long>(-300, 300));
        break;
      case 1:
        p.move(fdp.ConsumeIntegralInRange<long>(-300, 300));
        break;
      case 2:
        p.stop();
        break;
      case 3:
        p.halt();
        break;
      case 4:
        maxSpeed = static_cast<float>(fdp.ConsumeIntegralInRange<int>(50, 3000));
        p.setMaxSpeed(maxSpeed);
        break;
      default: {
        int a = fdp.ConsumeIntegralInRange<int>(0, 20000);
        p.setAcceleration(a < 100 ? 0.0f : static_cast<float>(a));
      }
    }
    cap = std::max(cap, maxSpeed);
    int polls = fdp.ConsumeIntegralInRange<int>(0, 400);
    for (int i = 0; i < polls; ++i) {
      now += fdp.ConsumeIntegralInRange<uint32_t>(1, 3000);
      pollChecked(p, now, cap);
    }
    if (p.speed() == 0.0f) cap = maxSpeed;  // 停下后速度上限回到当前设置
  }
  // 最坏情况（3000 步/秒时把加速度改成 100）要先冲过头约 45000 步，再以 50 步/秒走回来，模拟时间十几分钟。
  // 轮询间隔按当前速度取步距的一半（0.1~10ms）：不漏步，也不用固定 0.1ms 跑上千万次
  for (int i = 0; i < 2000000 && p.running(); ++i) {
    float halfStepUs = 500000.0f / (fabsf(p.speed()) + 1.0f);
    now += static_cast<uint32_t>(std::min(10000.0f, std::max(100.0f, halfStepUs)));
    pollChecked(p, now, cap);
  }
  CHECK(!p.running());
  CHECK(p.position() == p.target());
}

void fuzzPid(FuzzInput& fdp) {
  float kp = fdp.ConsumeFloatingPointInRange<float>(-100.0f, 100.0f);
  float ki = fdp.ConsumeFloatingPointInRange<float>(-100.0f, 100.0f);
  float kd = fdp.ConsumeFloatingPointInRange<float>(-100.0f, 100.0f);
  float a = fdp.ConsumeFloatingPointInRange<float>(-1000.0f, 1000.0f);
  float b = fdp.ConsumeFloatingPointInRange<float>(-1000.0f, 1000.0f);
  Pid pid(kp, ki, kd, a, b);
  float lo = std::min(a, b), hi = std::max(a, b);
  for (int i = 0; i < 64 && fdp.remaining_bytes() > 0; ++i) {
    float sp = fdp.ConsumeFloatingPointInRange<float>(-1e4f, 1e4f);
    float meas = fdp.ConsumeFloatingPointInRange<float>(-1e4f, 1e4f);
    float dt = fdp.ConsumeFloatingPointInRange<float>(-0.1f, 1.0f);  // 含 0 和负数：应被忽略
    float out = pid.update(sp, meas, dt);
    CHECK(isfinite(out) && out >= lo && out <= hi);
    CHECK(pid.integral() >= lo && pid.integral() <= hi);
  }
}

void fuzzFilters(FuzzInput& fdp) {
  Ema ema(fdp.ConsumeFloatingPointInRange<float>(-1.0f, 2.0f));  // 越界的 alpha 应被限幅
  MedianFilter<int, 5> med;
  std::vector<int> window;
  float low = fdp.ConsumeFloatingPointInRange<float>(-100.0f, 100.0f);
  float high = low + fdp.ConsumeFloatingPointInRange<float>(0.0f, 50.0f);
  Hysteresis hys(low, high);
  float seenLo = INFINITY, seenHi = -INFINITY;
  for (int i = 0; i < 64 && fdp.remaining_bytes() > 0; ++i) {
    float x = fdp.ConsumeFloatingPointInRange<float>(-1e4f, 1e4f);
    seenLo = std::min(seenLo, x);
    seenHi = std::max(seenHi, x);
    float e = ema.update(x);
    CHECK(isfinite(e) && e >= seenLo - 0.01f && e <= seenHi + 0.01f);

    int v = fdp.ConsumeIntegral<int>();
    window.push_back(v);
    if (window.size() > 5) window.erase(window.begin());
    std::vector<int> sorted = window;
    std::sort(sorted.begin(), sorted.end());
    CHECK(med.update(v) == sorted[sorted.size() / 2]);

    bool before = hys.state();
    bool after = hys.update(x);
    if (x > high) CHECK(after);
    if (x < low) CHECK(!after);
    if (x >= low && x <= high) CHECK(after == before);
  }
}

void fuzzMixing(FuzzInput& fdp) {
  DriveLimits lim;
  lim.deadzone = fdp.ConsumeIntegralInRange<int>(-10, 120);
  lim.maxDuty = fdp.ConsumeIntegralInRange<int>(-10, 400);
  lim.minDuty = fdp.ConsumeIntegralInRange<int>(-10, 400);
  int x = fdp.ConsumeIntegralInRange<int>(-1000, 1000);
  int y = fdp.ConsumeIntegralInRange<int>(-1000, 1000);
  int speed = fdp.ConsumeIntegralInRange<int>(-50, 200);
  Wheels w = arcadeMix(x, y, speed, lim);
  CHECK(absOf(w.left) <= 255 && absOf(w.right) <= 255);
  Wheels t = tankMix(x, y, speed, lim);
  CHECK(absOf(t.left) <= 255 && absOf(t.right) <= 255);
  if (speed <= 0) CHECK(w.left == 0 && w.right == 0 && t.left == 0 && t.right == 0);
  Wheels b = blockForward(w, true);
  CHECK(!isNetForward(b));
  int step = fdp.ConsumeIntegralInRange<int>(-5, 300);
  Wheels r = rampToward(t, w, step);
  if (step > 0) CHECK(absOf(r.left - t.left) <= step && absOf(r.right - t.right) <= step);
  CHECK(std::min(t.left, w.left) <= r.left && r.left <= std::max(t.left, w.left));

  long inLo = fdp.ConsumeIntegral<int32_t>(), inHi = fdp.ConsumeIntegral<int32_t>();
  long outLo = fdp.ConsumeIntegral<int32_t>(), outHi = fdp.ConsumeIntegral<int32_t>();
  long v = fdp.ConsumeIntegral<int32_t>();
  long m = mapRange(v, inLo, inHi, outLo, outHi);
  CHECK(m >= std::min(outLo, outHi) && m <= std::max(outLo, outHi));

  // 里程换算：任意 float（含 NaN、无穷、极大值）都不能做超范围转换，结果非负
  float cm = fdp.ConsumeFloatingPointInRange<float>(-3e38f, 3e38f);
  float mpt = fdp.ConsumeBool() ? NAN : fdp.ConsumeFloatingPointInRange<float>(-1.0f, 1e30f);
  float track = fdp.ConsumeFloatingPointInRange<float>(-1e30f, 1e30f);
  CHECK(ticksForDistance(cm, mpt) >= 0);
  CHECK(ticksForSpin(cm, track, mpt) >= 0);
}

void fuzzDriveGoal(FuzzInput& fdp) {
  DriveGoalParams p;
  p.minDuty = fdp.ConsumeIntegralInRange<int>(0, 255);
  p.slowTicks = fdp.ConsumeIntegralInRange<long>(0, 10000);
  p.kpX10 = fdp.ConsumeIntegralInRange<int>(-1000, 1000);
  p.stallMs = fdp.ConsumeIntegralInRange<uint32_t>(0, 5000);
  DriveGoal g;
  long tl = fdp.ConsumeIntegralInRange<long>(-1000000, 1000000);
  long tr = fdp.ConsumeIntegralInRange<long>(-1000000, 1000000);
  uint32_t now = fdp.ConsumeIntegral<uint32_t>();
  long target = fdp.ConsumeIntegralInRange<long>(-10, 5000);
  g.start(fdp.ConsumeBool() ? DriveGoal::Straight : DriveGoal::Spin, fdp.ConsumeBool() ? 1 : -1, target,
          fdp.ConsumeIntegralInRange<int>(-50, 400), tl, tr, now, fdp.ConsumeIntegralInRange<uint32_t>(0, 60000));
  long baseL = tl, baseR = tr;
  for (int i = 0; i < 256 && fdp.remaining_bytes() > 0; ++i) {
    tl += fdp.ConsumeIntegralInRange<int>(-3, 30);
    tr += fdp.ConsumeIntegralInRange<int>(-3, 30);
    now += fdp.ConsumeIntegralInRange<uint32_t>(0, 200);
    bool wasRunning = g.running();
    Wheels w = g.step(tl, tr, now, p);
    CHECK(absOf(w.left) <= 255 && absOf(w.right) <= 255);
    if (!g.running()) CHECK(w.left == 0 && w.right == 0);
    if (!wasRunning) CHECK(!g.running());  // 结束后不会自己重新开始
    if (wasRunning && ((tl - baseL) + (tr - baseR)) / 2 >= target) CHECK(g.state() == DriveGoal::Done);
    int pm = g.progressPermille(tl, tr);
    CHECK(pm >= 0 && pm <= 1000);
  }
}

// 参考模型：AB 电平按格雷码排成 0..3 的位置，相邻差 +1 / -1，差 2 是非法跳变
void fuzzQuadrature(FuzzInput& fdp) {
  static const int kPos[4] = {0, 3, 1, 2};  // 下标 (a<<1)|b：00→0，01→3，10→1，11→2
  QuadratureDecoder dec;
  bool a = fdp.ConsumeBool(), b = fdp.ConsumeBool();
  dec.reset(a, b);
  int prev = kPos[(a << 1) | b];
  long count = 0, want = 0;
  unsigned errors = 0;
  while (fdp.remaining_bytes() > 0) {
    a = fdp.ConsumeBool();
    b = fdp.ConsumeBool();
    int cur = kPos[(a << 1) | b];
    int diff = (cur - prev + 4) % 4;
    want += diff == 1 ? 1 : (diff == 3 ? -1 : 0);
    if (diff == 2) errors++;
    prev = cur;
    count += dec.update(a, b);
    CHECK(count == want);
    CHECK(dec.errors() == std::min(errors, 0xFFFFu));
  }
  uint8_t spd = fdp.ConsumeIntegral<uint8_t>();
  CHECK(countToDetents(count, spd) == -countToDetents(-count, spd));  // 正反转对称
}

void fuzzButton(FuzzInput& fdp) {
  uint16_t dc = fdp.ConsumeBool() ? 0 : fdp.ConsumeIntegralInRange<uint16_t>(1, 500);
  uint16_t lp = fdp.ConsumeIntegralInRange<uint16_t>(0, 2000);
  uint16_t rep = fdp.ConsumeIntegralInRange<uint16_t>(0, 300);
  ButtonLogic btn(fdp.ConsumeIntegralInRange<uint16_t>(0, 50), dc, lp, rep);
  uint32_t now = fdp.ConsumeIntegral<uint32_t>();
  bool down = false, longFired = false;
  bool heldAtReset = false;  // reset() 时按着：直到下一次 Pressed 都不报长按、连发、单击
  if (fdp.ConsumeBool()) {
    heldAtReset = fdp.ConsumeBool();
    btn.reset(heldAtReset, now);
    CHECK(btn.pressed() == heldAtReset);
    longFired = true;
  }
  // 同一条时间线顺带检查 Uptime：秒数只增不减，和 64 位累计的毫秒数相差不到 1 秒
  Uptime up;
  uint32_t s0 = up.update(now);
  uint64_t elapsed = 0;
  while (fdp.remaining_bytes() > 0) {
    uint32_t step =
        fdp.ConsumeBool() ? fdp.ConsumeIntegralInRange<uint32_t>(0, 400) : fdp.ConsumeIntegral<uint32_t>() >> 2;
    now += step;
    elapsed += step;
    uint32_t s = up.update(now);
    CHECK(s >= s0 && up.seconds() == s);
    CHECK(static_cast<uint64_t>(s - s0) * 1000 <= elapsed + 999);
    CHECK(elapsed < static_cast<uint64_t>(s - s0 + 1) * 1000 + 999);
    bool wasDown = btn.pressed();
    ButtonLogic::Event e = btn.update(fdp.ConsumeBool(), now);
    bool isDown = btn.pressed();
    switch (e) {
      case ButtonLogic::Pressed:
        CHECK(!wasDown && isDown);
        longFired = false;
        heldAtReset = false;
        break;
      case ButtonLogic::Released:
      case ButtonLogic::DoubleClick:
        CHECK(wasDown && !isDown);
        break;
      case ButtonLogic::Click:
        CHECK(!isDown);
        CHECK(!longFired);  // 长按之后松开不算单击
        break;
      case ButtonLogic::LongPress:
        CHECK(lp > 0 && isDown && !longFired);
        longFired = true;
        break;
      case ButtonLogic::Repeat:
        CHECK(rep > 0 && isDown && longFired && !heldAtReset);
        break;
      case ButtonLogic::None:
        CHECK(wasDown == isDown);  // 状态变化一定伴随事件
        break;
    }
    down = isDown;
  }
  (void)down;
}

}  // namespace

// 开关保护：和按 64 位时间独立写的参考模型逐步对照（起点任意，覆盖 millis() 回绕）
void fuzzSwitchGuard(FuzzInput& fdp) {
  const uint32_t minOn = fdp.ConsumeIntegralInRange<uint32_t>(0, 5000);
  const uint32_t minOff = fdp.ConsumeIntegralInRange<uint32_t>(0, 5000);
  const uint32_t maxOn = fdp.ConsumeBool() ? 0 : fdp.ConsumeIntegralInRange<uint32_t>(1, 10000);
  const uint32_t rest = fdp.ConsumeIntegralInRange<uint32_t>(0, 20000);
  const uint32_t start = fdp.ConsumeIntegral<uint32_t>();
  SwitchGuard g(minOn, minOff, maxOn, rest);

  // 参考模型：当前状态、开始时间（64 位，不回绕）、关着时要等多久
  bool on = false;
  bool free = true;  // 刚启动：不用等
  bool tripped = false;
  uint64_t since = 0, t = 0, need = 0;
  uint32_t trips = 0;
  auto offFor = [&](uint64_t wait, bool trip) {
    on = false;
    tripped = trip;
    since = t;
    need = wait;
    free = false;
  };
  for (int i = 0; i < 200 && fdp.remaining_bytes() > 0; ++i) {
    t += fdp.ConsumeIntegralInRange<uint32_t>(0, 4000);
    const uint32_t now = start + static_cast<uint32_t>(t);
    const uint8_t op = fdp.ConsumeIntegral<uint8_t>() % 8;
    if (op == 0) {
      g.forceOff(now);
      if (on) offFor(minOff, false);
    } else if (op == 1) {
      uint64_t left = on || free || t - since >= need ? 0 : need - (t - since);
      g.holdOff(now);
      if (on || left < minOff) offFor(minOff, false);
    } else {
      const bool want = op >= 5;  // 3/8 想关，3/8 想开
      const uint64_t elapsed = t - since;
      if (on) {
        if (!want && elapsed >= minOn) {
          offFor(minOff, false);
        } else if (maxOn != 0 && elapsed >= maxOn) {
          offFor(rest > minOff ? rest : minOff, true);
          ++trips;
        }
      } else if (want && (free || elapsed >= need)) {
        on = true;
        tripped = false;
        since = t;
      }
      CHECK(g.update(want, now) == on);
    }
    CHECK(g.isOn() == on);
    CHECK(g.tripped() == tripped);
    CHECK(g.trips() == trips);
    if (on && maxOn != 0) CHECK(t - since < maxOn);  // 开着的时间从不超过上限
    const uint64_t elapsed = t - since;
    const uint64_t wait =
        on ? (elapsed >= minOn ? 0 : minOn - elapsed) : (free || elapsed >= need ? 0 : need - elapsed);
    CHECK(g.waitMs(now) == wait);
  }
}

// 折线查表：随机的单调 x 表，结果落在相邻两点的 y 之间，超出两端取端点
void fuzzInterpolate(FuzzInput& fdp) {
  CurvePoint pts[8];
  const size_t n = fdp.ConsumeIntegralInRange<size_t>(1, 8);
  float x = fdp.ConsumeFloatingPointInRange<float>(-1000.0f, 1000.0f);
  for (size_t i = 0; i < n; ++i) {
    pts[i].x = x;
    pts[i].y = fdp.ConsumeFloatingPointInRange<float>(-1e4f, 1e4f);
    x += fdp.ConsumeBool() ? 0.0f : fdp.ConsumeFloatingPointInRange<float>(0.001f, 500.0f);  // 允许台阶
  }
  for (int k = 0; k < 16 && fdp.remaining_bytes() > 0; ++k) {
    const float q = fdp.ConsumeFloatingPointInRange<float>(-2000.0f, 4000.0f);
    const float y = interpolate(pts, n, q);
    CHECK(isfinite(y));
    if (q <= pts[0].x) {
      CHECK(y == pts[0].y);
    } else if (q > pts[n - 1].x) {
      CHECK(y == pts[n - 1].y);
    } else {
      size_t i = 1;
      while (q > pts[i].x) ++i;  // 第一个 x >= q 的点
      const float lo = std::min(pts[i - 1].y, pts[i].y), hi = std::max(pts[i - 1].y, pts[i].y);
      const float slack = 1e-3f * (fabsf(lo) + fabsf(hi) + 1.0f);
      CHECK(y >= lo - slack && y <= hi + slack);
    }
  }
  CHECK(isnan(interpolate(pts, n, NAN)));
}

// 音符播放器：任意时刻输出的频率等于按“从开始经过多久、落在哪个音”直接算出的结果（与调用间隔无关）
void fuzzTonePlayer(FuzzInput& fdp) {
  Note notes[6];
  const uint8_t n = fdp.ConsumeIntegralInRange<uint8_t>(1, 6);
  uint32_t cycle = 0;
  for (uint8_t i = 0; i < n; ++i) {
    notes[i].hz = fdp.ConsumeBool() ? 0 : fdp.ConsumeIntegralInRange<uint16_t>(1, 5000);
    notes[i].ms = fdp.ConsumeIntegralInRange<uint16_t>(0, 300);
    cycle += notes[i].ms;
  }
  const uint8_t repeat = fdp.ConsumeIntegralInRange<uint8_t>(0, 4);
  const uint32_t start = fdp.ConsumeIntegral<uint32_t>();
  auto expected = [&](uint64_t e) -> uint16_t {
    if (cycle == 0) return 0;
    if (repeat != 0 && e >= static_cast<uint64_t>(cycle) * repeat) return 0;
    uint64_t pos = e % cycle;
    for (uint8_t i = 0; i < n; ++i) {
      if (pos < notes[i].ms) return notes[i].hz;
      pos -= notes[i].ms;
    }
    return 0;
  };
  TonePlayer p;
  p.play(notes, n, start, repeat);
  uint64_t e = 0;
  uint16_t last = 0;
  bool first = true;
  for (int i = 0; i < 100 && fdp.remaining_bytes() > 0; ++i) {
    e +=
        fdp.ConsumeBool() ? fdp.ConsumeIntegralInRange<uint32_t>(0, 50) : fdp.ConsumeIntegralInRange<uint32_t>(0, 5000);
    const uint16_t want = expected(e);
    const bool changed = p.update(start + static_cast<uint32_t>(e));
    CHECK(p.hz() == want);
    CHECK(changed == (first || want != last));
    CHECK(p.playing() == (cycle != 0 && (repeat == 0 || e < static_cast<uint64_t>(cycle) * repeat)));
    last = want;
    first = false;
  }
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  if (size < 1) return 0;
  FuzzInput fdp(data + 1, size - 1);
  switch (data[0] % 11) {
    case 0:
      fuzzStepperTrip(fdp);
      break;
    case 1:
      fuzzStepperCommands(fdp);
      break;
    case 2:
      fuzzPid(fdp);
      break;
    case 3:
      fuzzFilters(fdp);
      break;
    case 4:
      fuzzMixing(fdp);
      break;
    case 5:
      fuzzDriveGoal(fdp);
      break;
    case 6:
      fuzzQuadrature(fdp);
      break;
    case 7:
      fuzzButton(fdp);
      break;
    case 8:
      fuzzSwitchGuard(fdp);
      break;
    case 9:
      fuzzInterpolate(fdp);
      break;
    default:
      fuzzTonePlayer(fdp);
      break;
  }
  return 0;
}
