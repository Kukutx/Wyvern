#pragma once
// PID 控制器：测速闭环、温控、舵机跟随等通用。
// - 微分作用在测量值上（不是误差），改设定值时输出不会突跳；
// - 积分项限幅在输出范围内，饱和时不会越积越多（抗积分饱和）；
// - dt 由调用方传入（秒），控制周期不固定也能用。
// 不依赖 Arduino，可在电脑上单测。

namespace wyvern {

class Pid {
 public:
  Pid(float kp, float ki, float kd, float outMin, float outMax) : kp_(kp), ki_(ki), kd_(kd) {
    setOutputLimits(outMin, outMax);
  }

  float update(float setpoint, float measured, float dtS) {
    if (!(dtS > 0.0f)) return out_;
    float err = setpoint - measured;
    integral_ = limit(integral_ + ki_ * err * dtS);
    float deriv = primed_ ? -(measured - lastMeasured_) / dtS : 0.0f;
    lastMeasured_ = measured;
    primed_ = true;
    out_ = limit(kp_ * err + integral_ + kd_ * deriv);
    return out_;
  }

  // 清空积分和微分历史；目标切换或电机重新起步时调用
  void reset(float integral = 0.0f) {
    integral_ = limit(integral);
    primed_ = false;
    out_ = 0.0f;
  }

  void setGains(float kp, float ki, float kd) {
    kp_ = kp;
    ki_ = ki;
    kd_ = kd;
  }

  void setOutputLimits(float outMin, float outMax) {
    if (outMin > outMax) {
      float t = outMin;
      outMin = outMax;
      outMax = t;
    }
    min_ = outMin;
    max_ = outMax;
    integral_ = limit(integral_);
    out_ = limit(out_);
  }

  float output() const { return out_; }
  float integral() const { return integral_; }

 private:
  float limit(float v) const { return v < min_ ? min_ : (v > max_ ? max_ : v); }

  float kp_, ki_, kd_;
  float min_ = 0.0f, max_ = 0.0f;
  float integral_ = 0.0f;
  float lastMeasured_ = 0.0f;
  float out_ = 0.0f;
  bool primed_ = false;
};

}  // namespace wyvern
