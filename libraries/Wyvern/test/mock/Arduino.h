#pragma once
// 单元测试用的假 Arduino 层：记录引脚电平、PWM 占空比、中断函数，时间由测试推进。
// 只实现本库用到的接口。编译时用 -D 选择模拟的平台：
//   （默认）              通用 analogWrite，固定 8 位
//   MOCK_ESP32_CORE=2     ESP32 Arduino 核心 2.x 的 LEDC 接口（按通道）
//   MOCK_ESP32_CORE=3     ESP32 Arduino 核心 3.x 的 LEDC 接口（按引脚）
//   MOCK_ARCH_STM32       STM32duino 的 analogWriteFrequency / analogWriteResolution
//   MOCK_ARCH_ESP8266     ESP8266 的 analogWriteFreq / analogWriteRange
//   MOCK_ARCH_MBED        Arduino mbed 核心（Pico）：每个引脚一个 mbed::PwmOut，中断模式是 PinStatus 枚举
//   MOCK_ARCH_RP2040      Earle Philhower 的 arduino-pico 核心：analogWriteFreq / analogWriteRange（全局），
//                         中断模式是 PinStatus 枚举，rp2040 对象（看门狗）
//   （都不定义）          AVR（Uno）：analogWrite 固定 8 位，cli/abs/min/max 等是宏
// 各平台的看门狗头文件（avr/wdt.h、esp_task_wdt.h、Esp.h、IWatchdog.h、drivers/Watchdog.h、RP2040Support.h、
// hardware/watchdog.h）另有模拟，共用 mock_watchdog.h 里的状态。
// Serial、Serial1、Serial2、SoftwareSerial.h 只为编译示例，不收不发；测试串口协议时自己继承 Stream。

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define ARDUINO 10819

#if defined(MOCK_ESP32_CORE)
#define ARDUINO_ARCH_ESP32 1
#define ESP_ARDUINO_VERSION_MAJOR MOCK_ESP32_CORE
#define CONFIG_ESP_TASK_WDT_CHECK_IDLE_TASK_CPU0 1  // Arduino 核心的 sdkconfig：只看 CPU0 的空闲任务
#define CONFIG_IDF_TARGET_ESP32 1                   // 按经典款 ESP32（esp32dev）建模，sdkconfig.h 里定义
#elif defined(MOCK_ARCH_STM32)
#define ARDUINO_ARCH_STM32 1
#define STM32_CORE_VERSION_MAJOR (0x03U)  // CI 固定的 ststm32 20.1.0 带 STM32duino 3.1.0
#elif defined(MOCK_ARCH_ESP8266)
#define ARDUINO_ARCH_ESP8266 1
#elif defined(MOCK_ARCH_MBED)
#define ARDUINO_ARCH_MBED 1
#define ARDUINO_ARCH_RP2040 1  // Pico 的 mbed 核心两个都定义
#define DEVICE_WATCHDOG 1      // 真核心由 variants/<板>/defines.txt 在命令行定义
#define DEVICE_RESET_REASON 1
#elif defined(MOCK_ARCH_RP2040)
#define ARDUINO_ARCH_RP2040 1  // arduino-pico 核心只定义这一个（不定义 ARDUINO_ARCH_MBED）
#endif

#if !defined(MOCK_ESP32_CORE) && !defined(MOCK_ARCH_STM32) && !defined(MOCK_ARCH_ESP8266) && \
    !defined(MOCK_ARCH_MBED) && !defined(MOCK_ARCH_RP2040)
#define MOCK_ARCH_AVR 1
// 通用平台按 AVR（Uno）模拟：架构宏，以及 AVR 的 Arduino.h 定义的这几个宏——
// 库和示例里用了这些名字（比如变量叫 cli）在这里就会编译失败
#define ARDUINO_ARCH_AVR 1
#define cli()
#define sei()
#define abs(x) ((x) > 0 ? (x) : -(x))
#define min(a, b) ((a) < (b) ? (a) : (b))
#define max(a, b) ((a) > (b) ? (a) : (b))
#define constrain(amt, low, high) ((amt) < (low) ? (low) : ((amt) > (high) ? (high) : (amt)))
#define round(x) ((x) >= 0 ? (long)((x) + 0.5) : (long)((x) - 0.5))
#define radians(deg) ((deg) * 0.017453292519943295)
#define degrees(rad) ((rad) * 57.29577951308232)
#define sq(x) ((x) * (x))
#define lowByte(w) ((uint8_t)((w) & 0xff))
#define highByte(w) ((uint8_t)((w) >> 8))
#define bit(b) (1UL << (b))
#endif

