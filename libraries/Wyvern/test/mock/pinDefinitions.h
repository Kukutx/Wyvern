#pragma once
// 模拟 Arduino mbed 核心的 pinDefinitions.h：digitalPinToPwm(P) 是引脚表里那个 mbed::PwmOut 指针。
#include <Arduino.h>

#define digitalPinToPwm(P) (mock::mbedPwm(P))
