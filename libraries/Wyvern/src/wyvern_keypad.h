#pragma once
// 矩阵键盘：4×4、3×4 薄膜键盘或自己焊的按键矩阵。逐行扫描、消抖，按下和松开都排进事件队列，不会漏键。
//
//   const uint8_t kRows[] = {9, 8, 7, 6};
//   const uint8_t kCols[] = {5, 4, 3};
//   wyvern::Keypad<4, 3> keypad(kRows, kCols, "123456789*0#");  // 键位按行排列
//
//   void setup() { keypad.begin(); }
//   void loop() {
//     keypad.update(millis());
//     while (char k = keypad.getKey()) Serial.println(k);  // 只取按下
//   }
//
// - 扫描时只有当前一行输出低电平，其余行是高阻输入，列用内部上拉；同一列同时按两个键也不会让两个输出脚短路。
// - 消抖按整帧做：整个矩阵连续 debounceMs 没有变化才确认，适合手按的键盘；内存只要每行 4 个字节。
// - 没有二极管的矩阵同时按下“成矩形”的三个键时，第四个角会被误读为按下（鬼键），这是电路决定的；
//   需要组合键就给每个键串二极管。
// - KeyMatrixLogic 只做消抖和事件，不碰引脚，可在电脑上测试，也能接 74HC165、I2C 扩展芯片读来的矩阵。

#include <stdint.h>

#include "wyvern_queue.h"

namespace wyvern {

struct KeyEvent {
  uint8_t row;
  uint8_t col;
  bool down;  // true 按下，false 松开
};

template <uint8_t Rows, uint8_t Cols>
class KeyMatrixLogic {
  static_assert(Rows >= 1 && Rows <= 16, "行数 1..16");
  static_assert(Cols >= 1 && Cols <= 16, "列数 1..16（每行用 16 位表示）");

 public:
  explicit KeyMatrixLogic(uint16_t debounceMs = 10) : debounceMs_(debounceMs) { clear(); }

  void setDebounce(uint16_t ms) { debounceMs_ = ms; }

  // 喂入一整帧扫描结果：rows[r] 的第 c 位为 1 表示 (r, c) 按下（超出列数的位忽略）。
  // 这次确认了新的按键变化时返回 true，事件已经排进队列
  bool update(const uint16_t* rows, uint32_t now) {
    bool changed = false;
    for (uint8_t r = 0; r < Rows; r++) {
      uint16_t bits = static_cast<uint16_t>(rows[r] & kColMask);
      if (bits != raw_[r]) {
        raw_[r] = bits;
        changed = true;
      }
    }
    if (changed) {
      since_ = now;
      settling_ = true;
      return false;
    }
    if (!settling_ || now - since_ < debounceMs_) return false;
    settling_ = false;
    bool any = false;
    for (uint8_t r = 0; r < Rows; r++) {
      uint16_t diff = static_cast<uint16_t>(raw_[r] ^ stable_[r]);
      if (!diff) continue;
      for (uint8_t c = 0; c < Cols; c++) {
        uint16_t bit = static_cast<uint16_t>(1u << c);
        if (diff & bit) events_.push(KeyEvent{r, c, (raw_[r] & bit) != 0});
      }
      stable_[r] = raw_[r];
      any = true;
    }
    return any;
  }

  // 消抖后的状态
  bool isPressed(uint8_t row, uint8_t col) const {
    return row < Rows && col < Cols && (stable_[row] & (1u << col)) != 0;
  }

  uint8_t pressedCount() const {
    uint8_t n = 0;
    for (uint8_t r = 0; r < Rows; r++) {
      for (uint16_t bits = stable_[r]; bits; bits = static_cast<uint16_t>(bits & (bits - 1u))) n++;
    }
    return n;
  }

  // 按发生顺序取事件；没有时返回 false
  bool nextEvent(KeyEvent& e) { return events_.pop(e); }
  uint8_t pending() const { return events_.size(); }
  // 队列满时丢掉的事件数（读后清零）
  uint8_t takeDropped() { return events_.takeDropped(); }

