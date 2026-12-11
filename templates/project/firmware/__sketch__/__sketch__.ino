// {{name}}{{#has_title}}：{{title}}{{/has_title}}
// 开发板：{{board_label}}。引脚和参数在 config.h，纯逻辑在 app.h（可单元测试）。
//
// 串口（115200）输入 help 查看命令。启动完成时打印一行 READY，
// 仿真测试和自动化脚本以它为准，改动时请保留。

#include <Arduino.h>
#include <Wyvern.h>  // 共享库 libraries/Wyvern，Arduino IDE 靠这一行找到它

#include "app.h"
#include "config.h"
{{#wifi}}
#include "net.h"
{{/wifi}}

static wyvern::LineReader<SERIAL_LINE_MAX> g_line;
static app::LedMode g_ledMode = app::LedMode::Auto;
static bool g_ledLevel = false;
static wyvern::Uptime g_uptime;

static void writeLed(bool on) {
  g_ledLevel = on;
  digitalWrite(PIN_STATUS_LED, (on != (LED_ACTIVE_LOW != 0)) ? HIGH : LOW);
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

// 状态统一输出成一行 JSON，方便电脑端脚本解析
static void printStatus() {
  Serial.print(F("{\"fw\":\"" FW_VERSION "\",\"uptime_s\":"));
  Serial.print(g_uptime.update(millis()));
  Serial.print(F(",\"led\":\""));
  Serial.print(ledModeName(g_ledMode));
{{#wifi}}
  Serial.print(F("\",\"wifi\":\""));
  Serial.print(net::stateName());
{{/wifi}}
  Serial.println(F("\"}"));
}

static void printHelp() {
  Serial.println(F("命令："));
  Serial.println(F("  help            显示本帮助"));
  Serial.println(F("  status          打印状态（JSON）"));
  Serial.println(F("  led on|off|auto LED 常亮 / 常灭 / 心跳"));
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

void setup() {
  pinMode(PIN_STATUS_LED, OUTPUT);
  writeLed(false);

  Serial.begin(SERIAL_BAUD);
{{#serial_wait}}
  // 原生 USB 串口：最多等 2 秒让电脑打开串口，免得开机信息丢失；没接电脑时照常运行
  for (const uint32_t t0 = millis(); !Serial && millis() - t0 < 2000UL;) {
    delay(10);
  }
{{/serial_wait}}
  Serial.println();
  Serial.println(F(PROJECT_NAME " v" FW_VERSION));
  if (WYVERN_SIM) Serial.println(F("[sim] 仿真模式"));
{{#wifi}}
  net::begin();
{{/wifi}}
  Serial.println(F("READY"));
}

void loop() {
  const uint32_t now = millis();
  g_uptime.update(now);

  while (Serial.available() > 0) {
    switch (g_line.push(static_cast<char>(Serial.read()))) {
      case wyvern::LineResult::Line:
        handleLine(g_line.line());
        break;
      case wyvern::LineResult::TooLong:
        Serial.println(F("命令太长，已忽略"));
        break;
      default:
        break;
    }
  }

  const bool level = app::ledLevel(g_ledMode, now, HEARTBEAT_PERIOD_MS, HEARTBEAT_ON_MS);
  if (level != g_ledLevel) writeLed(level);

#if STATUS_PERIOD_MS > 0
  static uint32_t lastStatusMs = 0;
  if (now - lastStatusMs >= STATUS_PERIOD_MS) {
    lastStatusMs = now;
    printStatus();
  }
#endif
{{#wifi}}

  net::loop(now);
{{/wifi}}
}
