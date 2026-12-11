#pragma once
// 步进电机：非阻塞，梯形加减速，走到目标位置正好停下。
//
// StepPlanner 是纯逻辑：给它目标位置、最高速度、加速度，反复调用 poll(micros())，
// 它告诉你此刻要不要走一步、往哪边走。可在电脑上测试，也可以接任何驱动方式。
// Stepper 在它外面包了两种常见接法：
//   - step/dir 驱动板（A4988、DRV8825、TMC2208 等）：Stepper::stepDir(STEP, DIR, EN)
//   - 四线单极（28BYJ-48 + ULN2003）：Stepper::fourWire(IN1, IN2, IN3, IN4)，默认半步，一圈约 4096 步
//
//   wyvern::Stepper motor = wyvern::Stepper::fourWire(8, 9, 10, 11);
//   void setup() { motor.begin(); motor.setMaxSpeed(800); motor.setAcceleration(1500); motor.moveTo(4096); }
//   void loop() { motor.run(micros()); }  // loop 里不要有 delay，否则步子会被拖慢
//
// 速度规划：每走一步，速度平方增减 2a（匀加速运动 v² = v0² + 2as，s 以步为单位），
// 剩余步数不超过刹车距离 v²/2a 时开始减速。加速度为 0 表示不加减速，直接以最高速度起停。

#include <math.h>
#include <stdint.h>

namespace wyvern {

class StepPlanner {
 public:
  // 最高速度（步/秒），限制在 0.001~1000000；不大于 0 或 NaN 时取 1
  void setMaxSpeed(float stepsPerSec) {
    // 步距 1000000 / 速度 要放进 32 位微秒数
    maxSpeed_ = stepsPerSec > 0.0f ? (stepsPerSec < 0.001f ? 0.001f : (stepsPerSec > 1e6f ? 1e6f : stepsPerSec)) : 1.0f;
  }
  // 加速度（步/秒²），0 = 不加减速
  void setAcceleration(float stepsPerSec2) { accel_ = stepsPerSec2 > 0.0f ? stepsPerSec2 : 0.0f; }

  void moveTo(long target) { target_ = target; }
  void move(long delta) { target_ = pos_ + delta; }

  // 按当前加速度减速停下（不是急停）；没设加速度时立即停
  void stop() {
    if (speed_ == 0.0f) {
      target_ = pos_;
      return;
    }
    float d = accel_ > 0.0f ? ceilf(speed_ * speed_ / (2.0f * accel_)) : 0.0f;
    long dist = d < 1e9f ? static_cast<long>(d) : 1000000000L;  // 加速度极小时刹车距离可能超出 long
    target_ = pos_ + (speed_ > 0.0f ? dist : -dist);
  }

  // 急停：立刻停在当前位置，不减速（限位开关触发时用）。步进电机高速时急停可能丢步
  void halt() {
    target_ = pos_;
    speed_ = 0.0f;
    waiting_ = false;
  }

  // 重新定义当前位置（例如回零后设为 0），速度清零
  void setPosition(long position) {
    pos_ = target_ = position;
    speed_ = 0.0f;
    waiting_ = false;
  }

  long position() const { return pos_; }
  long target() const { return target_; }
  long distanceToGo() const { return target_ - pos_; }
  // 当前速度（步/秒），正数表示位置增大的方向
  float speed() const { return speed_; }
  bool running() const { return pos_ != target_ || speed_ != 0.0f; }

  // 每次 loop() 调用，传 micros()。需要走一步时返回 +1 或 -1（已计入 position()），否则返回 0
  int8_t poll(uint32_t nowUs) {
    if (speed_ == 0.0f) {
      if (pos_ == target_) return 0;
      // 从静止起步：反向前至少停顿一个起步间隔，避免瞬间换向
      if (waiting_ && nowUs - lastUs_ < intervalUs_) return 0;
      waiting_ = false;
      lastUs_ = nowUs;
      return step(target_ > pos_ ? 1 : -1);
    }
    uint32_t elapsed = nowUs - lastUs_;
    if (elapsed < intervalUs_) return 0;
    // 按计划时间推进，抖动不会累积；落后超过一个周期（loop 被卡住）就从现在重新算
    lastUs_ = elapsed >= 2u * intervalUs_ ? nowUs : lastUs_ + intervalUs_;
    return step(speed_ > 0.0f ? 1 : -1);
  }

 protected:
  // 速度清零但保留目标：下次 poll 从静止重新加速出发（Stepper 断电时用）
  void pause() {
    speed_ = 0.0f;
    waiting_ = false;
  }

 private:
  int8_t step(int8_t dir) {
    pos_ += dir;
    float v = fabsf(speed_);
    long remaining = (target_ - pos_) * dir;  // 沿当前方向还要走多少步；负数表示目标在身后
    float next;
    if (remaining == 0) {
      next = 0.0f;
    } else if (accel_ <= 0.0f) {
      next = remaining > 0 ? maxSpeed_ : 0.0f;
    } else if (remaining < 0 || static_cast<float>(remaining) <= v * v / (2.0f * accel_)) {
      float v2 = v * v - 2.0f * accel_;
      next = v2 > 0.0f ? sqrtf(v2) : 0.0f;
      // 减到起步速度以下时：还没到目标就按起步速度走完最后几步（否则 v² 只剩一点点时，
      // 下一步要等几十秒）；目标在身后就直接停下，等一个起步间隔再反向
      if (next < startSpeed()) next = remaining > 0 ? startSpeed() : 0.0f;
    } else if (v > maxSpeed_) {  // 最高速度被调低了：按加速度降下来
      float v2 = v * v - 2.0f * accel_;
      next = v2 > maxSpeed_ * maxSpeed_ ? sqrtf(v2) : maxSpeed_;
    } else {
      next = sqrtf(v * v + 2.0f * accel_);
      if (next > maxSpeed_) next = maxSpeed_;
    }
    if (next > 0.0f) {
      speed_ = dir > 0 ? next : -next;
      intervalUs_ = static_cast<uint32_t>(1000000.0f / next);
    } else {
      speed_ = 0.0f;
      waiting_ = true;  // 还没到目标（目标在身后或被改了）时，等一个起步间隔再出发
      intervalUs_ = startIntervalUs();
    }
    return dir;
  }

