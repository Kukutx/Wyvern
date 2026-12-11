#pragma once
// Wyvern 共享库：Arduino / ESP32 / STM32 / ESP8266 / RP2040 项目共用的基础件。
//
// 在草图里 #include <Wyvern.h> 即可使用全部内容（Arduino IDE 也靠这一行找到本库）。
// 只想用某一部分，或在电脑上做单元测试时，直接包含单个 wyvern_*.h。头文件全部平铺在 src/ 下、带 wyvern_ 前缀：
// Velxio、Wokwi 这类不分目录的网页工作区把文件原样复制进去就能编译，也不会和草图里的同名文件冲突。
//
//   纯逻辑（不依赖 Arduino，可在电脑上测试）
//     wyvern_numeric.h     clamp、死区、斜坡、区间映射
//     wyvern_timing.h      Every 周期任务、Lease 指令有效期、Debouncer 消抖、Blinker 闪灯
//     wyvern_filter.h      Ema 滑动平均、MedianFilter 中值滤波、Hysteresis 迟滞比较
//     wyvern_pid.h         Pid 控制器
//     wyvern_text.h        LineReader 按行读串口、parseInts 解析逗号分隔整数
//     wyvern_diff_drive.h  两轮差速：摇杆混控、障碍拦截、斜坡
//     wyvern_drive_goal.h  DriveGoal：码盘闭环走准距离 / 角度
//     wyvern_odometry.h    Pose 里程计、脉冲与距离 / 角度换算
//     wyvern_line_follow.h 三路红外循迹决策
//     wyvern_battery.h     分压换算、电量分级、锂电剩余电量
//   硬件（需要 Arduino 框架）
//     wyvern_pwm.h           PwmOut 跨平台 PWM（可设频率、分辨率）
//     wyvern_hbridge.h       HBridgeMotor：TB6612、L298N、DRV8833 等直流电机驱动
//     wyvern_hcsr04.h        HcSr04：非阻塞超声波测距
//     wyvern_pulse_counter.h PulseCounter：码盘、霍尔、流量计脉冲计数
//     wyvern_servo.h         ServoOut：50Hz 舵机输出

#define WYVERN_VERSION "0.1.0"
#define WYVERN_VERSION_MAJOR 0
#define WYVERN_VERSION_MINOR 1
#define WYVERN_VERSION_PATCH 0

#include "wyvern_battery.h"
#include "wyvern_diff_drive.h"
#include "wyvern_drive_goal.h"
#include "wyvern_filter.h"
#include "wyvern_line_follow.h"
#include "wyvern_numeric.h"
#include "wyvern_odometry.h"
#include "wyvern_pid.h"
#include "wyvern_text.h"
#include "wyvern_timing.h"

#if defined(ARDUINO)
#include "wyvern_hbridge.h"
#include "wyvern_hcsr04.h"
#include "wyvern_pulse_counter.h"
#include "wyvern_pwm.h"
#include "wyvern_servo.h"
#endif
