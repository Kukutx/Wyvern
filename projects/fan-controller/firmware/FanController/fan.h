#pragma once
// 风扇控制的纯逻辑：NTC 热敏电阻换算温度、温度曲线、低温停转和启动冲击、降速限速、转速计算、堵转检测。
// 不依赖 Arduino.h，可以在电脑上做单元测试（pio test -e native）。

#include <math.h>
#include <stddef.h>
#include <stdint.h>

namespace fan {

// ---------- NTC 热敏电阻 ----------
// 分压接法：3.3V ── 固定电阻 ── ADC 引脚 ── NTC ── GND
struct Ntc {
  float seriesOhm;  // 固定电阻阻值
  float r25Ohm;     // NTC 在 25 °C 时的阻值
  float beta;       // NTC 的 B 值（规格书上的 B25/50 或 B25/85）
};

const float kMinValidC = -40.0f;
const float kMaxValidC = 150.0f;

// raw 是 0..adcMax 的 ADC 读数，返回摄氏度。读数贴近两端（NTC 开路或短路）、
// 或者换算结果超出 -40..150 °C 时返回 NAN，调用方按传感器故障处理。
inline float ntcCelsius(uint32_t raw, uint32_t adcMax, const Ntc& n) {
  const uint32_t margin = adcMax / 100 + 1;  // 两端各留 1%
  if (adcMax < 2 * margin + 1 || raw <= margin || raw >= adcMax - margin) return NAN;
  if (!(n.seriesOhm > 0.0f) || !(n.r25Ohm > 0.0f) || !(n.beta > 0.0f)) return NAN;
  const float r = n.seriesOhm * static_cast<float>(raw) / static_cast<float>(adcMax - raw);
  const float invT = 1.0f / 298.15f + logf(r / n.r25Ohm) / n.beta;  // Beta 公式
  const float c = 1.0f / invT - 273.15f;
  if (!(c >= kMinValidC && c <= kMaxValidC)) return NAN;
  return c;
}

// ---------- 温度曲线 ----------
// 2 到 kMaxPoints 个点，温度严格递增，占空比不减。两点之间线性插值，两端之外取端点值。
const size_t kMaxPoints = 6;
const int kMinCurveC = -20;
const int kMaxCurveC = 120;
const uint8_t kMaxMinDuty = 60;  // 最低占空比再高就没有调速的意义了

struct Point {
  int8_t tempC;
  uint8_t duty;  // 0..100 %
};

struct Curve {
  uint8_t count;
  Point pts[kMaxPoints];
};

inline bool validCurve(const Curve& c) {
  if (c.count < 2 || c.count > kMaxPoints) return false;
  for (size_t i = 0; i < c.count; ++i) {
    const Point& p = c.pts[i];
    if (p.tempC < kMinCurveC || p.tempC > kMaxCurveC || p.duty > 100) return false;
    if (i > 0 && (p.tempC <= c.pts[i - 1].tempC || p.duty < c.pts[i - 1].duty)) return false;
  }
  return true;
}

// 曲线在 tempC 处的占空比（四舍五入到整数 %）。曲线无效或温度是 NAN 时返回 100，宁可吵也不能热。
inline uint8_t curveDuty(const Curve& c, float tempC) {
  if (!validCurve(c) || isnan(tempC)) return 100;
  if (tempC <= c.pts[0].tempC) return c.pts[0].duty;
  for (size_t i = 1; i < c.count; ++i) {
    const Point& a = c.pts[i - 1];
    const Point& b = c.pts[i];
    if (tempC <= b.tempC) {
      const float t = (tempC - static_cast<float>(a.tempC)) / static_cast<float>(b.tempC - a.tempC);
      const float d = static_cast<float>(a.duty) + t * static_cast<float>(b.duty - a.duty);
      return static_cast<uint8_t>(d + 0.5f);
    }
  }
  return c.pts[c.count - 1].duty;
}

// ---------- 转速 ----------
// windowMs 毫秒内数到 pulses 个脉冲，换算成每分钟转数。普通 PC 风扇每转 2 个脉冲。
inline uint16_t rpmFromPulses(uint32_t pulses, uint32_t windowMs, uint8_t pulsesPerRev) {
  if (windowMs == 0 || pulsesPerRev == 0) return 0;
  const uint64_t rpm = static_cast<uint64_t>(pulses) * 60000ULL / (static_cast<uint64_t>(windowMs) * pulsesPerRev);
  return rpm > 0xFFFFu ? static_cast<uint16_t>(0xFFFFu) : static_cast<uint16_t>(rpm);
}

// 测速脉冲去毛刺：和上一个有效脉冲间隔不到 minGapUs 的当成干扰（PWM 串扰、触点抖动）。
// 在中断里调用；micros() 约 71 分钟回绕一次，按差值比较不受影响。
class PulseFilter {
 public:
  bool accept(uint32_t nowUs, uint32_t minGapUs) {
    if (seen_ && nowUs - lastUs_ < minGapUs) return false;
    seen_ = true;
    lastUs_ = nowUs;
    return true;
  }

