#pragma once
// Wyvern 共享库：Arduino / ESP32 / STM32 / ESP8266 / RP2040 项目共用的基础件。
//
// 在草图里 #include <Wyvern.h> 即可使用下表的全部内容（最后“单独包含”一组除外），Arduino IDE 也靠这一行找到本库。
// 只想用某一部分，或在电脑上做单元测试时，直接包含单个 wyvern_*.h。头文件全部平铺在 src/ 下、带 wyvern_ 前缀：
// Velxio、Wokwi 这类不分目录的网页工作区把文件原样复制进去就能编译，也不会和草图里的同名文件冲突。
//
//   纯逻辑（不依赖 Arduino，可在电脑上测试）
//     wyvern_numeric.h     clamp、死区、斜坡、区间映射、interpolate 折线查表
//     wyvern_timing.h      Every 周期、Lease 有效期、Debouncer 消抖、Blinker 闪灯、Uptime 开机秒数、Backoff 退避
//     wyvern_filter.h      Ema 滑动平均、MedianFilter 中值滤波、Hysteresis 迟滞比较、RunningStats 统计
//     wyvern_pid.h         Pid 控制器
//     wyvern_text.h        LineReader 按行读串口、splitWords 拆词、parseInts 解析逗号分隔整数
//     wyvern_diff_drive.h  两轮差速：摇杆混控、障碍拦截、斜坡
//     wyvern_drive_goal.h  DriveGoal：码盘闭环走准距离 / 角度
//     wyvern_odometry.h    Pose 里程计、脉冲与距离 / 角度换算
//     wyvern_line_follow.h 三路红外循迹决策
//     wyvern_battery.h     分压换算、电量分级、锂电剩余电量
//     wyvern_thermistor.h  NTC 热敏电阻：ADC 读数换算阻值、B 值 / Steinhart-Hart 换算温度
//     wyvern_log.h         Logger 分级日志（带时间戳、可截断）、RateLimiter 限频
//     wyvern_cli.h         CommandLine 串口命令表、参数严格解析
//     wyvern_crc.h         CRC-8（SMBus、1-Wire、Sensirion）、CRC-16（Modbus、CCITT、XMODEM）、CRC-32
//     wyvern_config.h      ConfigTable 可调参数表：按名字查改、范围检查、串口 get/set、导出 JSON
//     wyvern_scheduler.h   Scheduler 多个周期任务（可增删、暂停、改周期）
//     wyvern_json.h        JsonWriter / JsonBuffer 定长缓冲区拼 JSON、formatFixed 不靠 printf 格式化小数
//     wyvern_queue.h       IsrQueue 中断与主循环之间传数据的定长队列（不关中断）
//     wyvern_state.h       StateMachine 状态机计时、“刚进入”信号
//     wyvern_events.h      EventBus 事件总线：定长订阅表，主循环里立即分发或从中断排队
//     wyvern_weather.h     露点、绝对湿度、体感温度（酷热指数）、按气压算海拔和海平面气压
//   I2C 传感器驱动（模板，传 Wire 或任何同样接口的对象；不阻塞、带校验、掉线自己恢复，可在电脑上测试）
//     wyvern_i2c.h         读写寄存器、i2cScan 扫描地址、I2cSensor 驱动公共流程   → i2cRecoverBus 总线恢复
//     wyvern_humidity.h    温湿度：Sht4x、Sht3x、Aht20（含 AHT21 / AHT25 / DHT20）
//     wyvern_bme280.h      Bme280 温度、湿度、气压（也认 BMP280）
//     wyvern_bh1750.h      Bh1750 环境光照度
//     wyvern_ina219.h      Ina219 电流、电压、功率
//     wyvern_scd4x.h       Scd4x 二氧化碳、温度、湿度（SCD40 / SCD41）
//     wyvern_ads1115.h     Ads1115 16 位模数转换，4 路单端或 2 路差分
//   纯逻辑 + 硬件封装（逻辑部分可在电脑上测试，Arduino 下多出右边的类）
//     wyvern_analog.h      读数换算毫伏                               → 各平台 ADC 满量程、参考电压，readMilliVolts
//     wyvern_button.h      ButtonLogic 单击 / 双击 / 长按 / 连发      → Button
//     wyvern_keypad.h      KeyMatrixLogic 矩阵键盘消抖、按键事件      → Keypad 逐行扫描
//     wyvern_quadrature.h  QuadratureDecoder 正交解码                 → RotaryEncoder（中断或轮询）
//     wyvern_stepper.h     StepPlanner 梯形加减速步进规划             → Stepper（step/dir、四线）
//     wyvern_settings.h    设置记录编解码（版本号、CRC32）            → Settings 掉电保存（EEPROM / NVS）
//     wyvern_relay.h       SwitchGuard 最短开关时间、最长连续开启     → Relay 继电器输出（高 / 低电平触发）
//     wyvern_tone.h        TonePlayer 不阻塞地按时长推进音符          → Buzzer 无源 / 有源蜂鸣器
//     wyvern_modbus.h      ModbusRtu 组帧、收回复、校验、超时         → ModbusMaster RS485 主站（DE 脚、帧间隔）
//   硬件（需要 Arduino 框架）
//     wyvern_pwm.h           PwmOut 跨平台 PWM（可设频率、分辨率）
//     wyvern_hbridge.h       HBridgeMotor：TB6612、L298N、DRV8833 等直流电机驱动
//     wyvern_hcsr04.h        HcSr04：非阻塞超声波测距
//     wyvern_pulse_counter.h PulseCounter：码盘、霍尔、流量计脉冲计数
//     wyvern_servo.h         ServoOut：50Hz 舵机输出
//     wyvern_watchdog.h      Watchdog：跨平台硬件看门狗（AVR、ESP32、ESP8266、STM32、RP2040、mbed、Uno R4）
//   单独包含（本文件不包含；整个程序只能有一个源文件包含它们，草图里另写一行 #include）
//     wyvern_ota.h           AuthBackoff 口令退避、Gate 空闲才开端口 → ESP32 无线升级（延迟确认、失败回滚）

