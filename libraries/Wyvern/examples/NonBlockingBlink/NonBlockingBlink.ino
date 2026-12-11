// 不用 delay() 的闪灯 + 按键消抖：按一下按键切换闪烁图案。
// 接线：按键一端接 PIN_BUTTON，另一端接 GND（使用内部上拉）。

#include <Wyvern.h>

#ifdef LED_BUILTIN
const uint8_t PIN_LED = LED_BUILTIN;
#else
const uint8_t PIN_LED = 2;
#endif
#if defined(ARDUINO_ARCH_STM32)
const uint8_t PIN_BUTTON = PA0;
#elif defined(ARDUINO_ARCH_ESP32)
const uint8_t PIN_BUTTON = 0;  // DevKit 上的 BOOT 键
#else
const uint8_t PIN_BUTTON = 4;
#endif

wyvern::Blinker patterns[] = {wyvern::Blinker::slow(), wyvern::Blinker::fast(), wyvern::Blinker::heartbeat()};
const uint8_t kPatterns = sizeof(patterns) / sizeof(patterns[0]);
uint8_t current = 0;
wyvern::Debouncer button(25);
wyvern::Every report(1000);

void setup() {
  Serial.begin(115200);
  pinMode(PIN_LED, OUTPUT);
  pinMode(PIN_BUTTON, INPUT_PULLUP);
}

void loop() {
  uint32_t now = millis();
  if (button.update(digitalRead(PIN_BUTTON) == LOW, now) && button.rose()) {
    current = (current + 1) % kPatterns;
  }
  digitalWrite(PIN_LED, patterns[current].level(now) ? HIGH : LOW);
  if (report.due(now)) {
    Serial.print("pattern ");
    Serial.println(current);
  }
}
