#pragma once
// config.h 的编译期检查：改错引脚或阈值时直接编译失败并说明原因，而不是上车后才发现电机不转、
// 测距一直是 -1，或者某个引脚被两个模块同时使用。只检查，不定义任何运行时用到的东西。
//
// 引脚规则按 ESP32（ESP-WROOM-32）：
//   GPIO 6~11 接板载 Flash，不能用；GPIO 34~39 只能输入；ADC2 在 WiFi 开启时不可用，模拟量要用 ADC1（32~39）。

#include "config.h"

namespace cfgcheck {

constexpr bool validGpio(int p) {
  return p >= 0 && p <= 39 && !(p >= 6 && p <= 11) && p != 20 && p != 24 && !(p >= 28 && p <= 31);
}
constexpr bool canOutput(int p) { return validGpio(p) && p < 34; }
constexpr bool isAdc1(int p) { return p >= 32 && p <= 39; }

// C++11 的 constexpr 只能写成递归
constexpr bool notIn(int v, const int* a, int n) { return n == 0 || (a[0] != v && notIn(v, a + 1, n - 1)); }
constexpr bool allDistinct(const int* a, int n) {
  return n <= 1 || (notIn(a[0], a + 1, n - 1) && allDistinct(a + 1, n - 1));
}
constexpr bool allValid(const int* a, int n) {
  return n == 0 || ((a[0] < 0 || validGpio(a[0])) && allValid(a + 1, n - 1));
}

constexpr float absf(float v) { return v < 0 ? -v : v; }

// 没启用的模块用互不相同的负数占位，不参与冲突和有效性检查
constexpr int kPins[] = {
    PIN_PWMA,
    PIN_AIN1,
    PIN_AIN2,
    PIN_PWMB,
    PIN_BIN1,
    PIN_BIN2,
    PIN_STBY,
    PIN_STATUS_LED,
    ENABLE_ULTRASONIC ? PIN_TRIG : -1,
    ENABLE_ULTRASONIC ? PIN_ECHO : -2,
    ENABLE_ENCODERS ? PIN_ENC_LEFT : -3,
    ENABLE_ENCODERS ? PIN_ENC_RIGHT : -4,
    ENABLE_BATTERY ? PIN_BATTERY : -5,
    ENABLE_SERVO ? PIN_SERVO : -6,
    ENABLE_LINE ? PIN_LINE_LEFT : -7,
    ENABLE_LINE ? PIN_LINE_CENTER : -8,
    ENABLE_LINE ? PIN_LINE_RIGHT : -9,
};
constexpr int kPinCount = sizeof(kPins) / sizeof(kPins[0]);
constexpr int kOutputs[] = {PIN_PWMA,
                            PIN_AIN1,
                            PIN_AIN2,
                            PIN_PWMB,
                            PIN_BIN1,
                            PIN_BIN2,
                            PIN_STBY,
                            PIN_STATUS_LED,
                            ENABLE_ULTRASONIC ? PIN_TRIG : 0,
                            ENABLE_SERVO ? PIN_SERVO : 0};

constexpr bool allCanOutput(const int* a, int n) { return n == 0 || (canOutput(a[0]) && allCanOutput(a + 1, n - 1)); }

}  // namespace cfgcheck

// ---------- 引脚 ----------
static_assert(cfgcheck::allDistinct(cfgcheck::kPins, cfgcheck::kPinCount),
              "config.h：有两个已启用的功能用了同一个引脚");
static_assert(cfgcheck::allValid(cfgcheck::kPins, cfgcheck::kPinCount),
              "config.h：有引脚不是可用的 GPIO（6~11 接 Flash，20/24/28~31 不存在）");
static_assert(cfgcheck::allCanOutput(cfgcheck::kOutputs, sizeof(cfgcheck::kOutputs) / sizeof(cfgcheck::kOutputs[0])),
              "config.h：电机、STBY、Trig、舵机、状态灯要用能输出的引脚（不能是 6~11 或 34~39）");
static_assert(!ENABLE_BATTERY || cfgcheck::isAdc1(PIN_BATTERY), "config.h：PIN_BATTERY 必须是 ADC1 引脚（32~39）");

// ---------- 速度与安全 ----------
static_assert(MIN_DUTY > 0 && MIN_DUTY < MAX_DUTY && MAX_DUTY <= 255, "config.h：须满足 0 < MIN_DUTY < MAX_DUTY ≤ 255");
static_assert(RAMP_STEP > 0, "config.h：RAMP_STEP 须大于 0");
static_assert(JOY_DEADZONE >= 0 && JOY_DEADZONE < 100, "config.h：JOY_DEADZONE 须在 0~99");
static_assert(FAILSAFE_MS > 0 && API_MAX_MS >= FAILSAFE_MS, "config.h：须满足 0 < FAILSAFE_MS ≤ API_MAX_MS");
static_assert(CTRL_STALL_MS >= 50, "config.h：CTRL_STALL_MS 太小，正常的网络处理也会触发刹车");
static_assert(OBSTACLE_CM > 0 && OBSTACLE_CM < SONAR_MAX_CM, "config.h：须满足 0 < OBSTACLE_CM < SONAR_MAX_CM");
static_assert(SONAR_PERIOD_MS * 1000L > SONAR_MAX_CM * 58L,
              "config.h：SONAR_PERIOD_MS 小于量程对应的回波时间，会收到上一次的回波");

// ---------- 可选模块 ----------
static_assert(ENC_TICKS_PER_REV > 0 && WHEEL_DIAMETER_MM > 0 && TRACK_WIDTH_MM > 0, "config.h：码盘与轮距参数须大于 0");
static_assert(BAT_R_HIGH > 0 && BAT_R_LOW > 0 && BAT_CRITICAL_V < BAT_LOW_V,
              "config.h：分压电阻须大于 0，且 BAT_CRITICAL_V < BAT_LOW_V");
static_assert(SERVO_MAX_DEG > 0 && SERVO_MAX_DEG <= 90, "config.h：SERVO_MAX_DEG 须在 1~90");
static_assert(SERVO_CENTER_US - SERVO_MAX_DEG * cfgcheck::absf(SERVO_US_PER_DEG) >= 500 &&
                  SERVO_CENTER_US + SERVO_MAX_DEG * cfgcheck::absf(SERVO_US_PER_DEG) <= 2500,
              "config.h：舵机脉宽超出 500~2500us，调小 SERVO_MAX_DEG 或 SERVO_US_PER_DEG");