  // 起步速度：从静止走一步后的速度 √(2a)，不超过最高速度
  float startSpeed() const {
    float v0 = accel_ > 0.0f ? sqrtf(2.0f * accel_) : maxSpeed_;
    return v0 < maxSpeed_ ? v0 : maxSpeed_;
  }

  uint32_t startIntervalUs() const { return static_cast<uint32_t>(1000000.0f / startSpeed()); }

  long pos_ = 0;
  long target_ = 0;
  float speed_ = 0.0f;
  float maxSpeed_ = 500.0f;
  float accel_ = 1000.0f;
  uint32_t lastUs_ = 0;
  uint32_t intervalUs_ = 0;
  bool waiting_ = false;
};

}  // namespace wyvern

#if defined(ARDUINO)
#include <Arduino.h>

namespace wyvern {

class Stepper : public StepPlanner {
 public:
  enum Mode : uint8_t { StepDir, FourWireHalf, FourWireFull };

  // enablePin：A4988 / DRV8825 的 EN 脚（低电平使能），没接写 0xFF；invertDir：方向反了改成 true
  static Stepper stepDir(uint8_t stepPin, uint8_t dirPin, uint8_t enablePin = 0xFF, bool invertDir = false) {
    return Stepper(StepDir, stepPin, dirPin, enablePin, invertDir ? 1 : 0);  // step/dir 模式下 p_[3] 存方向是否取反
  }

  // ULN2003 的 IN1~IN4 依次接这四个引脚；halfStep 为 false 时用双相整步（力矩大、步数减半）
  static Stepper fourWire(uint8_t in1, uint8_t in2, uint8_t in3, uint8_t in4, bool halfStep = true) {
    return Stepper(halfStep ? FourWireHalf : FourWireFull, in1, in2, in3, in4);
  }

  void begin() {
    if (mode_ == StepDir) {
      pinMode(p_[0], OUTPUT);
      pinMode(p_[1], OUTPUT);
      digitalWrite(p_[0], LOW);
      digitalWrite(p_[1], LOW);
      lastDirHigh_ = false;
      if (p_[2] != 0xFF) pinMode(p_[2], OUTPUT);
    } else {
      for (uint8_t i = 0; i < 4; i++) pinMode(p_[i], OUTPUT);
    }
    enable(true);
  }

  // 走一步时返回 true。断电期间不走步、位置不变，重新上电后从静止加速继续走向目标
  bool run(uint32_t nowUs) {
    if (!enabled_) return false;
    int8_t dir = poll(nowUs);
    if (dir == 0) return false;
    output(dir);
    return true;
  }

  // 断电：step/dir 拉高 EN（驱动板释放电机）；四线把四个线圈都关掉。不动时断电省电、电机不发烫，但不保持位置
  void enable(bool on) {
    if (!on) pause();
    enabled_ = on;
    if (mode_ == StepDir) {
      if (p_[2] != 0xFF) digitalWrite(p_[2], on ? LOW : HIGH);
    } else {
      writeCoils(on ? phaseMask() : 0);
    }
  }

  Mode mode() const { return mode_; }

 private:
  Stepper(Mode mode, uint8_t a, uint8_t b, uint8_t c, uint8_t d) : mode_(mode) {
    p_[0] = a;
    p_[1] = b;
    p_[2] = c;
    p_[3] = d;
  }

  void output(int8_t dir) {
    if (mode_ == StepDir) {
      bool high = (dir > 0) != (p_[3] != 0);
      if (high != lastDirHigh_) {
        digitalWrite(p_[1], high ? HIGH : LOW);
        lastDirHigh_ = high;
        delayMicroseconds(1);  // DIR 到 STEP 的建立时间：A4988 200ns、DRV8825 650ns
      }
      digitalWrite(p_[0], HIGH);
      delayMicroseconds(3);  // 脉宽：A4988 至少 1µs，DRV8825 至少 1.9µs
      digitalWrite(p_[0], LOW);
    } else if (enabled_) {
      writeCoils(phaseMask());
    }
  }

  // 当前位置对应的线圈组合，bit0 = IN1
  uint8_t phaseMask() const {
    static const uint8_t kHalf[8] = {0x1, 0x3, 0x2, 0x6, 0x4, 0xC, 0x8, 0x9};
    static const uint8_t kFull[4] = {0x3, 0x6, 0xC, 0x9};
    long p = position();
    if (mode_ == FourWireHalf) return kHalf[static_cast<uint8_t>(((p % 8) + 8) % 8)];
    return kFull[static_cast<uint8_t>(((p % 4) + 4) % 4)];
  }

  void writeCoils(uint8_t mask) {
    for (uint8_t i = 0; i < 4; i++) digitalWrite(p_[i], (mask >> i) & 1u ? HIGH : LOW);
  }

  Mode mode_;
  uint8_t p_[4];
  bool enabled_ = false;
  bool lastDirHigh_ = false;
};

}  // namespace wyvern
#endif
