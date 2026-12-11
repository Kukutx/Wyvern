// 模拟量阈值开关：读数平滑后按迟滞区间决定开不开继电器，在阈值附近不会反复开关；
// 再经过 SwitchGuard 保护：泵至少开 2 秒、关 10 秒，连续开满 15 秒强制停 1 分钟（传感器脱落一直报“干”时不会一直抽水）。
// 例：土壤湿度传感器（越干读数越大）低于 30% 湿度开泵、高于 45% 关泵；温控、光控同理。
// 接线：传感器输出接 kSensorPin；继电器模块输入接 kRelayPin（模块是低电平触发时把 kRelayActiveLow 改成 true）。

#include <Wyvern.h>

#if defined(ARDUINO_ARCH_ESP32)
const uint8_t kSensorPin = 34, kRelayPin = 26;
#elif defined(ARDUINO_ARCH_STM32)
const uint8_t kSensorPin = PA0, kRelayPin = PB12;
#elif defined(ARDUINO_ARCH_RP2040)
const uint8_t kSensorPin = 26, kRelayPin = 15;
#else
const uint8_t kSensorPin = A0, kRelayPin = 7;
#endif
const bool kRelayActiveLow = false;
const int kAdcMax = wyvern::kAnalogMax;  // analogRead() 的满量程：ESP32 为 4095，其他为 1023
const int kDryRaw = kAdcMax * 7 / 8;     // 传感器放在空气里的读数，按实测改
const int kWetRaw = kAdcMax / 3;         // 传感器泡在水里的读数，按实测改

wyvern::Ema smooth(0.1f);
wyvern::Hysteresis dry(100.0f - 45.0f, 100.0f - 30.0f);  // 干度 > 70% 想开，< 55% 想关
wyvern::SwitchGuard guard(2000, 10000, 15000, 60000);  // 最短开、最短关、最长连续开、开满后休息（毫秒）
wyvern::Relay pump(kRelayPin, kRelayActiveLow);
wyvern::Every sample(200);
wyvern::Every report(1000);

void setup() {
  Serial.begin(115200);
  pump.begin();
}

void loop() {
  uint32_t now = millis();
  if (!sample.due(now)) return;
  int raw = wyvern::clamp(static_cast<int>(analogRead(kSensorPin)), 0, kAdcMax);
  float moisture = wyvern::mapRangef(smooth.update(static_cast<float>(raw)), static_cast<float>(kDryRaw),
                                     static_cast<float>(kWetRaw), 0.0f, 100.0f);
  bool want = dry.update(100.0f - moisture);
  pump.set(guard.update(want, now));

  if (!report.due(now)) return;
  Serial.print("湿度 ");
  Serial.print(moisture, 1);
  Serial.print(pump.isOn() ? " %  泵开" : " %  泵关");
  if (want != pump.isOn()) {
    Serial.print(guard.tripped() ? "（连续开太久，休息中，还要 " : "（保护中，还要 ");
    Serial.print(guard.waitMs(now) / 1000u);
    Serial.print(" 秒）");
  }
  if (guard.trips() > 0) {
    Serial.print("  已触发保护 ");
    Serial.print(guard.trips());
    Serial.print(" 次");
  }
  Serial.println();
}
