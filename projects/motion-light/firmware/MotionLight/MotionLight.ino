// motion-light：感应夜灯
// 开发板：Arduino Nano。天黑并且有人经过时灯渐亮，人走后延时渐灭。
// 引脚和参数在 config.h；明暗判断、延时、渐变在 light.h，串口命令解析在 app.h（都是纯逻辑，有单元测试）。
//
// 串口（115200）输入 help 查看命令。启动完成时打印一行 READY，
// 仿真测试和自动化脚本以它为准，改动时请保留。

#include <Arduino.h>
#include <Wyvern.h>  // 共享库 libraries/Wyvern：按行读串口、开机秒数

#include "app.h"
#include "config.h"
#include "light.h"

static_assert(LIGHT_DARK_BELOW < LIGHT_BRIGHT_ABOVE, "LIGHT_DARK_BELOW 要小于 LIGHT_BRIGHT_ABOVE，两者之间是回差");
static_assert(LAMP_MAX_DUTY >= 1 && LAMP_MAX_DUTY <= 255, "LAMP_MAX_DUTY 的范围是 1..255");
static_assert(LIGHT_SAMPLES >= 1 && LIGHT_SAMPLES <= 64, "LIGHT_SAMPLES 的范围是 1..64（求和用 16 位）");

static const light::Params kParams = {LIGHT_DARK_BELOW, LIGHT_BRIGHT_ABOVE, LIGHT_CONFIRM_MS,
                                      LAMP_HOLD_MS,     LIGHT_SETTLE_MS,    LAMP_FADE_MS};

static light::Controller g_light(kParams);
static light::Mode g_mode = light::Mode::Auto;
static uint16_t g_reading = 0;
static bool g_motion = false;
static bool g_pirReady = PIR_WARMUP_MS == 0;
static bool g_wasDark = false;
static bool g_wasOn = false;
static bool g_watch = false;

static wyvern::LineReader<SERIAL_LINE_MAX> g_line;
static app::LedMode g_ledMode = app::LedMode::Auto;
static bool g_ledLevel = false;
static wyvern::Uptime g_uptime;

// ---------- 硬件 ----------

static void writeLed(bool on) {
  g_ledLevel = on;
  digitalWrite(PIN_STATUS_LED, (on != (LED_ACTIVE_LOW != 0)) ? HIGH : LOW);
}

static uint16_t readLight() {
  uint16_t sum = 0;
  for (uint8_t i = 0; i < LIGHT_SAMPLES; ++i) sum += static_cast<uint16_t>(analogRead(PIN_LDR));
  return static_cast<uint16_t>((sum + LIGHT_SAMPLES / 2) / LIGHT_SAMPLES);
}

static void writeLamp(uint8_t level) {
  // level 0..255 按 LAMP_MAX_DUTY 缩放；analogWrite(0) 和 analogWrite(255) 会直接输出低、高电平
  const uint16_t duty = static_cast<uint16_t>((static_cast<uint16_t>(level) * LAMP_MAX_DUTY + 127) / 255);
  analogWrite(PIN_LAMP, static_cast<int>(duty));
}

// ---------- 状态输出 ----------

static const char* modeName(light::Mode mode) {
  switch (mode) {
    case light::Mode::On:
      return "on";
    case light::Mode::Off:
      return "off";
    case light::Mode::Auto:
    default:
      return "auto";
  }
}

static const char* ledModeName(app::LedMode mode) {
  switch (mode) {
    case app::LedMode::On:
      return "on";
    case app::LedMode::Off:
      return "off";
    case app::LedMode::Auto:
    default:
      return "auto";
  }
}

static void printBool(const __FlashStringHelper* key, bool v) {
  Serial.print(key);
  Serial.print(v ? F("true") : F("false"));
}

// 状态统一输出成一行 JSON，方便电脑端脚本解析
static void printStatus() {
  Serial.print(F("{\"fw\":\"" FW_VERSION "\",\"uptime_s\":"));
  Serial.print(g_uptime.update(millis()));
  Serial.print(F(",\"mode\":\""));
  Serial.print(modeName(g_mode));
  Serial.print(F("\",\"light\":"));
  Serial.print(g_reading);
  printBool(F(",\"dark\":"), g_light.dark());
  printBool(F(",\"motion\":"), g_motion);
  printBool(F(",\"pir_ready\":"), g_pirReady);
  Serial.print(F(",\"lamp\":"));
  Serial.print(g_light.level());
  Serial.print(F(",\"hold_s\":"));
  Serial.print((g_light.holdLeftMs() + 999) / 1000);
  Serial.print(F(",\"led\":\""));
  Serial.print(ledModeName(g_ledMode));
  Serial.println(F("\"}"));
}

static void printHelp() {
  Serial.println(F("命令："));
  Serial.println(F("  help              显示本帮助"));
  Serial.println(F("  status            打印状态（JSON）"));
  Serial.println(F("  mode auto|on|off  自动 / 常亮 / 常灭"));
  Serial.println(F("  watch on|off      每秒打印状态，标定光线阈值时用"));
  Serial.println(F("  led on|off|auto   板载 LED 常亮 / 常灭 / 心跳"));
}