#define HIGH 0x1
#define LOW 0x0
#define INPUT 0x0
#define OUTPUT 0x1
#define INPUT_PULLUP 0x2
#if defined(MOCK_ARCH_STM32) || defined(MOCK_ARCH_MBED) || defined(MOCK_ARCH_RP2040)
// STM32duino 2.x、Arduino mbed（Pico）、arduino-pico 基于 ArduinoCore-API：attachInterrupt 的模式是 PinStatus 枚举，
// int 不能隐式转换。mock 在这几个平台下照此声明，这类错误在电脑上就能编出来。
enum PinStatus { CHANGE = 1, FALLING = 2, RISING = 3 };
typedef PinStatus MockIrqMode;
#else
#define CHANGE 1
#define FALLING 2
#define RISING 3
typedef int MockIrqMode;
#endif
#define NOT_AN_INTERRUPT -1
static const uint8_t SDA = 18;  // I2C 默认引脚（Uno 的 A4 / A5）
static const uint8_t SCL = 19;

namespace mock {

const int kPins = 64;

struct State {
  int mode[kPins];
  int level[kPins];
  uint32_t rises[kPins];  // digitalWrite 产生的上升沿个数（数步进脉冲用）
  uint32_t duty[kPins];   // 最近一次 PWM 写入值（原始单位）
  uint8_t bits[kPins];    // 该引脚 PWM 的分辨率
  uint32_t freq[kPins];
  bool pwmAttached[kPins];
  bool irqCapable[kPins];
  void (*isr[kPins])();
  int isrMode[kPins];
  uint64_t nowUs;
  uint32_t pulseInResult;
  uint32_t pulseInTimeout;
  int pulseInCalls;
  int interruptsDisabled;
  // LEDC（ESP32）
  int ledcChannelPin[16];
  uint8_t ledcChannelBits[16];
  uint32_t ledcChannelFreq[16];
  // 全局 PWM 设置（STM32 / ESP8266 / 通用）
  uint8_t globalBits;
  uint32_t globalFreq;
  // tone() / noTone()
  uint32_t toneHz[kPins];  // 正在发的频率，0 为没在发
  int toneCalls;
  int noToneCalls;
  int noToneIdle;   // 对没在发声的引脚调用 noTone 的次数（ESP32 会打印错误）
  int toneChannel;  // ESP32 核心 2.x 的 setToneChannel()
  // 测试可以接管引脚：模拟外部器件（比如拉住 SDA 的 I2C 从机）
  int (*readHook)(uint8_t pin);                 // 非空时 digitalRead 返回它的结果
  void (*modeHook)(uint8_t pin, uint8_t mode);  // 非空时 pinMode 之后调用
};

inline State& state() {
  static State s;
  return s;
}

inline void reset() {
  State& s = state();
  memset(&s, 0, sizeof(s));
  for (int i = 0; i < kPins; i++) {
    s.mode[i] = -1;
    s.irqCapable[i] = true;
  }
  for (int i = 0; i < 16; i++) s.ledcChannelPin[i] = -1;
  s.globalBits = 8;
  s.nowUs = 1000000;  // 从 1 秒开始，避免 0 这个特殊值掩盖问题
}

inline void advanceUs(uint64_t us) { state().nowUs += us; }
inline void advanceMs(uint32_t ms) { state().nowUs += static_cast<uint64_t>(ms) * 1000u; }

// 外部信号改变引脚电平，按注册的方式触发中断
inline void setInput(int pin, int level) {
  State& s = state();
  int old = s.level[pin];
  s.level[pin] = level;
  if (!s.isr[pin] || old == level) return;
  int m = s.isrMode[pin];
  if (m == CHANGE || (m == RISING && level == HIGH) || (m == FALLING && level == LOW)) s.isr[pin]();
}

// PWM 占空比占满量程的比例 0..1
inline float dutyFraction(int pin) {
  const State& s = state();
  uint32_t max = (static_cast<uint32_t>(1) << s.bits[pin]) - 1u;
  return max ? static_cast<float>(s.duty[pin]) / static_cast<float>(max) : 0.0f;
}

}  // namespace mock