 private:
  uint32_t lastUs_ = 0;
  bool seen_ = false;
};

// ---------- 控制器 ----------
struct Policy {
  uint8_t minDuty;        // 风扇能稳定转动的最低占空比；自动模式下转着时不低于它
  bool allowStop;         // 低温时停转（风扇要支持 0% 停转，很多 PC 风扇 0% 时仍以最低速转）
  float stopBelowC;       // 转着时低于这个温度停转
  float startAboveC;      // 停转后高于这个温度才重新启动，和 stopBelowC 之间是迟滞区
  uint32_t kickMs;        // 从停转启动时先全速转这么久，克服静摩擦；0 = 不冲击
  uint32_t fallStepMs;    // 降速时每隔这么久最多降 1%，免得温度一抖转速就跟着忽高忽低；0 = 不限
  uint16_t stallRpm;      // 转速低于它算没转；0 = 不检测堵转（没接测速线时）
  uint32_t spinUpMs;      // 进入运转后这么久之内不判堵转，给风扇加速的时间
  uint32_t stallMs;       // 转速持续过低这么久判为堵转
};

enum class State : uint8_t { Stopped, Kick, Running };

const int16_t kAuto = -1;

class Controller {
 public:
  Controller(const Curve& curve, const Policy& policy) : curve_(curve), policy_(policy) {}

  void setCurve(const Curve& c) { curve_ = c; }
  const Curve& curve() const { return curve_; }
  void setMinDuty(uint8_t d) { policy_.minDuty = d > kMaxMinDuty ? kMaxMinDuty : d; }
  const Policy& policy() const { return policy_; }

  // 每次采样调用一次。tempC 为 NAN 表示传感器故障；rpm 是最近一次测得的转速；
  // manual 为 kAuto 时按曲线自动调速，0..100 时固定占空比（调试用，不受曲线和最低占空比约束）。
  // 返回要输出的占空比 0..100。
  uint8_t update(uint32_t now, float tempC, uint16_t rpm, int16_t manual) {
    const uint32_t dt = started_ ? now - lastMs_ : 0;
    started_ = true;
    lastMs_ = now;

    const bool isManual = manual >= 0;
    sensorFault_ = isnan(tempC);

    // 1. 要不要转、目标占空比
    bool wantRun = true;
    uint8_t target = 100;
    if (isManual) {
      target = manual > 100 ? 100 : static_cast<uint8_t>(manual);
      wantRun = target > 0;
    } else if (!sensorFault_) {
      target = curveDuty(curve_, tempC);
      if (target < policy_.minDuty) target = policy_.minDuty;
      if (policy_.allowStop) {
        wantRun = state_ == State::Stopped ? tempC >= policy_.startAboveC : tempC >= policy_.stopBelowC;
      }
    }  // 传感器故障：全速
    if (!isManual && stalled_) {  // 自动模式下堵转：全速，尽量把风扇带起来
      target = 100;
      wantRun = true;
    }

    // 2. 状态
    if (!wantRun) {
      state_ = State::Stopped;
      duty_ = 0;
      stateMs_ = 0;
      lowMs_ = 0;
      stalled_ = false;
      fallAccMs_ = 0;
      return duty_;
    }
    if (state_ == State::Stopped) {
      state_ = State::Kick;
      stateMs_ = 0;
    } else {
      stateMs_ = addSat(stateMs_, dt);
    }
    if (state_ == State::Kick && stateMs_ >= policy_.kickMs) {
      state_ = State::Running;
      stateMs_ = 0;
      duty_ = target;  // 冲击结束直接到目标，不走降速限速
      fallAccMs_ = 0;
    }

    // 3. 占空比
    if (state_ == State::Kick) {
      duty_ = 100;
    } else if (target >= duty_ || policy_.fallStepMs == 0 || isManual) {
      duty_ = target;
      fallAccMs_ = 0;
    } else {
      fallAccMs_ = addSat(fallAccMs_, dt);
      const uint32_t steps = fallAccMs_ / policy_.fallStepMs;
      fallAccMs_ %= policy_.fallStepMs;
      const uint32_t gap = static_cast<uint32_t>(duty_ - target);  // 这里 duty_ > target
      duty_ = gap <= steps ? target : static_cast<uint8_t>(duty_ - steps);
    }

    // 4. 堵转检测：只在运转且过了加速时间之后
    if (state_ == State::Running && policy_.stallRpm > 0 && duty_ > 0 && stateMs_ >= policy_.spinUpMs) {
      if (rpm < policy_.stallRpm) {
        lowMs_ = addSat(lowMs_, dt);
        if (lowMs_ >= policy_.stallMs) stalled_ = true;
      } else {
        lowMs_ = 0;
        stalled_ = false;
      }
    } else if (state_ != State::Running) {
      lowMs_ = 0;
    }
    return duty_;
  }

  uint8_t duty() const { return duty_; }
  State state() const { return state_; }
  bool sensorFault() const { return sensorFault_; }
  bool stalled() const { return stalled_; }

 private:
  static uint32_t addSat(uint32_t a, uint32_t b) { return (a > 0xFFFFFFFFu - b) ? 0xFFFFFFFFu : a + b; }

  Curve curve_;
  Policy policy_;
  State state_ = State::Stopped;
  uint8_t duty_ = 0;
  uint32_t lastMs_ = 0;
  uint32_t stateMs_ = 0;   // 进入当前状态以来的毫秒
  uint32_t lowMs_ = 0;     // 转速持续过低的毫秒
  uint32_t fallAccMs_ = 0;
  bool started_ = false;
  bool sensorFault_ = false;
  bool stalled_ = false;
};

inline const char* stateName(State s) {
  switch (s) {
    case State::Kick:
      return "kick";
    case State::Running:
      return "running";
    case State::Stopped:
    default:
      return "stopped";
  }
}

}  // namespace fan
