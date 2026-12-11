// 模拟量阈值开关：读数平滑后按迟滞区间控制继电器，在阈值附近不会反复开关。
// 例：土壤湿度传感器（越干读数越大）低于 30% 湿度开泵、高于 45% 关泵；温控、光控同理。

#include <Wyvern.h>

#if defined(ARDUINO_ARCH_ESP32)
const uint8_t kSensorPin = 34, kRelayPin = 26;
const int kAdcMax = 4095;  // ESP32 为 12 位 ADC
#elif defined(ARDUINO_ARCH_STM32)
const uint8_t kSensorPin = PA0, kRelayPin = PB12;
#elif defined(ARDUINO_ARCH_RP2040)
const uint8_t kSensorPin = 26, kRelayPin = 15;
#else
const uint8_t kSensorPin = A0, kRelayPin = 7;
#endif
#if !defined(ARDUINO_ARCH_ESP32)
const int kAdcMax = 1023;  // 10 位 ADC
#endif
const int kDryRaw = kAdcMax * 7 / 8;  // 传感器放在空气里的读数，按实测改
const int kWetRaw = kAdcMax / 3;      // 传感器泡在水里的读数，按实测改

wyvern::Ema smooth(0.1f);
wyvern::Hysteresis dry(100.0f - 45.0f, 100.0f - 30.0f);  // 干度 > 70% 开，< 55% 关
wyvern::Every sample(200);

void setup() {
  Serial.begin(115200);
  pinMode(kRelayPin, OUTPUT);
}

void loop() {
  if (!sample.due(millis())) return;
  int raw = wyvern::clamp(static_cast<int>(analogRead(kSensorPin)), 0, kAdcMax);
  float moisture = wyvern::mapRangef(smooth.update(static_cast<float>(raw)), static_cast<float>(kDryRaw),
                                     static_cast<float>(kWetRaw), 0.0f, 100.0f);
  bool pump = dry.update(100.0f - moisture);
  digitalWrite(kRelayPin, pump ? HIGH : LOW);
  Serial.print("湿度 ");
  Serial.print(moisture, 1);
  Serial.println(pump ? " %  泵开" : " %  泵关");
}
