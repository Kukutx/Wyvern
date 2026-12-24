// 两轮差速小车的最小骨架：串口摇杆指令 → 混控 → 避障拦截 → 斜坡 → H 桥。
// 每条指令有效 500ms，过期自动停车（断联保护）；前方小于 20cm 禁止前进，后退和原地转向不受影响。
//
// 串口监视器（行尾选“换行”）输入 "x,y,速度档"，x 右为正、y 前为正，范围 -100..100；速度档 0..100：
//   0,100,60   前进        0,-100,60  后退        100,0,50   原地右转
// 手敲来不及续期，示例里把串口指令有效期放宽到 3 秒。
//
// 驱动板：ESP32 / Uno / STM32 示例按 TB6612（PWM + 两个方向脚）接，
//         ESP8266 / RP2040 示例按 DRV8833（每个电机两路 PWM）接。改接线只改下面的引脚表。

#include <Wyvern.h>

using namespace wyvern;

#if defined(ARDUINO_ARCH_ESP32)
HBridgeMotor leftMotor = HBridgeMotor::pwmDir(25, 26, 27);
HBridgeMotor rightMotor = HBridgeMotor::pwmDir(13, 32, 33);
const int kStbyPin = 4;
HcSr04 sonar(18, 19);
#elif defined(ARDUINO_ARCH_STM32)
HBridgeMotor leftMotor = HBridgeMotor::pwmDir(PB6, PB12, PB13);
HBridgeMotor rightMotor = HBridgeMotor::pwmDir(PB7, PB14, PB15);
const int kStbyPin = PA8;
HcSr04 sonar(PA0, PA1);
#elif defined(ARDUINO_ARCH_ESP8266)
HBridgeMotor leftMotor = HBridgeMotor::inIn(5, 4);     // NodeMCU D1 / D2
HBridgeMotor rightMotor = HBridgeMotor::inIn(14, 12);  // D5 / D6
const int kStbyPin = -1;
HcSr04 sonar(13, 15);  // D7 / D8
#elif defined(ARDUINO_ARCH_RP2040)
HBridgeMotor leftMotor = HBridgeMotor::inIn(2, 3);
HBridgeMotor rightMotor = HBridgeMotor::inIn(4, 5);
const int kStbyPin = -1;
HcSr04 sonar(6, 7);
#else  // Uno / Nano
HBridgeMotor leftMotor = HBridgeMotor::pwmDir(5, 7, 8);
HBridgeMotor rightMotor = HBridgeMotor::pwmDir(6, 9, 10);
const int kStbyPin = 11;
HcSr04 sonar(4, 2);  // Echo 接 2 号脚才能用中断
#endif

const DriveLimits kLimits = {8, 200, 60};  // 摇杆死区、最大占空比、起步占空比
const int kObstacleCm = 20;
const int kRampStep = 12;          // 每个控制周期占空比最多变化多少
const uint32_t kCommandMs = 3000;  // 指令有效期

LineReader<32> reader;
Lease lease;
Every control(10);
int cmdX = 0, cmdY = 0, cmdSpeed = 0;
Wheels output = {0, 0};

void setup() {
  Serial.begin(115200);
  leftMotor.begin();
  rightMotor.begin();
  if (kStbyPin >= 0) {  // 先让电机处于刹车状态再使能驱动板
    pinMode(static_cast<uint8_t>(kStbyPin), OUTPUT);
    digitalWrite(static_cast<uint8_t>(kStbyPin), HIGH);
  }
  sonar.begin();
  Serial.println("输入 x,y,速度档，例如 0,100,60");
}

void loop() {
  uint32_t now = millis();
  sonar.update(now);

  if (reader.poll(Serial)) {
    int v[3];
    if (parseInts(reader.line(), v, 3) == 3) {
      cmdX = v[0];
      cmdY = v[1];
      cmdSpeed = v[2];
      lease.grant(now, kCommandMs);
    } else {
      Serial.println("格式：x,y,速度档");
    }
  }

  if (!control.due(now)) return;
  Wheels target = lease.active(now) ? arcadeMix(cmdX, cmdY, cmdSpeed, kLimits) : Wheels{0, 0};
  bool blocked = sonar.hasReading() && sonar.cm() < kObstacleCm && isNetForward(target);
  target = blockForward(target, blocked);
  // 被拦截时直接刹停，不走斜坡
  output = blocked ? Wheels{target.left < 0 ? target.left : 0, target.right < 0 ? target.right : 0}
                   : rampToward(output, target, kRampStep);
  leftMotor.set(output.left);
  rightMotor.set(output.right);
}
