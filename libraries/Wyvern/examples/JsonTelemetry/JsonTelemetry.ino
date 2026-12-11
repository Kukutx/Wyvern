// 串口遥测：每秒输出一行 JSON（运行秒数、模拟量读数、换算出的电压，以及最近一秒读数的范围、平均和波动）。
// 电脑端按行读、按 JSON 解析即可，例如 Python：for line in ser: data = json.loads(line)
// 演示 JsonBuffer：小数自己格式化，Uno 上也能输出（AVR 的 printf 不支持 %f）；缓冲区不够时不输出半截。
// 电压用 readMilliVolts()：各平台的参考电压和位数由库给出，ESP32 上用核心带校准的读法。
// 统计用 RunningStats：不保存样本，每秒清零一次。

#include <Wyvern.h>

#if defined(ARDUINO_ARCH_ESP32)
const uint8_t kSensorPin = 34;  // ADC1，开 WiFi 也能用
#elif defined(ARDUINO_ARCH_STM32)
const uint8_t kSensorPin = PA0;
#elif defined(ARDUINO_ARCH_ESP8266)
const uint8_t kSensorPin = A0;  // NodeMCU 的 A0 板上已分压到 0~3.3V
#elif defined(ARDUINO_ARCH_RP2040)
const uint8_t kSensorPin = 26;
#else
const uint8_t kSensorPin = A0;
#endif

wyvern::Every sample(20), report(1000);
wyvern::RunningStats stats;
int last = 0;

void setup() { Serial.begin(115200); }

void loop() {
  uint32_t now = millis();
  if (sample.due(now)) {
    last = analogRead(kSensorPin);
    stats.add(static_cast<float>(last));
  }
  if (!report.due(now)) return;

  wyvern::JsonBuffer<160> j;
  j.beginObject();
  j.field("uptime_s", now / 1000);
  j.field("raw", last).field("volts", wyvern::readMilliVolts(kSensorPin, 8) / 1000.0, 3);
  j.beginArray("range").value(stats.lowest(), 0).value(stats.highest(), 0).end();
  j.field("mean", stats.mean(), 1).field("sd", stats.stddev(), 2).field("n", stats.count());
  j.end();
  // {"uptime_s":12,"raw":512,"volts":2.502,"range":[498,530],"mean":511.4,"sd":6.20,"n":50}
  if (j.ok()) Serial.println(j.c_str());
  stats.reset();
}