inline void pinMode(uint8_t pin, uint8_t mode) {
  mock::state().mode[pin] = mode;
  if (mock::state().modeHook) mock::state().modeHook(pin, mode);
}
inline void digitalWrite(uint8_t pin, uint8_t v) {
  mock::State& s = mock::state();
  if (v && s.level[pin] == LOW) s.rises[pin]++;
  s.level[pin] = v ? HIGH : LOW;
  s.pwmAttached[pin] = false;
}
inline int digitalRead(uint8_t pin) {
  return mock::state().readHook ? mock::state().readHook(pin) : mock::state().level[pin];
}

// 真实平台上 unsigned long 是 32 位；电脑上是 64 位，这里直接返回 uint32_t，行为与板子一致
inline uint32_t micros() { return static_cast<uint32_t>(mock::state().nowUs); }
inline uint32_t millis() { return static_cast<uint32_t>(mock::state().nowUs / 1000u); }
inline void delayMicroseconds(unsigned int us) { mock::advanceUs(us); }
inline void delay(uint32_t ms) { mock::advanceMs(ms); }
inline void yield() { mock::advanceUs(100); }

inline uint32_t pulseIn(uint8_t pin, uint8_t state, uint32_t timeout = 1000000UL) {
  (void)pin;
  (void)state;
  mock::State& s = mock::state();
  s.pulseInCalls++;
  s.pulseInTimeout = timeout;
  mock::advanceUs(s.pulseInResult ? s.pulseInResult : timeout);
  return s.pulseInResult;
}

inline int digitalPinToInterrupt(int pin) {
  return pin >= 0 && pin < mock::kPins && mock::state().irqCapable[pin] ? pin : NOT_AN_INTERRUPT;
}
inline void attachInterrupt(int irq, void (*fn)(), MockIrqMode mode) {
  mock::state().isr[irq] = fn;
  mock::state().isrMode[irq] = mode;
}
inline void detachInterrupt(int irq) { mock::state().isr[irq] = nullptr; }
inline void noInterrupts() { mock::state().interruptsDisabled++; }
inline void interrupts() { mock::state().interruptsDisabled--; }

namespace mock {
inline void recordPwm(int pin, uint32_t duty, uint8_t bits) {
  State& s = state();
  s.duty[pin] = duty;
  s.bits[pin] = bits;
  s.pwmAttached[pin] = true;
}
}  // namespace mock