static void setMode(light::Mode mode) {
  g_mode = mode;
  Serial.print(F("ok，模式："));
  Serial.println(modeName(mode));
}

static void handleLine(const char* line) {
  switch (app::parseCommand(line)) {
    case app::Cmd::None:
      break;
    case app::Cmd::Help:
      printHelp();
      break;
    case app::Cmd::Status:
      printStatus();
      break;
    case app::Cmd::ModeAuto:
      setMode(light::Mode::Auto);
      break;
    case app::Cmd::ModeOn:
      setMode(light::Mode::On);
      break;
    case app::Cmd::ModeOff:
      setMode(light::Mode::Off);
      break;
    case app::Cmd::WatchOn:
      g_watch = true;
      Serial.println(F("ok"));
      break;
    case app::Cmd::WatchOff:
      g_watch = false;
      Serial.println(F("ok"));
      break;
    case app::Cmd::LedOn:
      g_ledMode = app::LedMode::On;
      Serial.println(F("ok"));
      break;
    case app::Cmd::LedOff:
      g_ledMode = app::LedMode::Off;
      Serial.println(F("ok"));
      break;
    case app::Cmd::LedAuto:
      g_ledMode = app::LedMode::Auto;
      Serial.println(F("ok"));
      break;
    case app::Cmd::Unknown:
    default:
      Serial.print(F("未知命令："));
      Serial.println(line);
      Serial.println(F("输入 help 查看可用命令"));
      break;
  }
}

// ---------- 控制 ----------

static void control(uint32_t now) {
  g_reading = readLight();
#if PIR_WARMUP_MS > 0
  // millis() 从 0 开始数，这里比较的就是开机后的时间；预热结束后 g_pirReady 不再变回 false，
  // 所以不受 49.7 天回绕影响
  if (!g_pirReady && now >= PIR_WARMUP_MS) {
    g_pirReady = true;
    Serial.println(F("[pir] 预热结束，开始检测"));
  }
#endif
  g_motion = g_pirReady && digitalRead(PIN_PIR) == HIGH;

  const uint8_t level = g_light.update(now, g_reading, g_motion, g_mode);
  writeLamp(level);  // 先动引脚再打印日志，仿真场景按日志检查引脚

  if (g_light.dark() != g_wasDark) {
    g_wasDark = g_light.dark();
    Serial.print(g_wasDark ? F("[light] 天黑了，读数 ") : F("[light] 天亮了，读数 "));
    Serial.println(g_reading);
  }
  if (g_light.on() != g_wasOn) {
    g_wasOn = g_light.on();
    Serial.println(g_wasOn ? F("[lamp] 开") : F("[lamp] 关"));
  }
}

void setup() {
  pinMode(PIN_STATUS_LED, OUTPUT);
  writeLed(false);
  pinMode(PIN_LAMP, OUTPUT);
  writeLamp(0);
  pinMode(PIN_PIR, INPUT);  // HC-SR501 自己驱动输出，不用上拉

  Serial.begin(SERIAL_BAUD);
  Serial.println();
  Serial.println(F(PROJECT_NAME " v" FW_VERSION));
  if (WYVERN_SIM) Serial.println(F("[sim] 仿真模式：按键代替人体传感器，电位器代替光敏电阻"));

  g_reading = readLight();  // 开机先按当前光线定明暗，之后的变化由 control() 打印
  g_light.update(millis(), g_reading, false, g_mode);
  g_wasDark = g_light.dark();
  Serial.print(g_wasDark ? F("[light] 开机时是天黑，读数 ") : F("[light] 开机时是天亮，读数 "));
  Serial.println(g_reading);
  if (!g_pirReady) {
    Serial.print(F("[pir] 预热 "));
    Serial.print(PIR_WARMUP_MS / 1000);
    Serial.println(F(" 秒，这段时间不检测有人"));
  }
  Serial.println(F("READY"));
}

void loop() {
  const uint32_t now = millis();
  g_uptime.update(now);

  while (Serial.available() > 0) {
    if (g_line.feed(static_cast<char>(Serial.read()))) handleLine(g_line.line());
  }

  static uint32_t lastControlMs = 0;
  if (now - lastControlMs >= CONTROL_PERIOD_MS) {
    lastControlMs = now;
    control(now);
  }

  const bool level = app::ledLevel(g_ledMode, now, HEARTBEAT_PERIOD_MS, HEARTBEAT_ON_MS);
  if (level != g_ledLevel) writeLed(level);

  static uint32_t lastWatchMs = 0;
  if (g_watch && now - lastWatchMs >= WATCH_PERIOD_MS) {
    lastWatchMs = now;
    printStatus();
  }

#if STATUS_PERIOD_MS > 0
  static uint32_t lastStatusMs = 0;
  if (now - lastStatusMs >= STATUS_PERIOD_MS) {
    lastStatusMs = now;
    printStatus();
  }
#endif
}
