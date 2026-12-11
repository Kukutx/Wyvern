#pragma once
// 直流电机 H 桥驱动，两种常见接法：
//   - PWM + 方向（pwmDir）：TB6612FNG、L298N、BTS7960 半桥组合等。PWM 脚调速，IN1/IN2 决定方向，
//     两路 IN 同为高电平 = 短路刹车。
//   - 双输入（inIn）：DRV8833、L9110S、MX1508、TB67H450、DRV8871 等。两个输入脚都接 PWM，
//     一个调速、一个拉低决定方向，两路同为高 = 刹车。
//
// set(duty) 的 duty 为 -255..255，正数前进，0 为刹车（停得比滑行准）；coast() 为松开滑行。
// 电机装反时把 invert 设为 true，不用重新接线。

#include <Arduino.h>

#include "wyvern_pwm.h"

namespace wyvern {

class HBridgeMotor {
 public:
  enum Mode : uint8_t { PwmDir, InIn };

  static HBridgeMotor pwmDir(uint8_t pwmPin, uint8_t in1, uint8_t in2, bool invert = false) {
    return HBridgeMotor(PwmDir, pwmPin, in1, in2, invert);
  }

  static HBridgeMotor inIn(uint8_t in1, uint8_t in2, bool invert = false) {
    return HBridgeMotor(InIn, 0xFF, in1, in2, invert);
  }

  // freqHz 默认 20 kHz：超出人耳范围，电机不啸叫。AVR 等不支持设频率的平台忽略此参数。
  bool begin(uint32_t freqHz = 20000) {
    bool ok;
    if (mode_ == PwmDir) {
      pinMode(in1_, OUTPUT);
      pinMode(in2_, OUTPUT);
      ok = a_.begin(pwm_, freqHz, 8);
    } else {
      ok = a_.begin(in1_, freqHz, 8) && b_.begin(in2_, freqHz, 8);
    }
    brake();
    return ok;
  }

  void set(int duty) {
    if (invert_) duty = -duty;
    duty = duty < -255 ? -255 : (duty > 255 ? 255 : duty);
    duty_ = invert_ ? -duty : duty;
    if (duty == 0) {
      brakeRaw();
      return;
    }
    uint8_t mag = static_cast<uint8_t>(duty < 0 ? -duty : duty);
    // 先写 PWM 再切方向（双输入模式先拉低另一路），切换瞬间不会出现满占空比的反向脉冲
    if (mode_ == PwmDir) {
      a_.write8(mag);
      digitalWrite(in1_, duty > 0 ? HIGH : LOW);
      digitalWrite(in2_, duty > 0 ? LOW : HIGH);
    } else if (duty > 0) {
      b_.write8(0);
      a_.write8(mag);
    } else {
      a_.write8(0);
      b_.write8(mag);
    }
  }

  void brake() {
    duty_ = 0;
    brakeRaw();
  }

  // 松开：两路都断开，电机靠惯性滑行
  void coast() {
    duty_ = 0;
    if (mode_ == PwmDir) {
      digitalWrite(in1_, LOW);
      digitalWrite(in2_, LOW);
      a_.write8(0);
    } else {
      a_.write8(0);
      b_.write8(0);
    }
  }

  // 最近一次 set() 的值（未取反前）
  int duty() const { return duty_; }
  Mode mode() const { return mode_; }

 private:
  HBridgeMotor(Mode mode, uint8_t pwmPin, uint8_t in1, uint8_t in2, bool invert)
      : mode_(mode), pwm_(pwmPin), in1_(in1), in2_(in2), invert_(invert) {}

  // 短路刹车。PWM 也拉满：TB6612 在 IN1=IN2=高 时与 PWM 无关；L298N 需要使能脚为高才是刹车，否则是滑行。
  void brakeRaw() {
    if (mode_ == PwmDir) {
      digitalWrite(in1_, HIGH);
      digitalWrite(in2_, HIGH);
      a_.write8(255);
    } else {
      a_.write8(255);
      b_.write8(255);
    }
  }

  Mode mode_;
  uint8_t pwm_, in1_, in2_;
  bool invert_;
  int duty_ = 0;
  PwmOut a_, b_;
};

}  // namespace wyvern
