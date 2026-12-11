#pragma once
// macropad 的可调参数集中在这里。按键对应的动作在 keymap.h。
// 开发板：Raspberry Pi Pico（RP2040，逻辑电平 3.3V）

#define PROJECT_NAME "macropad"
#define FW_VERSION   "0.1.0"

// ---------- 运行模式 ----------
// 0 = 真板；1 = Velxio 仿真（不模拟 USB 键盘，动作只打印到串口）。sim 环境自动设为 1。
#ifndef WYVERN_SIM
#define WYVERN_SIM 0
#endif

// ---------- 按键 ----------
// 每个键一端接 GPIO、另一端接 GND，用内部上拉，按下读到低电平。引脚在 keymap.h 里和动作写在一起。
#define DEBOUNCE_MS 15    // 电平稳定这么久才算按下或松开；老旧的按键抖得厉害时调大
#define HOLD_MS     500   // 有长按动作的键，按住超过这么久算长按

// ---------- 系统 ----------
// 复制、粘贴这类快捷键的主修饰键：Windows、Linux 用 Ctrl；macOS 改成 pad::kGui（Command 键）
#define PRIMARY_MOD pad::kCtrl
// 电脑的键盘布局，决定文字宏怎样换算成按键：en_US、it_IT、de_DE、fr_FR、es_ES、pt_PT、sv_SE、da_DK
#define KEYBOARD_LAYOUT KeyboardLayout_en_US

// ---------- 指示灯 ----------
#define PIN_STATUS_LED LED_BUILTIN  // 板载 LED（GP25），有键按下时亮
#define LED_ACTIVE_LOW 0

// ---------- 串口 ----------
#define SERIAL_BAUD     115200
#define SERIAL_LINE_MAX 64
