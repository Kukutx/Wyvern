#pragma once
// 继电器、水泵、加热器这类开关量负载的保护和输出。
//
//   wyvern::SwitchGuard pumpGuard(2000, 30000, 8000, 60000);  // 至少开 2 秒、关 30 秒，连续开满 8 秒强制停 1 分钟
//   wyvern::Relay pump(7, true);                              // 低电平触发的继电器模块
//   void setup() { pump.begin(); }
//   void loop() {
//     uint32_t now = millis();
//     if (tankEmpty()) pumpGuard.forceOff(now);              // 缺水：不等最短开启，马上关
//     bool want = soilIsDry() && !tankEmpty();               // 控制逻辑（比如 Hysteresis）只管“想不想开”
//     pump.set(pumpGuard.update(want, now));                 // 保护层决定实际开不开
//   }
//
// SwitchGuard 是纯逻辑（不依赖 Arduino，电脑上测试），规则：
//   - 最短开启 minOnMs：开了之后至少保持这么久才响应“关”，避免继电器触点和电机频繁启停。
//   - 最短关闭 minOffMs：关了之后至少等这么久才能再开（压缩机回油、水泵散热、负载放电）。
//   - 最长连续开启 maxOnMs（0 表示不限）：开满就强制关，不管调用方还想不想开，也不管最短开启。
//     这是传感器失灵时的兜底：湿度传感器脱落一直报“干”、温度探头掉出加热区一直报“冷”。
//     强制关闭后至少休息 restMs（小于 minOffMs 时按 minOffMs），然后调用方还想开就再开，trips() 加一。
//     调用方可以按 trips() 判断是不是一直在触发保护，报警或停机。
//   - forceOff()：急停、缺水、过温等情况立刻关，不受最短开启限制；之后照常遵守最短关闭。
//   - 刚启动时可以立刻打开。压缩机这类上电后也要先等一会的负载，在 setup() 里调用一次 holdOff(millis())。
//   - 时间由调用方传入，按无符号差值计算；update() 每轮调用，满足最短时间后锁存，millis() 回绕不影响。
//
// Relay 只管引脚电平：activeLow 为 true 时低电平吸合（常见的光耦继电器模块就是这样）。
// begin() 先写“关”的电平再切成输出（AVR 等平台），切换的瞬间不会吸合一下。
// 上电到 begin() 之间引脚是悬空的，要求上电绝对不动作的负载，在继电器输入端加上拉或下拉电阻。

#include <stdint.h>

namespace wyvern {

class SwitchGuard {
 public:
  SwitchGuard(uint32_t minOnMs, uint32_t minOffMs, uint32_t maxOnMs = 0, uint32_t restMs = 0)
      : minOn_(minOnMs), minOff_(minOffMs), maxOn_(maxOnMs), rest_(restMs) {}

  // 每轮调用。want：控制逻辑此刻想不想开；返回实际应该输出的状态
  bool update(bool want, uint32_t now) {
    uint32_t elapsed = now - since_;
    if (on_) {
      if (!held_ && elapsed >= minOn_) held_ = true;
      if (!want && held_) {
        enterOff(now, false);
      } else if (maxOn_ != 0 && elapsed >= maxOn_) {
        enterOff(now, true);
      }
    } else {
      if (!held_ && elapsed >= offNeed()) held_ = true;
      if (want && held_) {
        on_ = true;
        tripped_ = false;
        since_ = now;
        held_ = minOn_ == 0;
      }
    }
    return on_;
  }

  // 立刻关闭（急停、缺水、过温），不受最短开启限制，不算触发保护；之后照常遵守最短关闭。已经关着时什么也不改
  void forceOff(uint32_t now) {
    if (on_) enterOff(now, false);
  }

  // 关闭，并从 now 起重新计最短关闭（已经关着也重新计；正在休息、剩余时间更长时保持休息）。
  // 上电后要先等一会的负载在 setup() 里调用；缺水期间每轮调用，加水后还要再等最短关闭
  void holdOff(uint32_t now) {
    if (!on_ && waitMs(now) >= minOff_) return;
    on_ = false;
    tripped_ = false;
    since_ = now;
    held_ = minOff_ == 0;
  }

  // 回到刚启动的状态：关着、可以立刻打开、触发次数清零
  void reset() {
    on_ = false;
    tripped_ = false;
    held_ = true;
    since_ = 0;
    trips_ = 0;
  }

  // 运行中修改限制（比如从 ConfigTable 改了参数）；当前状态已经满足的最短时间不会重新计算
  void setLimits(uint32_t minOnMs, uint32_t minOffMs, uint32_t maxOnMs = 0, uint32_t restMs = 0) {
    minOn_ = minOnMs;
    minOff_ = minOffMs;
    maxOn_ = maxOnMs;
    rest_ = restMs;
  }

  bool isOn() const { return on_; }
  bool tripped() const { return tripped_; }  // 上一次关闭是因为开满了 maxOnMs（下次打开时清除）
  uint32_t trips() const { return trips_; }  // 累计触发保护的次数

  // 当前状态（开或关）持续了多久
  uint32_t stateMs(uint32_t now) const { return now - since_; }

  // 还要等多久才允许切换状态（开着时是离最短开启满足，关着时是离最短关闭或休息结束）；0 表示现在就可以
  uint32_t waitMs(uint32_t now) const {
    if (held_) return 0;
    uint32_t need = on_ ? minOn_ : offNeed();
    uint32_t elapsed = now - since_;
    return elapsed >= need ? 0 : need - elapsed;
  }

 private:
  uint32_t offNeed() const {
    if (!tripped_) return minOff_;
    return rest_ > minOff_ ? rest_ : minOff_;
  }

  void enterOff(uint32_t now, bool trip) {
    on_ = false;
    tripped_ = trip;
    if (trip && trips_ != 0xFFFFFFFFu) ++trips_;
    since_ = now;
    held_ = offNeed() == 0;
  }

  uint32_t minOn_;
  uint32_t minOff_;
  uint32_t maxOn_;
  uint32_t rest_;
  uint32_t since_ = 0;  // 当前状态开始的时间
  uint32_t trips_ = 0;
  bool on_ = false;
  bool held_ = true;  // 当前状态已经满足最短时间（刚启动时算满足）
  bool tripped_ = false;
};

}  // namespace wyvern

#if defined(ARDUINO)
#include <Arduino.h>

namespace wyvern {

class Relay {
 public:
  explicit Relay(uint8_t pin, bool activeLow = false) : pin_(pin), activeLow_(activeLow) {}

  // 设为输出并输出“关”
  void begin() {
#if !defined(ARDUINO_ARCH_ESP32)
    // 输入状态下先写电平（AVR 上高电平就是开上拉），再切成输出：切换的瞬间就是“关”的电平。
    // ESP32 核心 3.x 不允许对还不是输出的引脚写电平（会报错），那里直接切成输出再写，中间只有几微秒，继电器来不及动作
    write(false);
#endif
    pinMode(pin_, OUTPUT);
    write(false);
  }

  // 开或关（状态没变时不重复写引脚）
  void set(bool on) {
    if (on != on_) write(on);
  }

  bool isOn() const { return on_; }
  uint8_t pin() const { return pin_; }

 private:
  void write(bool on) {
    on_ = on;
    digitalWrite(pin_, on != activeLow_ ? HIGH : LOW);
  }

  uint8_t pin_;
  bool activeLow_;
  bool on_ = false;
};

}  // namespace wyvern

#endif  // ARDUINO
