// 无线模块的中断：只置一个标志，发送完成和收到的包在 loop() 里处理（serviceRadio）。
//
// 中断函数单独放在头文件里，不写进 .ino：构建工具会给 .ino 里的函数自动加原型，
// 原型和定义上的 IRAM_ATTR 各自展开成不同的段名，编译器会警告并忽略其中一个。
// 头文件不会被加原型。只由 LoraLink.ino 包含，仿真版不包含。
#pragma once

#include <Arduino.h>

namespace radio_irq {

static volatile bool g_pending = false;

static void IRAM_ATTR onIrq() { g_pending = true; }

}  // namespace radio_irq
