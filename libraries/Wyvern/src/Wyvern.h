#pragma once
// Wyvern 共享库：Arduino / ESP32 / STM32 / ESP8266 / RP2040 项目共用的基础件。
//
// 在草图里 #include <Wyvern.h> 即可使用全部内容（Arduino IDE 也靠这一行找到本库）。
// 只想用某一部分，或在电脑上做单元测试时，直接包含 wyvern/ 下的单个头文件：
//
//   纯逻辑（不依赖 Arduino，可在电脑上测试）
//     wyvern/numeric.h     clamp、死区、斜坡、区间映射
//     wyvern/timing.h      Every 周期任务、Lease 指令有效期、Debouncer 消抖、Blinker 闪灯
//     wyvern/filter.h      Ema 滑动平均、MedianFilter 中值滤波、Hysteresis 迟滞比较
//     wyvern/pid.h         Pid 控制器
//     wyvern/text.h        LineReader 按行读串口、parseInts 解析逗号分隔整数
//     wyvern/diff_drive.h  两轮差速：摇杆混控、障碍拦截、斜坡
//     wyvern/drive_goal.h  DriveGoal：码盘闭环走准距离 / 角度
//     wyvern/odometry.h    Pose 里程计、脉冲与距离 / 角度换算
//     wyvern/line_follow.h 三路红外循迹决策
//     wyvern/battery.h     分压换算、电量分级、锂电剩余电量
//   硬件（需要 Arduino 框架）
//     wyvern/pwm.h           PwmOut 跨平台 PWM（可设频率、分辨率）
//     wyvern/hbridge.h       HBridgeMotor：TB6612、L298N、DRV8833 等直流电机驱动
//     wyvern/hcsr04.h        HcSr04：非阻塞超声波测距
//     wyvern/pulse_counter.h PulseCounter：码盘、霍尔、流量计脉冲计数
//     wyvern/servo.h         ServoOut：50Hz 舵机输出

#define WYVERN_VERSION "0.1.0"
#define WYVERN_VERSION_MAJOR 0
#define WYVERN_VERSION_MINOR 1
#define WYVERN_VERSION_PATCH 0

#include "wyvern/battery.h"
#include "wyvern/diff_drive.h"
#include "wyvern/drive_goal.h"
#include "wyvern/filter.h"
#include "wyvern/line_follow.h"
#include "wyvern/numeric.h"
#include "wyvern/odometry.h"
#include "wyvern/pid.h"
#include "wyvern/text.h"
#include "wyvern/timing.h"

#if defined(ARDUINO)
#include "wyvern/hbridge.h"
#include "wyvern/hcsr04.h"
#include "wyvern/pulse_counter.h"
#include "wyvern/pwm.h"
#include "wyvern/servo.h"
#endif
