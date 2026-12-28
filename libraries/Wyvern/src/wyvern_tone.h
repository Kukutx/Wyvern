#pragma once
// 蜂鸣器提示音：按键音、报警、开机曲，不用 delay()，主循环照常运行。
//
//   static const wyvern::Note kOk[] = {{1047, 80}, {0, 40}, {1568, 120}};  // 两声上扬：频率 Hz、时长 ms，0 Hz 是停顿
//   wyvern::Buzzer buzzer(8);           // 无源蜂鸣器（要外部给频率）；有源蜂鸣器写 Buzzer(8, false)
//   void setup() { buzzer.begin(); }
//   void loop() {
//     uint32_t now = millis();
//     if (keyPressed()) buzzer.beep(2000, 30, now);
//     if (unlocked()) buzzer.play(kOk, 3, now);
//     buzzer.update(now);               // 每轮调用，到点切换下一个音
//   }
//
// - 音符表要在播放期间一直有效（写成 static const 数组），播放器只保存指针。
// - 新的 play() / beep() 立刻打断正在放的；repeat 为 0 时一直循环，直到 stop()。
// - 无源蜂鸣器用核心的 tone() / noTone()。大部分核心同一时间只能在一个引脚上发 tone()；
//   AVR 的 tone() 占用定时器 2，Uno 的 3、11 号脚就不能再用 analogWrite()。
//   ESP32 核心 2.x 的 tone() 默认占 LEDC 通道 0，begin() 会从 PwmOut 的分配表里另找一个通道给它，互不冲突。
// - 有源蜂鸣器（通电就响，自带振荡）只看频率是不是 0：非 0 时引脚输出“响”的电平。
//
// TonePlayer 是纯逻辑（不依赖 Arduino，电脑上测试）：按时间推进音符，update() 返回“该输出的频率变了没有”。

#include <stdint.h>

namespace wyvern {

// 一个音：hz 为 0 表示停顿
struct Note {
  uint16_t hz;
  uint16_t ms;
};

class TonePlayer {
 public:
  // 从 now 开始播放 count 个音，放 repeat 遍（0 表示一直循环）
  void play(const Note* notes, uint8_t count, uint32_t now, uint8_t repeat = 1) {
    notes_ = notes;
    count_ = notes == nullptr ? 0 : count;
    repeat_ = repeat;
    loops_ = repeat == 0;
    index_ = 0;
    start_ = now;
    playing_ = count_ != 0;
    cycle_ = 0;
    for (uint8_t i = 0; i < count_; i++) cycle_ += notes_[i].ms;
    pending_ = true;  // 下一次 update() 一定报告变化（哪怕新旧频率相同，也要从头开始）
    skipEmpty(now);
  }

  void stop() {
    if (playing_ || hz_ != 0) pending_ = true;
    playing_ = false;
  }

  // 每轮调用。返回 true 表示要输出的频率变了，新频率用 hz() 取（0 为静音）
  bool update(uint32_t now) {
    if (playing_) {
      // 循环播放时很久没调用 update()：整段整段地跳过，不在这里空转
      if (loops_ && cycle_ != 0 && now - start_ >= 2 * cycle_) start_ += (now - start_) / cycle_ * cycle_ - cycle_;
      while (playing_ && now - start_ >= notes_[index_].ms) {
        start_ += notes_[index_].ms;  // 按理论时刻推进，不累积误差
        advance();
      }
    }
    uint16_t want = playing_ ? notes_[index_].hz : 0;
    if (!pending_ && want == hz_) return false;
    pending_ = false;
    hz_ = want;
    return true;
  }

  uint16_t hz() const { return hz_; }  // 最近一次 update() 给出的频率
  bool playing() const { return playing_; }

 private:
  void advance() {
    if (++index_ < count_) return;
    index_ = 0;
    if (loops_) return;
    if (--repeat_ == 0) playing_ = false;
  }

  // 跳过开头时长为 0 的音；全是 0 时长就不放
  void skipEmpty(uint32_t now) {
    uint16_t guard = 0;
    while (playing_ && notes_[index_].ms == 0) {
      advance();
      if (++guard > count_) playing_ = false;  // 循环播放、全是 0 时长
    }
    start_ = now;
  }

  const Note* notes_ = nullptr;
  uint32_t start_ = 0;  // 当前音开始的时刻
  uint32_t cycle_ = 0;  // 放一遍的总时长
  uint16_t hz_ = 0;
  uint8_t count_ = 0;
  uint8_t index_ = 0;
  uint8_t repeat_ = 0;
  bool loops_ = false;
  bool playing_ = false;
  bool pending_ = false;
};

}  // namespace wyvern

#if defined(ARDUINO)
#include <Arduino.h>

#include "wyvern_pwm.h"

namespace wyvern {

class Buzzer {
 public:
  // passive：无源蜂鸣器（用 tone() 给频率）；false 为有源蜂鸣器。activeLow 只对有源蜂鸣器有意义
  explicit Buzzer(uint8_t pin, bool passive = true, bool activeLow = false)
      : pin_(pin), passive_(passive), activeLow_(activeLow) {}

  void begin() {
    pinMode(pin_, OUTPUT);
#if defined(WYVERN_PWM_LEDC_V2)
    if (passive_) {
      // 核心 2.x 的 tone() 固定用 LEDC 通道 0，和 PwmOut 自动分配的第一个通道冲突：从分配表里另占一个
      for (uint8_t c = 0; c < 16; c += 2) {
        if (!(detail::ledcUsedChannels() & (1u << c))) {
          detail::ledcUsedChannels() = static_cast<uint16_t>(detail::ledcUsedChannels() | (1u << c));
          setToneChannel(c);
          break;
        }
      }
    }
#endif
    output(0);
  }

  // 响一声：hz 频率，ms 时长
  void beep(uint16_t hz, uint16_t ms, uint32_t now) {
    single_.hz = hz;
    single_.ms = ms;
    player_.play(&single_, 1, now);
    update(now);
  }

  // 放一段音符（数组要一直有效），repeat 为 0 时一直循环
  void play(const Note* notes, uint8_t count, uint32_t now, uint8_t repeat = 1) {
    player_.play(notes, count, now, repeat);
    update(now);
  }

  void stop() {
    player_.stop();
    if (player_.update(0)) output(player_.hz());
  }

  // 每轮调用
  void update(uint32_t now) {
    if (player_.update(now)) output(player_.hz());
  }

  bool playing() const { return player_.playing(); }
  TonePlayer& player() { return player_; }

 private:
  void output(uint16_t hz) {
    if (!passive_) {
      digitalWrite(pin_, (hz != 0) != activeLow_ ? HIGH : LOW);
      return;
    }
    if (hz != 0) {
      tone(pin_, hz);
      toning_ = true;
    } else if (toning_) {
      noTone(pin_);  // 只在确实发过声时调用：ESP32 对没在发声的引脚调用会打印错误
      toning_ = false;
    }
  }

  TonePlayer player_;
  Note single_ = {0, 0};
  uint8_t pin_;
  bool passive_;
  bool activeLow_;
  bool toning_ = false;
};

}  // namespace wyvern

#endif  // ARDUINO
