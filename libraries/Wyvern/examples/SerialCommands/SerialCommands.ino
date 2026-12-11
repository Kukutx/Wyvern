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

void loop() {
  if (!reader.poll(Serial)) return;
  int v[3];
  int n = wyvern::parseInts(reader.line(), v, 3);
  if (n == 3 && v[0] == 1) {
    pinMode(v[1], OUTPUT);
    digitalWrite(v[1], v[2] ? HIGH : LOW);
    Serial.println("ok");
  } else if (n == 3 && v[0] == 2) {
    pinMode(v[1], OUTPUT);
    analogWrite(v[1], wyvern::clamp(v[2], 0, 255));
    Serial.println("ok");
  } else if (n == 1 && v[0] == 3) {
    Serial.println(millis());
  } else {
    Serial.println(reader.overflowed() ? "太长" : "格式不对");
  }
}
