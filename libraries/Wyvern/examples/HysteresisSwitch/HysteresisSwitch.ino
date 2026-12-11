// 模拟量阈值开关：读数平滑后按迟滞区间控制继电器，在阈值附近不会反复开关。
// 例：土壤湿度传感器（越干读数越大）低于 30% 湿度开泵、高于 45% 关泵；温控、光控同理。

#include <Wyvern.h>

#if defined(ARDUINO_ARCH_ESP32)
const uint8_t PIN_SENSOR = 34, PIN_RELAY = 26;
const int ADC_MAX = 4095;  // ESP32 为 12 位 ADC
#elif defined(ARDUINO_ARCH_STM32)
const uint8_t PIN_SENSOR = PA0, PIN_RELAY = PB12;
#elif defined(ARDUINO_ARCH_RP2040)
const uint8_t PIN_SENSOR = 26, PIN_RELAY = 15;
#else
const uint8_t PIN_SENSOR = A0, PIN_RELAY = 7;
#endif
#if !defined(ARDUINO_ARCH_ESP32)
const int ADC_MAX = 1023;  // 10 位 ADC
#endif
const int DRY_RAW = ADC_MAX * 7 / 8;  // 传感器放在空气里的读数，按实测改
const int WET_RAW = ADC_MAX / 3;      // 传感器泡在水里的读数，按实测改

wyvern::Ema smooth(0.1f);
wyvern::Hysteresis dry(100.0f - 45.0f, 100.0f - 30.0f);  // 干度 > 70% 开，< 55% 关
wyvern::Every sample(200);

void setup() {
  Serial.begin(115200);
  pinMode(PIN_RELAY, OUTPUT);
}

void loop() {
  if (!sample.due(millis())) return;
  int raw = wyvern::clamp(static_cast<int>(analogRead(PIN_SENSOR)), 0, ADC_MAX);
  float moisture = wyvern::mapRangef(smooth.update(static_cast<float>(raw)), static_cast<float>(DRY_RAW),
                                     static_cast<float>(WET_RAW), 0.0f, 100.0f);
  bool pump = dry.update(100.0f - moisture);
  digitalWrite(PIN_RELAY, pump ? HIGH : LOW);
  Serial.print("湿度 ");
  Serial.print(moisture, 1);
  Serial.println(pump ? " %  泵开" : " %  泵关");
}
