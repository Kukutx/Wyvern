#pragma once
// 宏键盘的纯逻辑：按键消抖、短按 / 长按判断、动作描述。不依赖 Arduino，可在电脑上测试。
// 真正发给电脑的部分（USB 键盘）在 Macropad.ino 里，通过 Sink 接口接进来。

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

namespace pad {

// 修饰键，可以组合：kCtrl | kShift
const uint8_t kCtrl = 0x01;
const uint8_t kShift = 0x02;
const uint8_t kAlt = 0x04;
const uint8_t kGui = 0x08;  // Windows 键 / macOS 的 Command

enum class Kind : uint8_t { None, Combo, Text, Media };

// 一个动作：组合键（修饰键 + 一个键）、一段文字、或一个媒体键。
// key 用 Keyboard 库的键码：可打印字符直接写 'c'，功能键写 KEY_F13 这类常量。
struct Action {
  Kind kind;
  uint8_t mods;
  uint8_t key;
  uint16_t media;  // USB Consumer 用法码，如 KEY_VOLUME_INCREMENT
  const char* text;
};

inline Action none() { return Action{Kind::None, 0, 0, 0, nullptr}; }
inline Action combo(uint8_t mods, uint8_t key) { return Action{Kind::Combo, mods, key, 0, nullptr}; }
inline Action key(uint8_t k) { return combo(0, k); }
inline Action text(const char* s) { return Action{Kind::Text, 0, 0, 0, s}; }
inline Action media(uint16_t code) { return Action{Kind::Media, 0, 0, code, nullptr}; }

// 每个键的配置：短按做 tap；hold 不为 None 时，按住超过长按时间改做 hold。
struct KeyDef {
  uint8_t pin;
  const char* label;  // 键帽上写的字，串口里显示
  Action tap;
  Action hold;
};

enum class Event : uint8_t { None, Tap, Hold };

// 单个按键的状态机。pressed 是“读到按下”（已经换算好上拉 / 下拉），每次 loop 调用 update。
//   - 消抖：电平稳定 debounceMs 才算数；
//   - 没有长按动作的键：一按下就执行 tap，手感最快；
//   - 有长按动作的键：松开时还没到 holdMs 就执行 tap，按住到 holdMs 执行一次 hold，松开后不再执行 tap。
// 返回这次要执行哪个动作（最多一个）。计时只比较经过的时间，millis() 回绕不影响。
class KeyMachine {
 public:
  Event update(uint32_t now, bool pressed, const KeyDef& def, uint32_t debounceMs, uint32_t holdMs) {
    if (pressed != raw_) {  // 电平变了：重新开始计消抖时间
      raw_ = pressed;
      rawSince_ = now;
    }
    if (raw_ != stable_ && now - rawSince_ >= debounceMs) {
      stable_ = raw_;
      if (stable_) {
        downSince_ = now;
        holdDone_ = false;
        if (def.hold.kind == Kind::None) return Event::Tap;
      } else if (def.hold.kind != Kind::None && !holdDone_) {
        return Event::Tap;
      }
      return Event::None;
    }
    if (stable_ && def.hold.kind != Kind::None && !holdDone_ && now - downSince_ >= holdMs) {
      holdDone_ = true;
      return Event::Hold;
    }
    return Event::None;
  }

  bool down() const { return stable_; }

 private:
  bool raw_ = false;
  bool stable_ = false;
  bool holdDone_ = false;
  uint32_t rawSince_ = 0;
  uint32_t downSince_ = 0;
};

// 动作的文字描述，如 "Ctrl+Shift+c"、"F13"、"文字 \"hello\""、"媒体 0x00E9"。
// 键码和 Keyboard 库一致：0x80 以上是特殊键。
inline const char* keyName(uint8_t k, char* buf, size_t cap) {
  struct Named {
    uint8_t code;
    const char* name;
  };
  static const Named kNames[] = {
      {0xB0, "Enter"}, {0xB1, "Esc"},    {0xB2, "Backspace"}, {0xB3, "Tab"},   {0xD1, "Insert"},
      {0xD2, "Home"},  {0xD3, "PageUp"}, {0xD4, "Delete"},    {0xD5, "End"},   {0xD6, "PageDown"},
      {0xD7, "Right"}, {0xD8, "Left"},   {0xD9, "Down"},      {0xDA, "Up"},    {0xCE, "PrintScreen"},
      {0x20, "Space"},
  };
  for (size_t i = 0; i < sizeof(kNames) / sizeof(kNames[0]); ++i) {
    if (kNames[i].code == k) return kNames[i].name;
  }
  if (k >= 0xC2 && k <= 0xCD) {  // F1–F12
    snprintf(buf, cap, "F%u", static_cast<unsigned>(k - 0xC2 + 1));
  } else if (k >= 0xF0 && k <= 0xFB) {  // F13–F24
    snprintf(buf, cap, "F%u", static_cast<unsigned>(k - 0xF0 + 13));
  } else if (k > 0x20 && k < 0x7F) {
    snprintf(buf, cap, "%c", static_cast<char>(k));
  } else {
    snprintf(buf, cap, "0x%02X", static_cast<unsigned>(k));
  }
  return buf;
}

inline void describe(const Action& a, char* out, size_t cap) {
  if (cap == 0) return;
  out[0] = '\0';
  switch (a.kind) {
    case Kind::Combo: {
      char name[12];
      snprintf(out, cap, "%s%s%s%s%s", (a.mods & kCtrl) ? "Ctrl+" : "", (a.mods & kShift) ? "Shift+" : "",
               (a.mods & kAlt) ? "Alt+" : "", (a.mods & kGui) ? "Gui+" : "", keyName(a.key, name, sizeof(name)));
      break;
    }
    case Kind::Text:
      snprintf(out, cap, "文字 \"%s\"", a.text != nullptr ? a.text : "");
      break;
    case Kind::Media:
      snprintf(out, cap, "媒体 0x%04X", static_cast<unsigned>(a.media));
      break;
    case Kind::None:
    default:
      snprintf(out, cap, "-");
      break;
  }
}

// 配置检查：引脚不重复、组合键有键码、文字不为空。返回第一个有问题的键的下标，没有问题返回 -1。
inline int findBadKey(const KeyDef* keys, size_t n) {
  for (size_t i = 0; i < n; ++i) {
    for (size_t j = 0; j < i; ++j) {
      if (keys[j].pin == keys[i].pin) return static_cast<int>(i);
    }
    const Action* acts[2] = {&keys[i].tap, &keys[i].hold};
    for (int k = 0; k < 2; ++k) {
      const Action& a = *acts[k];
      if (a.kind == Kind::Combo && a.key == 0) return static_cast<int>(i);
      if (a.kind == Kind::Text && (a.text == nullptr || a.text[0] == '\0')) return static_cast<int>(i);
      if (a.kind == Kind::Media && a.media == 0) return static_cast<int>(i);
    }
    if (keys[i].tap.kind == Kind::None) return static_cast<int>(i);  // 短按必须有动作
  }
  return -1;
}

}  // namespace pad
