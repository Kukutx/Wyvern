// 串口文本指令：每行一条，逗号分隔的整数。不用 String，不会因为碎片化耗尽内存。
// 在串口监视器（行尾选“换行”）输入：
//   1,13,1    → digitalWrite(13, HIGH)
//   2,9,128   → PWM 输出 128/255
//   3         → 打印运行时间

#include <Wyvern.h>

wyvern::LineReader<32> reader;

void setup() {
  Serial.begin(115200);
  Serial.println("指令：1,引脚,电平 | 2,引脚,占空比 | 3");
}

// 引脚号先查范围：负数或过大的值直接转成 uint8_t 会截断，写到另一个引脚上
bool validPin(int pin) {
#ifdef NUM_DIGITAL_PINS
  return pin >= 0 && pin < static_cast<int>(NUM_DIGITAL_PINS);
#else
  return pin >= 0 && pin <= 255;
#endif
}

void loop() {
  if (!reader.poll(Serial)) return;
  int v[3];
  int n = wyvern::parseInts(reader.line(), v, 3);
  if (n == 3 && (v[0] == 1 || v[0] == 2) && !validPin(v[1])) {
    Serial.println("引脚号不对");
  } else if (n == 3 && v[0] == 1) {
    uint8_t pin = static_cast<uint8_t>(v[1]);
    pinMode(pin, OUTPUT);
    digitalWrite(pin, v[2] ? HIGH : LOW);
    Serial.println("ok");
  } else if (n == 3 && v[0] == 2) {
    uint8_t pin = static_cast<uint8_t>(v[1]);
    pinMode(pin, OUTPUT);
    analogWrite(pin, wyvern::clamp(v[2], 0, 255));
    Serial.println("ok");
  } else if (n == 1 && v[0] == 3) {
    Serial.println(millis());
  } else {
    Serial.println(reader.overflowed() ? "太长" : "格式不对");
  }
}