  // 忘掉所有状态和事件（比如从睡眠醒来后）
  void clear() {
    for (uint8_t r = 0; r < Rows; r++) raw_[r] = stable_[r] = 0;
    since_ = 0;
    settling_ = false;
    events_.clear();
    events_.takeDropped();
  }

  static constexpr uint8_t rows() { return Rows; }
  static constexpr uint8_t cols() { return Cols; }

 private:
  static constexpr uint16_t kColMask = static_cast<uint16_t>((1ul << Cols) - 1u);

  uint16_t raw_[Rows];
  uint16_t stable_[Rows];
  uint32_t since_;
  bool settling_;
  uint16_t debounceMs_;
  IsrQueue<KeyEvent, 16> events_;
};

}  // namespace wyvern

#if defined(ARDUINO)
#include <Arduino.h>

namespace wyvern {

template <uint8_t Rows, uint8_t Cols>
class Keypad {
 public:
  // keymap：Rows×Cols 个字符，按行排列；不需要字符时传 nullptr，用 nextEvent() 取行列号
  Keypad(const uint8_t (&rowPins)[Rows], const uint8_t (&colPins)[Cols], const char* keymap = nullptr,
         uint16_t debounceMs = 10)
      : keymap_(keymap), logic_(debounceMs) {
    for (uint8_t r = 0; r < Rows; r++) rowPins_[r] = rowPins[r];
    for (uint8_t c = 0; c < Cols; c++) colPins_[c] = colPins[c];
  }

  void begin() {
    for (uint8_t r = 0; r < Rows; r++) pinMode(rowPins_[r], INPUT);
    for (uint8_t c = 0; c < Cols; c++) pinMode(colPins_[c], INPUT_PULLUP);
  }

  // 扫描一遍矩阵（每次 loop 调用）；确认了新的按键变化时返回 true
  bool update(uint32_t now) {
    uint16_t frame[Rows];
    for (uint8_t r = 0; r < Rows; r++) {
      pinMode(rowPins_[r], OUTPUT);
      digitalWrite(rowPins_[r], LOW);
      delayMicroseconds(kSettleUs);  // 等列线经上拉电阻和线路电容稳定下来
      uint16_t bits = 0;
      for (uint8_t c = 0; c < Cols; c++) {
        if (digitalRead(colPins_[c]) == LOW) bits = static_cast<uint16_t>(bits | (1u << c));
      }
      pinMode(rowPins_[r], INPUT);
      frame[r] = bits;
    }
    return logic_.update(frame, now);
  }

  // 下一个按下的键对应的字符（松开事件跳过）；没有时返回 0。构造时没给 keymap 也返回 0
  char getKey() {
    KeyEvent e;
    while (logic_.nextEvent(e)) {
      if (e.down) return keyAt(e.row, e.col);
    }
    return 0;
  }

  bool nextEvent(KeyEvent& e) { return logic_.nextEvent(e); }

  char keyAt(uint8_t row, uint8_t col) const {
    return keymap_ && row < Rows && col < Cols ? keymap_[row * Cols + col] : 0;
  }

  // 这个字符对应的键现在是否按着（需要 keymap）
  bool isPressed(char key) const {
    for (uint8_t r = 0; r < Rows; r++) {
      for (uint8_t c = 0; c < Cols; c++) {
        if (keyAt(r, c) == key && logic_.isPressed(r, c)) return true;
      }
    }
    return false;
  }

  KeyMatrixLogic<Rows, Cols>& logic() { return logic_; }
  const KeyMatrixLogic<Rows, Cols>& logic() const { return logic_; }

 private:
  static const unsigned kSettleUs = 5;

  uint8_t rowPins_[Rows];
  uint8_t colPins_[Cols];
  const char* keymap_;
  KeyMatrixLogic<Rows, Cols> logic_;
};

}  // namespace wyvern
#endif
