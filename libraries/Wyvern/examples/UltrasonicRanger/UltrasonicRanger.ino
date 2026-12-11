// 非阻塞超声波测距 + 中值滤波。测距期间 loop() 不会卡住，LED 闪烁保持均匀。
// 接线：HC-SR04 Trig → PIN_TRIG，Echo → PIN_ECHO（5V 模块接 3.3V 芯片时 Echo 需分压）。

#include <Wyvern.h>

#if defined(ARDUINO_ARCH_ESP32)
const uint8_t PIN_TRIG = 18, PIN_ECHO = 19;
#elif defined(ARDUINO_ARCH_STM32)
const uint8_t PIN_TRIG = PA0, PIN_ECHO = PA1;
#elif defined(ARDUINO_ARCH_ESP8266)
const uint8_t PIN_TRIG = 14, PIN_ECHO = 12;  // NodeMCU D5 / D6
#elif defined(ARDUINO_ARCH_RP2040)
const uint8_t PIN_TRIG = 6, PIN_ECHO = 7;
#else
const uint8_t PIN_TRIG = 4, PIN_ECHO = 2;  // Uno：Echo 接 2 号脚才能用中断
#endif

wyvern::HcSr04 sonar(PIN_TRIG, PIN_ECHO, 300);
wyvern::MedianFilter<float, 3> median;

void setup() {
  Serial.begin(115200);
  bool irq = sonar.begin();
  Serial.println(irq ? "中断方式测距" : "Echo 引脚不支持中断，退回 pulseIn");
}

void loop() {
  if (sonar.update(millis())) {
    if (sonar.hasReading()) {
      Serial.print(median.update(sonar.cm()));
      Serial.println(" cm");
    } else {
      Serial.println("--");
    }
  }
}
