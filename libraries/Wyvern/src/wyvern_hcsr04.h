#pragma once
// HC-SR04 / HC-SR04P / US-100（脉宽模式）超声波测距，非阻塞。
//
// 常见写法 pulseIn() 会让 loop() 卡住最长约 25ms（前方空旷、等不到回波时），
// 期间网页、WebSocket、控制周期都停摆。这里用 Echo 引脚的电平变化中断记录脉宽，
// update() 只做检查，几微秒就返回。Echo 引脚不支持中断时（如 Uno 的 2、3 以外的脚）
// 自动退回 pulseIn()，超时按量程计算，不会比必要的更久。
//
//   wyvern::HcSr04 sonar(PIN_TRIG, PIN_ECHO);
//   void setup() { sonar.begin(); }
//   void loop()  { if (sonar.update(millis())) Serial.println(sonar.cm()); }
//
// 声速随气温变化（0°C 比 20°C 慢约 3.5%），有温度传感器时用 setTemperature() 校正。
//
// 5V 版模块的 Echo 是 5V 电平，接 ESP32、STM32、RP2040 这类 3.3V 芯片要先分压（1kΩ + 2kΩ）。

#include <Arduino.h>

#include "wyvern_isr.h"

namespace wyvern {

class HcSr04 {
 public:
  static const uint16_t kUsPerCm = 58;  // 声速往返：约 58 微秒/厘米（约 20°C），没设温度时用它

  // maxCm：量程上限，超出视为没测到；periodMs：两次测距的最小间隔，太短会收到上一次的回波
  HcSr04(uint8_t trigPin, uint8_t echoPin, uint16_t maxCm = 400, uint16_t periodMs = 60)
      : trig_(trigPin), echo_(echoPin), maxCm_(maxCm), periodMs_(periodMs) {
    setUsPerCm(static_cast<float>(kUsPerCm));
  }

  // 按气温（°C，限制在 -40~85）校正声速：v = 331.3 + 0.606 × T 米/秒。之后的读数按新声速换算
  void setTemperature(float celsius) {
    if (celsius != celsius) return;  // NaN（温度传感器读失败）时保持原来的值
    float t = celsius < -40.0f ? -40.0f : (celsius > 85.0f ? 85.0f : celsius);
    setUsPerCm(20000.0f / (331.3f + 0.606f * t));  // 往返 2cm ÷ 声速（cm/µs）
  }
  // 当前换算系数：回波每厘米距离对应的微秒数（往返）
  float usPerCm() const { return usPerCm_; }

  // 返回 true 表示用中断方式，false 表示退回 pulseIn
  bool begin() {
    pinMode(trig_, OUTPUT);
    digitalWrite(trig_, LOW);
    pinMode(echo_, INPUT);
    irq_ = attach();
    return irq_;
  }

  // 停用：解除中断、让出中断槽位，之后可以再 begin()
  void end() {
    if (irq_) {
      detachInterrupt(digitalPinToInterrupt(echo_));
      detail::IsrSlots<HcSr04>::release(this);
    }
    irq_ = false;
    waiting_ = false;
  }

  // 每次 loop() 都调用。到时间就发一次测距脉冲；有新读数（含“没测到”）时返回 true。
  bool update(uint32_t nowMs) {
    if (waiting_) return poll();
    if (pinged_ && nowMs - lastPingMs_ < periodMs_) return false;
    pinged_ = true;
    lastPingMs_ = nowMs;
    trigger();
    if (!irq_) {
      finish(pulseIn(echo_, HIGH, timeoutUs()));
      return true;
    }
    waiting_ = true;
    return false;
  }

  // 立即测一次并等结果（阻塞最长约 maxCm × 58µs），舵机扫描这类“转到位就测”的场合用
  float measureNow() {
    while (waiting_ && !poll()) yield();
    lastPingMs_ = millis();
    pinged_ = true;
    trigger();
    if (!irq_) {
      finish(pulseIn(echo_, HIGH, timeoutUs()));
    } else {
      waiting_ = true;
      while (!poll()) yield();
    }
    return cm_;
  }

  // 最近一次距离（厘米）；-1 表示没测到（超出量程、没接、回波丢失）
  float cm() const { return cm_; }
  bool hasReading() const { return cm_ >= 0.0f; }
  // 最近一次读数的时刻（millis）；还没测过时为 0
  uint32_t readingAtMs() const { return readingAtMs_; }
  bool interruptDriven() const { return irq_; }

  // 内部使用：由 Echo 引脚的电平变化中断调用
  void handleInterrupt() {
    if (!armed_) return;
    uint32_t t = micros();
    if (digitalRead(echo_) == HIGH) {
      rise_ = t;
      rose_ = true;
    } else if (rose_) {
      width_ = t - rise_;
      armed_ = false;
      done_ = true;
    }
  }

 private:
  // 回波最晚出现时刻：量程对应的往返时间 + 模块发射 8 个脉冲的准备时间
  uint32_t timeoutUs() const { return maxWidthUs_ + 1000u; }

  void setUsPerCm(float us) {
    usPerCm_ = us;
    maxWidthUs_ = static_cast<uint32_t>(static_cast<float>(maxCm_) * us + 0.5f);
  }

  // 中断方式下检查本次测距是否结束
  bool poll() {
    if (done_) {
      finish(width_);
      return true;
    }
    if (micros() - triggerUs_ > timeoutUs()) {
      armed_ = false;
      finish(0);
      return true;
    }
    return false;
  }

  void trigger() {
    armed_ = false;
    rose_ = false;
    done_ = false;
    digitalWrite(trig_, HIGH);
    delayMicroseconds(10);
    digitalWrite(trig_, LOW);
    triggerUs_ = micros();
    armed_ = true;
  }

  void finish(uint32_t widthUs) {
    waiting_ = false;
    done_ = false;
    readingAtMs_ = millis();
    if (widthUs == 0 || widthUs > maxWidthUs_) {
      cm_ = -1.0f;
    } else {
      cm_ = static_cast<float>(widthUs) / usPerCm_;
    }
  }

  bool attach() {
    if (!detail::pinSupportsInterrupt(echo_)) return false;
    detail::IsrFn fn = detail::IsrSlots<HcSr04>::claim(this);
    if (fn == nullptr) return false;  // 用中断的传感器超过 4 个，这个退回 pulseIn
    attachInterrupt(digitalPinToInterrupt(echo_), fn, CHANGE);
    return true;
  }

  uint8_t trig_, echo_;
  uint16_t maxCm_, periodMs_;
  bool irq_ = false;
  bool pinged_ = false;
  bool waiting_ = false;
  uint32_t lastPingMs_ = 0;
  uint32_t triggerUs_ = 0;
  uint32_t readingAtMs_ = 0;
  uint32_t maxWidthUs_ = 0;  // 量程对应的回波宽度
  float usPerCm_ = 58.0f;
  float cm_ = -1.0f;
  // 以下字段在中断里写
  volatile bool armed_ = false;
  volatile bool rose_ = false;
  volatile bool done_ = false;
  volatile uint32_t rise_ = 0;
  volatile uint32_t width_ = 0;
};

}  // namespace wyvern