#if defined(MOCK_ESP32_CORE) && MOCK_ESP32_CORE >= 3
inline bool ledcAttach(uint8_t pin, uint32_t freq, uint8_t bits) {
  mock::State& s = mock::state();
  s.bits[pin] = bits;
  s.freq[pin] = freq;
  return true;
}
inline bool ledcWrite(uint8_t pin, uint32_t duty) {
  mock::recordPwm(pin, duty, mock::state().bits[pin]);
  return true;
}
#elif defined(MOCK_ESP32_CORE)
inline uint32_t ledcSetup(uint8_t ch, uint32_t freq, uint8_t bits) {
  mock::State& s = mock::state();
  s.ledcChannelBits[ch] = bits;
  s.ledcChannelFreq[ch] = freq;
  return freq;
}
inline void ledcAttachPin(uint8_t pin, uint8_t ch) {
  mock::State& s = mock::state();
  s.ledcChannelPin[ch] = pin;
  s.bits[pin] = s.ledcChannelBits[ch];
  s.freq[pin] = s.ledcChannelFreq[ch];
}
inline void ledcWrite(uint8_t ch, uint32_t duty) {
  mock::State& s = mock::state();
  int pin = s.ledcChannelPin[ch];
  if (pin >= 0) mock::recordPwm(pin, duty, s.ledcChannelBits[ch]);
}
#endif
#if defined(MOCK_ESP32_CORE)
// ESP32 核心 2.0 起也提供 analogWrite（内部同样走 LEDC）
inline void analogWrite(uint8_t pin, int value) { mock::recordPwm(pin, static_cast<uint32_t>(value), 8); }
#else
#if defined(MOCK_ARCH_STM32)
inline void analogWriteResolution(int bits) { mock::state().globalBits = static_cast<uint8_t>(bits); }
inline void analogWriteFrequency(uint32_t freq) { mock::state().globalFreq = freq; }
#elif defined(MOCK_ARCH_MBED)
// mbed 核心：analogWrite 第一次用到某个引脚时 new 一个 mbed::PwmOut（500Hz），存在引脚表里
namespace mbed {
class PwmOut {
 public:
  explicit PwmOut(int pin) : pin_(pin) { period_us(2000); }
  void period_us(int us) {
    periodUs_ = us;
    mock::state().freq[pin_] = us > 0 ? static_cast<uint32_t>(1000000 / us) : 0;
  }
  void write(float v) { mock::recordPwm(pin_, static_cast<uint32_t>(v * 65535.0f + 0.5f), 16); }
  int periodUs() const { return periodUs_; }

 private:
  int pin_;
  int periodUs_ = 0;
};
}  // namespace mbed
namespace mock {
inline mbed::PwmOut*& mbedPwm(int pin) {
  static mbed::PwmOut* table[kPins] = {};
  return table[pin];
}
inline int& mbedWriteResolution() {
  static int bits = 8;
  return bits;
}
}  // namespace mock
inline void analogWriteResolution(int bits) { mock::mbedWriteResolution() = bits; }
inline void analogWrite(uint8_t pin, int value) {
  mbed::PwmOut*& pwm = mock::mbedPwm(pin);
  if (pwm == nullptr) pwm = new mbed::PwmOut(pin);  // 和核心一样不释放
  pwm->write(static_cast<float>(value) / static_cast<float>((1 << mock::mbedWriteResolution()) - 1));
}
#elif defined(MOCK_ARCH_ESP8266) || defined(MOCK_ARCH_RP2040)
inline void analogWriteFreq(uint32_t freq) { mock::state().globalFreq = freq; }
inline void analogWriteRange(uint32_t range) {
  uint8_t bits = 0;
  while ((1ul << bits) - 1ul < range) bits++;
  mock::state().globalBits = bits;
}
#endif
#if !defined(MOCK_ARCH_MBED)
inline void analogWrite(uint8_t pin, int value) {
  mock::recordPwm(pin, static_cast<uint32_t>(value), mock::state().globalBits);
  mock::state().freq[pin] = mock::state().globalFreq;
}
#endif
#endif

// ---------- tone ----------
inline void tone(uint8_t pin, unsigned int hz, unsigned long duration = 0) {
  (void)duration;
  mock::state().toneHz[pin] = hz;
  mock::state().toneCalls++;
}
inline void noTone(uint8_t pin) {
  if (mock::state().toneHz[pin] == 0) mock::state().noToneIdle++;
  mock::state().toneHz[pin] = 0;
  mock::state().noToneCalls++;
}
#if defined(MOCK_ESP32_CORE) && MOCK_ESP32_CORE == 2
inline void setToneChannel(uint8_t channel = 0) { mock::state().toneChannel = channel; }
#endif

// ---------- 编译示例用的最小 Serial / ADC ----------
#define A0 14
#if defined(MOCK_ARCH_STM32)
enum { PA0 = 0, PA1, PA2, PA3, PA4, PA5, PA6, PA7, PA8, PB0 = 16, PB6 = 22, PB7, PB8, PB12 = 28, PB13, PB14, PB15 };
#endif

