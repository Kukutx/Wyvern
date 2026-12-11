// 不用 delay() 的闪灯 + 按键消抖：按一下按键切换闪烁图案。
// 接线：按键一端接 kButtonPin，另一端接 GND（使用内部上拉）。

#include <Wyvern.h>

#ifdef LED_BUILTIN
const uint8_t kLedPin = LED_BUILTIN;
#else
const uint8_t kLedPin = 2;
#endif
#if defined(ARDUINO_ARCH_STM32)
const uint8_t kButtonPin = PA0;
#elif defined(ARDUINO_ARCH_ESP32)
const uint8_t kButtonPin = 0;  // DevKit 上的 BOOT 键
#else
const uint8_t kButtonPin = 4;
#endif

wyvern::Blinker patterns[] = {wyvern::Blinker::slow(), wyvern::Blinker::fast(), wyvern::Blinker::heartbeat()};
const uint8_t kPatterns = sizeof(patterns) / sizeof(patterns[0]);
uint8_t current = 0;
wyvern::Debouncer button(25);
wyvern::Every report(1000);

void setup() {
  Serial.begin(115200);
  pinMode(kLedPin, OUTPUT);
  pinMode(kButtonPin, INPUT_PULLUP);
}

void loop() {
  uint32_t now = millis();
  if (button.update(digitalRead(kButtonPin) == LOW, now) && button.rose()) {
    current = static_cast<uint8_t>((current + 1) % kPatterns);
  }
  digitalWrite(kLedPin, patterns[current].level(now) ? HIGH : LOW);
  if (report.due(now)) {
    Serial.print("pattern ");
    Serial.println(current);
  }
}
