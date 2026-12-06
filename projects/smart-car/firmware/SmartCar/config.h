#pragma once
// 所有可调参数集中在这里。改引脚、热点名、速度上限时只改这个文件。

// ---------- 运行模式 ----------
// 0 = 真板：ESP32 自己开 WiFi 热点，手机直连
// 1 = 仿真：连接 Velxio 的虚拟 WiFi（STA 模式），并关闭 WebSocket（Velxio 网关只转发 HTTP 80 端口）
#ifndef CAR_SIM_MODE
#define CAR_SIM_MODE 0
#endif

// ---------- WiFi ----------
#define AP_SSID      "Wyvern-Car"
#define AP_PASSWORD  "wyvern123"     // 至少 8 位；改成你自己的
#define AP_CHANNEL   6
#define SIM_STA_SSID "Velxio-GUEST"  // Velxio 仿真里固定的 SSID
#define SIM_STA_PASS ""

#define HTTP_PORT 80
#define WS_PORT   81

// ---------- TB6612FNG 电机驱动引脚 ----------
// A 路 = 左轮，B 路 = 右轮
#define PIN_PWMA  25
#define PIN_AIN1  26
#define PIN_AIN2  27
#define PIN_PWMB  13
#define PIN_BIN1  32
#define PIN_BIN2  33
#define PIN_STBY   4   // 高电平使能驱动；若接 L298N 则不用这个脚

// 电机装反了（推前进却后退）时，把对应一侧改成 1，不用重新接线
#define INVERT_LEFT  0
#define INVERT_RIGHT 0

// ---------- PWM ----------
#define PWM_FREQ_HZ   20000   // 20 kHz，超出人耳范围，电机不啸叫
#define PWM_BITS      8       // 占空比 0..255
// 速度上限（0..255）。2 节 18650（约 7.4V）驱动 3~6V 的 TT 减速电机时，
// 建议不超过 200，相当于平均电压约 5.8V。
#define MAX_DUTY      200
// 电机克服静摩擦所需的最小占空比；低于它电机只会嗡嗡响不转
#define MIN_DUTY      60
// 每 10ms 允许占空比变化的最大值，起步和换向更平顺，也减少电压骤降导致的 ESP32 复位
#define RAMP_STEP     12

// ---------- 摇杆 ----------
#define JOY_DEADZONE  8       // 摇杆输入 -100..100，绝对值小于此视为 0

// ---------- 安全 ----------
// 超过这么久没收到控制指令就停车（手机锁屏、断网、走出信号范围）
#define FAILSAFE_MS   500
// 串口手敲的指令保持多久（仿真和调试用）
#define SERIAL_HOLD_MS 5000
// 串口每隔多久打印一次状态（0 = 不打印）
#define SERIAL_STATUS_MS 500

// ---------- HC-SR04 超声波避障（可选） ----------
#define ENABLE_ULTRASONIC 1
#define PIN_TRIG     18
#define PIN_ECHO     19       // 5V 版 HC-SR04 的 Echo 需经分压后再接 ESP32，见 README
#define OBSTACLE_CM  20       // 前方小于此距离时禁止前进（仍可后退和原地转向）
#define SONAR_PERIOD_MS 60    // 测距间隔，太短会收到上一次的回波

// ---------- 其他 ----------
#define PIN_STATUS_LED 2      // DevKit 板载蓝灯：慢闪=等待连接，常亮=已连接
#define STATUS_PERIOD_MS 200  // 向网页推送状态的间隔
