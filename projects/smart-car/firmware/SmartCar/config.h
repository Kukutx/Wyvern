#pragma once
// 所有可调参数集中在这里。改引脚、热点名、速度上限时只改这个文件。
// 常见的配置错误（引脚冲突、用了只能输入的引脚、阈值颠倒等）由 config_check.h 在编译时拦下。

// ---------- 运行模式 ----------
// 0 = 真板：ESP32 自己开 WiFi 热点，手机直连
// 1 = 仿真：连接 Velxio 的虚拟 WiFi（STA 模式），并关闭 WebSocket（Velxio 网关只转发 HTTP 80 端口）
#ifndef CAR_SIM_MODE
#define CAR_SIM_MODE 0
#endif

// ---------- 本地密钥（不进仓库） ----------
// 复制 secrets.example.h 为 secrets.h 填写家里 WiFi 等；没有 secrets.h 也能编译，只开热点。
#if __has_include("secrets.h")
#include "secrets.h"
#endif
#ifndef HOME_WIFI_SSID
#define HOME_WIFI_SSID ""            // 留空 = 不接入家庭网络
#endif
#ifndef HOME_WIFI_PASS
#define HOME_WIFI_PASS ""
#endif
#ifndef API_TOKEN
// 家庭网络控制口令：12~64 个字母、数字、- 或 _（编译期检查）。请求带 X-Token 头或 ?token=。
// 留空 = 家庭网络上只能读状态，不能控制（热点上的手机不受影响）。见 docs/security.md
#define API_TOKEN ""
#endif

// ---------- WiFi ----------
#ifndef AP_SSID
#define AP_SSID      "Wyvern-Car"
#endif
#ifndef AP_PASSWORD
#define AP_PASSWORD  "wyvern123"     // 默认密码是公开的，请在 secrets.h 里改成你自己的（8~63 位）
#endif

// 编译期检查：写错了直接编译不过，而不是烧进去才发现连不上或口令没生效（CI 里有反例测试）
#include "net_guard.h"
static_assert(auth::tokenFormatOk(API_TOKEN), "API_TOKEN 须留空，或为 12~64 个字母、数字、- 或 _");
static_assert(sizeof(AP_PASSWORD) >= 9 && sizeof(AP_PASSWORD) <= 64, "AP_PASSWORD 须为 8~63 个字符（WPA2 要求）");
#define AP_DEFAULT_PASSWORD "wyvern123"  // 开机时检测到仍是默认密码会在串口提醒
#define AP_CHANNEL   6
#define SIM_STA_SSID "Velxio-GUEST"  // Velxio 仿真里固定的 SSID
#define SIM_STA_PASS ""

#define MDNS_NAME "wyvern-car"           // 家庭网络里可用 http://wyvern-car.local 访问
#define STA_CONNECT_TIMEOUT_MS 10000      // 开机等待接入家庭网络的最长时间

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
#define PWM_FREQ_HZ   20000   // 20 kHz，超出人耳范围，电机不啸叫；占空比固定 8 位（0..255）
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
// /api/drive 单条指令的最长时长；更长的动作由调用方拆成多段，每段之间可检查距离
#define API_MAX_MS    5000
// 串口手敲的指令保持多久（仿真和调试用）
#define SERIAL_HOLD_MS 5000
// 串口每隔多久打印一次状态（0 = 不打印）
#define SERIAL_STATUS_MS 500
// 控制周期看门狗：车在动、而控制周期超过这么久没跑（网络库卡住等），独立任务直接刹车。
// 仿真器的时序不稳定，放宽到 2 秒。见 motor_guard.h
#if CAR_SIM_MODE
#define CTRL_STALL_MS 2000
#else
#define CTRL_STALL_MS 300
#endif
// 家庭网络上连续输错口令这么多次后，锁定 AUTH_LOCK_MS 毫秒（热点上的客户端不受影响）
#define AUTH_MAX_FAILS 8
#define AUTH_LOCK_MS   30000

// ---------- HC-SR04 超声波避障（可选） ----------
#ifndef ENABLE_ULTRASONIC
#define ENABLE_ULTRASONIC 1
#endif
#define PIN_TRIG     18
#define PIN_ECHO     19       // 5V 版 HC-SR04 的 Echo 需经分压后再接 ESP32，见 README
#define OBSTACLE_CM  20       // 前方小于此距离时禁止前进（仍可后退和原地转向）
#define SONAR_MAX_CM 400      // 量程上限，超出视为没测到；/api/info 会报给 AI 网关
#define SONAR_PERIOD_MS 60    // 测距间隔，太短会收到上一次的回波

