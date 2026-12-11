// NTC 热敏电阻测温 + 温控输出：超过 kOnC 打开风扇（继电器 / MOS 管），降到 kOffC 以下关闭。
// 演示 ntcResistance / ntcCelsiusBeta、Ema 滤波、Hysteresis 迟滞、RateLimiter 压住重复告警、Logger。
// 接线：VCC → 10kΩ → kNtcPin → 10k NTC（B3950）→ GND。ESP32 的 ADC 线性度一般，要求高时换外置 ADC。

#include <Wyvern.h>

#if defined(ARDUINO_ARCH_ESP32)
const uint8_t kNtcPin = 34, kFanPin = 26;  // 34 在 ADC1 上，开 WiFi 也能用
const int kAdcMax = 4095;
#elif defined(ARDUINO_ARCH_STM32)
const uint8_t kNtcPin = PA0, kFanPin = PB0;
const int kAdcMax = 1023;
#elif defined(ARDUINO_ARCH_ESP8266)
const uint8_t kNtcPin = A0, kFanPin = 5;  // NodeMCU 的 A0 板上已分压到 0~3.3V
const int kAdcMax = 1023;
#elif defined(ARDUINO_ARCH_RP2040)
const uint8_t kNtcPin = 26, kFanPin = 15;
const int kAdcMax = 1023;
#else
const uint8_t kNtcPin = A0, kFanPin = 7;
const int kAdcMax = 1023;
#endif

const float kSeriesOhm = 10000.0f;  // 串联电阻
const float kR25 = 10000.0f;        // NTC 在 25°C 时的阻值
const float kBeta = 3950.0f;        // B 值，看 NTC 规格书
const float kOnC = 35.0f, kOffC = 32.0f;

wyvern::Ema adc(0.1f);
wyvern::Hysteresis fan(kOffC, kOnC);
wyvern::Every sample(50), report(1000);
wyvern::RateLimiter sensorAlarm(10000);
wyvern::Logger<Print> logger(Serial);

// AVR 的 printf 不支持 %f：乘 10 转成整数，再拆成整数和小数部分
void logTemperature(float c) {
  long t10 = static_cast<long>(c * 10.0f + (c >= 0.0f ? 0.5f : -0.5f));
  long mag = t10 < 0 ? -t10 : t10;
  logger.info("ntc", "%s%ld.%ld °C  风扇%s", t10 < 0 ? "-" : "", mag / 10, mag % 10, fan.state() ? "开" : "关");
}

void setup() {
  Serial.begin(115200);
  pinMode(kFanPin, OUTPUT);
  digitalWrite(kFanPin, LOW);
}

void loop() {
  uint32_t now = millis();
  if (sample.due(now)) adc.update(static_cast<float>(analogRead(kNtcPin)));
  if (!report.due(now)) return;

  float r = wyvern::ntcResistance(static_cast<int>(adc.value() + 0.5f), kAdcMax, kSeriesOhm);
  float c = wyvern::ntcCelsiusBeta(r, kR25, kBeta);
  if (isnan(c)) {
    fan.force(false);  // 读不到温度时关掉输出；如果接的是加热器，这样也不会一直加热
    digitalWrite(kFanPin, LOW);
    if (sensorAlarm.allow(now)) logger.error("ntc", "传感器断线或短路（期间省略 %u 条）", sensorAlarm.suppressed());
    return;
  }
  digitalWrite(kFanPin, fan.update(c) ? HIGH : LOW);
  logTemperature(c);
}
