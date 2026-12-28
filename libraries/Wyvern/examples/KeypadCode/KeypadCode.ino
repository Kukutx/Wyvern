// 密码锁：3×4 薄膜键盘输入密码，# 确认、* 清除。密码对了开锁 5 秒（LED 亮，可换成继电器或电磁锁），
// 连续错 3 次锁定 30 秒；10 秒没按键时清掉已输入的部分。
// 演示 Keypad 矩阵键盘、StateMachine 状态计时、Lease 超时、Buzzer 提示音（按键音、开锁、报错，都不阻塞）。
// 接线：键盘 7 根线，前 4 根是行、后 3 根是列，按下面的引脚接；列用内部上拉，不用另接电阻。
// 无源蜂鸣器一端接 kBuzzerPin、另一端接 GND（电流大的蜂鸣器经三极管驱动）。

#include <Wyvern.h>
#include <string.h>

#if defined(ARDUINO_ARCH_ESP32)
const uint8_t kRowPins[] = {13, 14, 27, 26};
const uint8_t kColPins[] = {25, 33, 32};
const uint8_t kBuzzerPin = 4;
#elif defined(ARDUINO_ARCH_ESP8266)
const uint8_t kRowPins[] = {16, 5, 4, 0};  // NodeMCU D0 D1 D2 D3
const uint8_t kColPins[] = {14, 12, 13};   // D5 D6 D7（GPIO16 没有内部上拉，只能当行）
const uint8_t kBuzzerPin = 15;             // D8
#elif defined(ARDUINO_ARCH_STM32)
const uint8_t kRowPins[] = {PB12, PB13, PB14, PB15};
const uint8_t kColPins[] = {PB6, PB7, PB8};
const uint8_t kBuzzerPin = PA8;
#else
const uint8_t kRowPins[] = {9, 8, 7, 6};
const uint8_t kColPins[] = {5, 4, 3};
const uint8_t kBuzzerPin = 10;  // Uno 的 tone() 占定时器 2，3、11 号脚的 PWM 不能再用
#endif
#ifdef LED_BUILTIN
const uint8_t kLockPin = LED_BUILTIN;
#else
const uint8_t kLockPin = 2;
#endif

const char kCode[] = "2580";  // 实际使用时换掉，或用 Settings 存起来
const uint32_t kOpenMs = 5000;
const uint32_t kLockoutMs = 30000;
const uint32_t kIdleMs = 10000;
const uint8_t kMaxTries = 3;

// 提示音：频率 Hz、时长 ms，0 Hz 是停顿
const wyvern::Note kOpenTune[] = {{1047, 80}, {0, 30}, {1319, 80}, {0, 30}, {1568, 150}};
const wyvern::Note kWrongTune[] = {{440, 150}, {0, 60}, {330, 250}};
const wyvern::Note kAlarm[] = {{300, 200}, {0, 200}};

enum class Lock : uint8_t { Locked, Open, Lockout };

wyvern::Keypad<4, 3> keypad(kRowPins, kColPins, "123456789*0#");
wyvern::StateMachine<Lock> lock(Lock::Locked);
wyvern::Lease typing;  // 正在输入：每按一个键续期，过期就清掉已输入的部分
wyvern::Buzzer buzzer(kBuzzerPin);
char entered[9];
uint8_t length = 0;
uint8_t wrongTries = 0;

void clearEntry() {
  length = 0;
  entered[0] = '\0';
}

// 逐个字符比较完再给结果，用时和哪一位错了无关
bool codeMatches() {
  const uint8_t n = static_cast<uint8_t>(sizeof(kCode) - 1);
  uint8_t diff = static_cast<uint8_t>(length ^ n);
  for (uint8_t i = 0; i < n; i++) diff |= static_cast<uint8_t>((i < length ? entered[i] : 0) ^ kCode[i]);
  return diff == 0;
}

void onKey(char k, uint32_t now) {
  typing.grant(now, kIdleMs);
  buzzer.beep(2000, 25, now);  // 按键音；后面的提示音会接着打断它
  if (k == '*') {
    clearEntry();
    Serial.println("[lock] 已清除");
  } else if (k == '#') {
    if (codeMatches()) {
      wrongTries = 0;
      lock.go(Lock::Open, now);
    } else if (++wrongTries >= kMaxTries) {
      lock.go(Lock::Lockout, now);
    } else {
      buzzer.play(kWrongTune, 3, now);
      Serial.print("[lock] 密码不对，还能试 ");
      Serial.println(kMaxTries - wrongTries);
    }
    clearEntry();
  } else if (length < sizeof(entered) - 1) {
    entered[length++] = k;
    entered[length] = '\0';
    Serial.print("[lock] 已输入 ");
    for (uint8_t i = 0; i < length; i++) Serial.print('*');
    Serial.println();
  }
}

void setup() {
  Serial.begin(115200);
  pinMode(kLockPin, OUTPUT);
  keypad.begin();
  buzzer.begin();
  clearEntry();
  Serial.println("[lock] 输入密码后按 #，按 * 清除");
}

void loop() {
  uint32_t now = static_cast<uint32_t>(millis());
  keypad.update(now);
  buzzer.update(now);
  char key = keypad.getKey();

  switch (lock.update(now)) {
    case Lock::Locked:
      if (lock.entered()) digitalWrite(kLockPin, LOW);
      if (key) onKey(key, now);
      if (length > 0 && !typing.active(now)) {
        clearEntry();
        Serial.println("[lock] 输入超时，已清除");
      }
      break;
    case Lock::Open:
      if (lock.entered()) {
        digitalWrite(kLockPin, HIGH);
        buzzer.play(kOpenTune, 5, now);
        Serial.println("[lock] 已开锁");
      }
      if (lock.timedOut(now, kOpenMs)) lock.go(Lock::Locked, now);
      break;
    case Lock::Lockout:
      if (lock.entered()) {
        buzzer.play(kAlarm, 2, now, 5);  // 报警响 5 遍
        Serial.println("[lock] 错误次数太多，锁定 30 秒");
      }
      if (lock.timedOut(now, kLockoutMs)) {
        wrongTries = 0;
        lock.go(Lock::Locked, now);
      }
      break;  // 锁定期间的按键直接丢弃
  }
}