// ---------- 可选硬件（默认关闭，接好对应模块后改成 1） ----------
// 每个模块独立，互不依赖。/api/info 会报告哪些已启用，AI 网关据此决定给模型哪些工具。
// 也可以不改这里，在 platformio.ini 的 build_flags 里加 -DENABLE_ENCODERS=1 之类。

// 测速码盘（如 HC-020K，20 槽光电码盘）：走准距离和角度，并提供里程计
#ifndef ENABLE_ENCODERS
#define ENABLE_ENCODERS  0
#endif
#define PIN_ENC_LEFT     34       // 34/35 只能输入，正好给码盘；模块输出 5V 时需分压
#define PIN_ENC_RIGHT    35
#define ENC_TICKS_PER_REV 40      // 20 槽 × 上下沿都计
#define ENC_DEBOUNCE_US  300      // 两个脉冲的最小间隔，滤掉抖动
#define WHEEL_DIAMETER_MM 65.0f   // TT 电机常见轮子
#define TRACK_WIDTH_MM   130.0f   // 左右轮中心距，实测后填写
#define GOAL_LEASE_MS    1500     // 闭环动作 / 循迹需要调用方持续读状态续期，超时即停（网关失联保护）
#define GOAL_MAX_CM      500
#define GOAL_MAX_DEG     1080

// 电池电压监测：电池正极 → 100kΩ → GPIO36 → 47kΩ → GND
#ifndef ENABLE_BATTERY
#define ENABLE_BATTERY   0
#endif
#define PIN_BATTERY      36       // 必须是 ADC1 引脚（32~39），ADC2 在 WiFi 开启时不可用
#define BAT_R_HIGH       100.0f   // kΩ
#define BAT_R_LOW        47.0f
#define BAT_LOW_V        6.8f     // 2 节 18650：低于此值提示
#define BAT_CRITICAL_V   6.4f     // 低于此值拒绝行驶，保护电池
#define BAT_HYSTERESIS_V 0.2f

// 舵机云台（SG90）：超声波装在舵机上，可左右扫描
#ifndef ENABLE_SERVO
#define ENABLE_SERVO     0
#endif
#define PIN_SERVO        17
#define SERVO_CENTER_US  1500     // 舵机朝正前方时的脉宽，装歪了在这里修正
#define SERVO_US_PER_DEG 10.0f    // SG90 约 1000us 对应 90°；方向反了改成负数
#define SERVO_MAX_DEG    80
#define SERVO_SETTLE_MS  150      // 转到位后等待这么久再测距

// 三路红外循迹（TCRT5000 模块，数字输出）
#ifndef ENABLE_LINE
#define ENABLE_LINE      0
#endif
#define PIN_LINE_LEFT    21
#define PIN_LINE_CENTER  22
#define PIN_LINE_RIGHT   23
#define LINE_ON_LEVEL    HIGH     // 传感器在黑线上时输出的电平；多数模块黑线为 HIGH
#define LINE_LOST_MS     1500     // 丢线超过这么久就停车
#define LINE_MAX_MS      60000    // 单次循迹最长时间

// ---------- 无线升级（OTA） ----------
// 在 secrets.h 里设置 OTA_PASSWORD（至少 8 位）才会开启，之后同一网络里可以不插线更新固件。
// 用法见 README“无线升级”。仿真模式不开启。
#ifndef ENABLE_OTA
#define ENABLE_OTA 1
#endif
#ifndef OTA_PASSWORD
#define OTA_PASSWORD ""
#endif
static_assert(sizeof(OTA_PASSWORD) == 1 || sizeof(OTA_PASSWORD) > 8, "OTA_PASSWORD 至少 8 位（留空 = 不开启无线升级）");

// ---------- 其他 ----------
#define PIN_STATUS_LED 2      // DevKit 板载蓝灯：慢闪=等待连接，常亮=已连接
#define STATUS_PERIOD_MS 200  // 向网页推送状态的间隔
#define FW_VERSION "0.4.0"
// /drive 和会让车动的 /api/* 必须带这个请求头。浏览器跨站发起的 img/form 请求带不了自定义头，
// 跨站 fetch 带了会触发预检，固件不应答预检，从而挡住局域网里其他网页误控小车。
#define CLIENT_HEADER "X-Wyvern"
