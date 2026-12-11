// 串口遥测：每秒输出一行 JSON（运行秒数、模拟量读数、换算出的电压、最近一秒的读数范围）。
// 电脑端按行读、按 JSON 解析即可，例如 Python：for line in ser: data = json.loads(line)
// 演示 JsonBuffer：小数自己格式化，Uno 上也能输出（AVR 的 printf 不支持 %f）；缓冲区不够时不输出半截。

#include <Wyvern.h>

#if defined(ARDUINO_ARCH_ESP32)
const uint8_t kSensorPin = 34;  // ADC1，开 WiFi 也能用
const float kVref = 3.3f;
const int kAdcMax = 4095;
#elif defined(ARDUINO_ARCH_STM32)
const uint8_t kSensorPin = PA0;
const float kVref = 3.3f;
const int kAdcMax = 1023;
#elif defined(ARDUINO_ARCH_ESP8266)
const uint8_t kSensorPin = A0;  // NodeMCU 的 A0 板上已分压到 0~3.3V
const float kVref = 3.3f;
const int kAdcMax = 1023;
#elif defined(ARDUINO_ARCH_RP2040)
const uint8_t kSensorPin = 26;
const float kVref = 3.3f;
const int kAdcMax = 1023;
#else
const uint8_t kSensorPin = A0;
const float kVref = 5.0f;
const int kAdcMax = 1023;
#endif

wyvern::Every sample(20), report(1000);
int lowest = kAdcMax, highest = 0;
int last = 0;

void setup() { Serial.begin(115200); }

void loop() {
  uint32_t now = millis();
  if (sample.due(now)) {
    last = analogRead(kSensorPin);
    if (last < lowest) lowest = last;
    if (last > highest) highest = last;
  }
  if (!report.due(now)) return;

  wyvern::JsonBuffer<128> j;
  j.beginObject();
  j.field("uptime_s", now / 1000);
  j.field("raw", last).field("volts", last * kVref / kAdcMax, 3);
  j.beginArray("range").value(lowest).value(highest).end();
  j.end();
  if (j.ok()) Serial.println(j.c_str());  // {"uptime_s":12,"raw":512,"volts":2.502,"range":[498,530]}
  lowest = kAdcMax;
  highest = 0;
}
