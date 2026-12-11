// 门磁监控：门开着超过 30 秒就报警（LED 快闪），关门后恢复。
// 中断里只把“哪一刻、什么电平”放进 IsrQueue，消抖和状态转移都在 loop() 里做；
// 状态机用 StateMachine 计时，每次状态变化从串口打印。看门狗在主循环卡住 4 秒后复位。
// 接线：干簧管（或按键）一端接 kDoorPin，另一端接 GND，使用内部上拉：门关 = 低电平，门开 = 高电平。

#include <Wyvern.h>

#if defined(ARDUINO_ARCH_ESP32)
const uint8_t kDoorPin = 4;
#elif defined(ARDUINO_ARCH_ESP8266)
const uint8_t kDoorPin = 14;  // NodeMCU 的 D5
#elif defined(ARDUINO_ARCH_STM32)
const uint8_t kDoorPin = PB0;
#else
const uint8_t kDoorPin = 2;  // Uno / Nano 只有 2、3 脚能接外部中断
#endif
#ifdef LED_BUILTIN
const uint8_t kAlarmPin = LED_BUILTIN;
#else
const uint8_t kAlarmPin = 13;
#endif

const uint32_t kSettleMs = 30;       // 触点抖动时间：最后一次跳变后稳定这么久才算数
const uint32_t kAlarmMs = 30000;     // 门开着多久报警
const uint32_t kReminderMs = 10000;  // 报警期间每隔多久再提醒一次

enum class Door : uint8_t { Closed, Open, Alarm };

struct Edge {
  uint32_t ms;
  uint8_t level;
};

wyvern::IsrQueue<Edge, 16> edges;
wyvern::StateMachine<Door> door(Door::Closed);
wyvern::Blinker led = wyvern::Blinker::off();
wyvern::Every reminder(kReminderMs, false);
wyvern::Watchdog wdt;

uint8_t lastLevel = LOW;  // 最近一次跳变后的电平
uint32_t lastEdgeMs = 0;
bool pendingEdge = false;

// WYVERN_ISR_ATTR：ESP8266、ESP32 要求中断函数放在 IRAM 里，其他平台为空
void WYVERN_ISR_ATTR onDoorEdge() {
  edges.push(Edge{static_cast<uint32_t>(millis()), static_cast<uint8_t>(digitalRead(kDoorPin))});
}

const char* doorName(Door d) {
  switch (d) {
    case Door::Closed:
      return "关";
    case Door::Open:
      return "开";
    case Door::Alarm:
      return "报警";
  }
  return "?";
}

// 取出中断记下的跳变，返回消抖后门是否开着
bool doorIsOpen(uint32_t now) {
  Edge e;
  while (edges.pop(e)) {
    lastLevel = e.level;
    lastEdgeMs = e.ms;
    pendingEdge = true;
  }
  if (uint8_t lost = edges.takeDropped()) {
    Serial.print("[door] 跳变太密，丢了 ");
    Serial.println(lost);
  }
  static bool open = digitalRead(kDoorPin) == HIGH;
  if (pendingEdge && now - lastEdgeMs >= kSettleMs) {
    pendingEdge = false;
    open = lastLevel == HIGH;
  }
  return open;
}

void setup() {
  Serial.begin(115200);
  pinMode(kDoorPin, INPUT_PULLUP);
  pinMode(kAlarmPin, OUTPUT);
  attachInterrupt(digitalPinToInterrupt(kDoorPin), onDoorEdge, CHANGE);
  if (wyvern::Watchdog::causedLastReset()) Serial.println("[wdt] 上次是看门狗复位");
  if (wdt.begin(4000)) {
    Serial.print("[wdt] 超时 ");
    Serial.print(wdt.timeoutMs());
    Serial.println(" ms");
  }
}

void loop() {
  wdt.feed();
  uint32_t now = static_cast<uint32_t>(millis());
  bool open = doorIsOpen(now);

  switch (door.update(now)) {
    case Door::Closed:
      if (door.entered()) led = wyvern::Blinker::off();
      if (open) door.go(Door::Open, now);
      break;
    case Door::Open:
      if (door.entered()) led = wyvern::Blinker::slow();
      if (!open)
        door.go(Door::Closed, now);
      else if (door.timedOut(now, kAlarmMs))
        door.go(Door::Alarm, now);
      break;
    case Door::Alarm:
      if (door.entered()) {
        led = wyvern::Blinker::fast();
        reminder.restart(now);
      }
      if (!open)
        door.go(Door::Closed, now);
      else if (reminder.due(now))
        Serial.println("[door] 门还开着");
      break;
  }

  if (door.entered() && door.transitions() > 0) {  // 开机时的初始状态不打印
    Serial.print("[door] ");
    Serial.print(doorName(door.previous()));
    Serial.print(" -> ");
    Serial.println(doorName(door.state()));
  }
  digitalWrite(kAlarmPin, led.level(now) ? HIGH : LOW);
}
