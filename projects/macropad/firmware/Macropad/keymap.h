#pragma once
// 按键表：每个键接哪个引脚、键帽上写什么、短按和长按各做什么。改功能只改这里。
//
// 可用的动作（定义在 keys.h）：
//   pad::combo(修饰键, 键)   组合键，如 pad::combo(PRIMARY_MOD | pad::kShift, 'v')
//   pad::key(键)              单个键，如 pad::key(KEY_F13)
//   pad::text("文字")         输入一段 ASCII 文字（按 KEYBOARD_LAYOUT 换算）
//   pad::media(码)            媒体键，如 pad::media(KEY_VOLUME_INCREMENT)
//   pad::none()               没有动作（只能用于长按）
// 键码见 arduino-pico 的 Keyboard 库（KEY_F1–KEY_F24、KEY_RETURN、KEY_PLAY_PAUSE 等）。

#include <Keyboard.h>

#include "config.h"
#include "keys.h"

namespace keymap {

// clang-format off
const pad::KeyDef kKeys[] = {
  // 引脚  键帽      短按                                   长按
  {2,  "复制",  pad::combo(PRIMARY_MOD, 'c'),           pad::combo(PRIMARY_MOD, 'x')},                // 长按剪切
  {3,  "粘贴",  pad::combo(PRIMARY_MOD, 'v'),           pad::combo(PRIMARY_MOD | pad::kShift, 'v')},  // 长按粘贴为纯文本
  {4,  "撤销",  pad::combo(PRIMARY_MOD, 'z'),           pad::combo(PRIMARY_MOD | pad::kShift, 'z')},  // 长按重做
  {5,  "播放",  pad::media(KEY_PLAY_PAUSE),             pad::media(KEY_SCAN_NEXT)},                   // 长按下一首
  {6,  "音量+", pad::media(KEY_VOLUME_INCREMENT),       pad::none()},
  {7,  "音量-", pad::media(KEY_VOLUME_DECREMENT),       pad::media(KEY_MUTE)},                        // 长按静音
};
// clang-format on

const size_t kKeyCount = sizeof(kKeys) / sizeof(kKeys[0]);

}  // namespace keymap