#define WYVERN_VERSION "0.3.0"
#define WYVERN_VERSION_MAJOR 0
#define WYVERN_VERSION_MINOR 3
#define WYVERN_VERSION_PATCH 0

#include "wyvern_ads1115.h"
#include "wyvern_analog.h"
#include "wyvern_battery.h"
#include "wyvern_bh1750.h"
#include "wyvern_bme280.h"
#include "wyvern_button.h"
#include "wyvern_cli.h"
#include "wyvern_config.h"
#include "wyvern_crc.h"
#include "wyvern_diff_drive.h"
#include "wyvern_drive_goal.h"
#include "wyvern_events.h"
#include "wyvern_filter.h"
#include "wyvern_humidity.h"
#include "wyvern_i2c.h"
#include "wyvern_ina219.h"
#include "wyvern_json.h"
#include "wyvern_keypad.h"
#include "wyvern_line_follow.h"
#include "wyvern_log.h"
#include "wyvern_modbus.h"
#include "wyvern_numeric.h"
#include "wyvern_odometry.h"
#include "wyvern_pid.h"
#include "wyvern_quadrature.h"
#include "wyvern_queue.h"
#include "wyvern_relay.h"
#include "wyvern_scd4x.h"
#include "wyvern_scheduler.h"
#include "wyvern_settings.h"
#include "wyvern_state.h"
#include "wyvern_stepper.h"
#include "wyvern_text.h"
#include "wyvern_thermistor.h"
#include "wyvern_timing.h"
#include "wyvern_tone.h"
#include "wyvern_weather.h"

#if defined(ARDUINO)
#include "wyvern_hbridge.h"
#include "wyvern_hcsr04.h"
#include "wyvern_pulse_counter.h"
#include "wyvern_pwm.h"
#include "wyvern_servo.h"
#include "wyvern_watchdog.h"
#endif