// F("...")：真核心里字符串放在闪存，类型是 const __FlashStringHelper*；AVR、ESP8266 要用 *_P 函数读
class __FlashStringHelper;
#define F(s) (reinterpret_cast<const __FlashStringHelper*>(s))
#if defined(MOCK_ARCH_ESP8266)
#define vsnprintf_P vsnprintf
#endif

// Arduino 的 String（只有本库测试用到的部分）。真实的 String 有一个给 if (str) 用的转换运算符，
// 返回成员函数指针，能再转成 bool：没有专门重载时，传 String 的调用会悄悄匹配到参数为 bool 的版本
class String {
  typedef void (String::*StringIfHelperType)() const;
  void StringIfHelper() const {}

 public:
  String(const char* s = "") {
    size_t n = strlen(s);
    if (n >= sizeof(buf_)) n = sizeof(buf_) - 1;
    memcpy(buf_, s, n);
    buf_[n] = '\0';
  }
  const char* c_str() const { return buf_; }
  operator StringIfHelperType() const { return buf_[0] ? &String::StringIfHelper : 0; }

 private:
  char buf_[64];
};

// Arduino 的 Print 基类：Serial、WiFiClient 等都继承它，Logger<Print> 靠它接任何输出
#define DEC 10
#define HEX 16
#define OCT 8
#define BIN 2

class Print {
 public:
  size_t print(const char*) { return 0; }
};

namespace mock {
struct FakeSerial : Print {
  using Print::print;
  void begin(unsigned long) {}
  int available() { return 0; }
  int read() { return -1; }
  template <class T>
  size_t print(const T&) {
    return 0;
  }
  template <class T>
  size_t print(const T&, int) {
    return 0;
  }
  template <class T>
  size_t println(const T&) {
    return 0;
  }
  size_t println() { return 0; }
  size_t printf(const char*, ...) { return 0; }
};
}  // namespace mock
static mock::FakeSerial Serial __attribute__((unused));

// Arduino 的 Stream：硬件串口、软件串口、网络客户端的共同基类（ModbusMaster 按它收发）
class Stream : public Print {
 public:
  virtual ~Stream() {}
  virtual int available() = 0;
  virtual int read() = 0;
  virtual size_t write(uint8_t b) = 0;
  virtual size_t write(const uint8_t* p, size_t n) {
    size_t k = 0;
    while (n--) k += write(*p++);
    return k;
  }
  virtual void flush() {}
};

// 示例用到的其他硬件串口：只为编译，不收不发。构造和 begin() 的参数按各核心的写法
#define SERIAL_8N1 0x800001c
class HardwareSerial : public Stream {
 public:
  HardwareSerial() {}
  void begin(unsigned long) {}
#if defined(MOCK_ESP32_CORE)
  void begin(unsigned long, uint32_t, int8_t, int8_t) {}  // ESP32：格式、RX、TX 引脚
#endif
  int available() override { return 0; }
  int read() override { return -1; }
  using Stream::write;
  size_t write(uint8_t) override { return 1; }
};
#if defined(MOCK_ARCH_STM32)
// STM32duino 3.x：HardwareSerial 是 ArduinoCore-API 的抽象基类，具体的串口类是 Uart，按 RX、TX 引脚选 USART
class Uart : public HardwareSerial {
 public:
  Uart(uint32_t, uint32_t) {}
};
#endif
static HardwareSerial Serial1 __attribute__((unused));
#if defined(MOCK_ESP32_CORE)
static HardwareSerial Serial2 __attribute__((unused));
#endif
inline int analogRead(uint8_t pin) { return mock::state().level[pin]; }
#if defined(MOCK_ESP32_CORE)
// ESP32 核心带校准的读法；模拟层直接把 level 当毫伏
inline uint32_t analogReadMilliVolts(uint8_t pin) { return static_cast<uint32_t>(mock::state().level[pin]); }
#endif

#if defined(MOCK_ARCH_ESP8266)
#include "Esp.h"  // 真核心的 Arduino.h 也包含它：ESP 对象（看门狗、复位原因）
#elif defined(MOCK_ARCH_RP2040)
#include "RP2040Support.h"  // 真核心的 Arduino.h 也包含它：rp2040 对象
#endif
