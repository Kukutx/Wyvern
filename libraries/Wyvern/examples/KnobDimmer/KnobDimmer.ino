// 旋钮调光：EC11 旋钮调 LED 亮度，按一下开关，长按恢复 50%，双击切到最亮。
// 演示 RotaryEncoder（中断计数）、Button（单击 / 双击 / 长按）、PwmOut、Scheduler、Logger。
// 接线：旋钮 A、B 接 kEncA、kEncB，公共端接 GND；旋钮自带的按键一端接 kButtonPin，另一端接 GND；
// LED（串 220Ω 电阻）接 kLedPin。都用芯片内部上拉，不用外接电阻。

#include <Wyvern.h>

#if defined(ARDUINO_ARCH_ESP32)
const uint8_t kEncA = 32, kEncB = 33, kButtonPin = 25, kLedPin = 2;
#elif defined(ARDUINO_ARCH_STM32)
const uint8_t kEncA = PB6, kEncB = PB7, kButtonPin = PB12, kLedPin = PA8;
#elif defined(ARDUINO_ARCH_ESP8266)
const uint8_t kEncA = 14, kEncB = 12, kButtonPin = 13, kLedPin = 2;  // NodeMCU D5 / D6 / D7 / 板载 LED
#elif defined(ARDUINO_ARCH_RP2040)
const uint8_t kEncA = 2, kEncB = 3, kButtonPin = 4, kLedPin = 25;
#else
const uint8_t kEncA = 2, kEncB = 3, kButtonPin = 4, kLedPin = 9;  // Uno：2、3 号脚有中断，9 号脚有 PWM
#endif

const int kStepPercent = 5;  // 每转一格调 5%

wyvern::RotaryEncoder knob(kEncA, kEncB);
wyvern::Button button(kButtonPin, true, true, 20, 300);  // 300ms 内按两下算双击
wyvern::PwmOut led;
wyvern::Scheduler<2> tasks;
wyvern::Logger<Print> logger(Serial, wyvern::LogLevel::Debug);  // 改成 Info 就不打印每 5 秒的统计

int level = 50;  // 亮度 0..100
bool on = true;

void applyLevel() {
  int pct = on ? level : 0;
  led.write(static_cast<uint32_t>(pct) * led.maxDuty() / 100u);
}

void pollInputs() {
  int delta = knob.readDetentDelta();
  if (delta != 0) {
    level = wyvern::clamp(level + delta * kStepPercent, 0, 100);
    on = true;
    applyLevel();
    logger.info("knob", F("亮度 %d%%"), level);
  }
  switch (button.update(millis())) {
    case wyvern::Button::Click:
      on = !on;
      applyLevel();
      logger.info("btn", F("%s"), on ? "开" : "关");
      break;
    case wyvern::Button::DoubleClick:
      level = 100;
      on = true;
      applyLevel();
      logger.info("btn", F("最亮"));
      break;
    case wyvern::Button::LongPress:
      level = 50;
      on = true;
      applyLevel();
      logger.info("btn", F("恢复 50%%"));
      break;
    default:
      break;
  }
}

void report() {
  logger.debug("stat", F("count=%ld errors=%u late=%lums"), knob.count(), static_cast<unsigned>(knob.errors()),
               static_cast<unsigned long>(tasks.maxLateMs()));
}

void setup() {
  Serial.begin(115200);
  bool irq = knob.begin();
  button.begin();
  if (!led.begin(kLedPin, 1000, 8)) logger.error("led", F("引脚 %u 不能输出 PWM"), static_cast<unsigned>(kLedPin));
  applyLevel();
  tasks.every(5, pollInputs);
  tasks.every(5000, report);
  if (irq) {
    logger.info("boot", F("旋钮用中断计数"));
  } else {
    logger.info("boot", F("旋钮引脚不支持中断，改为轮询"));
  }
}

void loop() {
  knob.update();  // 中断模式下什么也不做；轮询模式下要尽量频繁地调用
  tasks.run(millis());
}
