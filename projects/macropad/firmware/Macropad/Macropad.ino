// macropad：USB 宏键盘。插上电脑就是一个键盘，按一个键输入快捷键、一段文字或媒体键，不用装驱动。
// 开发板：Raspberry Pi Pico。按键表在 keymap.h，参数在 config.h，纯逻辑在 keys.h（可单元测试）。
//
// 串口（115200，和键盘共用同一根 USB 线）输入 help 查看命令。启动完成时打印一行 READY，
// 仿真测试以它为准，改动时请保留。

#include <Arduino.h>
#include <Wyvern.h>  // 共享库 libraries/Wyvern：按行读串口、开机秒数
#include <Keyboard.h>

#include "app.h"
#include "config.h"
#include "keymap.h"
#include "keys.h"

static wyvern::LineReader<SERIAL_LINE_MAX> g_line;
static wyvern::Uptime g_uptime;
static pad::KeyMachine g_keys[keymap::kKeyCount];
static bool g_test = WYVERN_SIM != 0;  // 测试模式：只打印，不发给电脑（仿真里没有 USB 键盘）
static uint32_t g_sent = 0;
static int g_badKey = -1;

static void writeLed(bool on) { digitalWrite(PIN_STATUS_LED, (on != (LED_ACTIVE_LOW != 0)) ? HIGH : LOW); }

static void pressMods(uint8_t mods) {
  if (mods & pad::kCtrl) Keyboard.press(KEY_LEFT_CTRL);
  if (mods & pad::kShift) Keyboard.press(KEY_LEFT_SHIFT);
  if (mods & pad::kAlt) Keyboard.press(KEY_LEFT_ALT);
  if (mods & pad::kGui) Keyboard.press(KEY_LEFT_GUI);
}

static void perform(const pad::KeyDef& def, pad::Event ev) {
  const pad::Action& a = ev == pad::Event::Hold ? def.hold : def.tap;
  char what[80];
  pad::describe(a, what, sizeof(what));
  Serial.printf("[key] %s %s：%s%s\n", def.label, ev == pad::Event::Hold ? "长按" : "短按", what,
                g_test ? "（测试模式，没有发给电脑）" : "");
  if (g_test) return;
  switch (a.kind) {
    case pad::Kind::Combo:
      pressMods(a.mods);
      Keyboard.press(a.key);
      delay(10);  // 有的软件要看到按键持续一小会儿才认
      Keyboard.releaseAll();
      break;
    case pad::Kind::Text:
      Keyboard.print(a.text);
      break;
    case pad::Kind::Media:
      Keyboard.consumerPress(a.media);
      delay(10);
      Keyboard.consumerRelease();
      break;
    case pad::Kind::None:
    default:
      return;
  }
  ++g_sent;
}

static void printKeys() {
  char tap[80];
  char hold[80];
  for (size_t i = 0; i < keymap::kKeyCount; ++i) {
    const pad::KeyDef& k = keymap::kKeys[i];
    pad::describe(k.tap, tap, sizeof(tap));
    pad::describe(k.hold, hold, sizeof(hold));
    Serial.printf("  GP%-2u %-6s 短按 %-24s 长按 %s\n", static_cast<unsigned>(k.pin), k.label, tap, hold);
  }
}

static void printStatus() {
  char down[keymap::kKeyCount + 1];
  for (size_t i = 0; i < keymap::kKeyCount; ++i) down[i] = g_keys[i].down() ? '1' : '0';
  down[keymap::kKeyCount] = '\0';
  Serial.printf("{\"fw\":\"" FW_VERSION "\",\"uptime_s\":%lu,\"keys\":%u,\"down\":\"%s\",\"test\":%s,\"sent\":%lu}\n",
                static_cast<unsigned long>(g_uptime.update(millis())), static_cast<unsigned>(keymap::kKeyCount),
                down, g_test ? "true" : "false", static_cast<unsigned long>(g_sent));
}

static void printHelp() {
  Serial.println(F("命令："));
  Serial.println(F("  help         显示本帮助"));
  Serial.println(F("  status       打印状态（JSON）"));
  Serial.println(F("  keys         列出每个键的短按、长按动作"));
  Serial.println(F("  test on|off  测试模式：按键只打印，不发给电脑"));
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
    case app::Cmd::Keys:
      printKeys();
      break;
    case app::Cmd::TestOn:
      g_test = true;
      Serial.println(F("ok，测试模式：按键只打印"));
      break;
    case app::Cmd::TestOff:
      if (WYVERN_SIM) {
        Serial.println(F("仿真里没有 USB 键盘，保持测试模式"));
      } else if (g_badKey >= 0) {
        Serial.println(F("keymap.h 有错误，保持测试模式"));
      } else {
        g_test = false;
        Serial.println(F("ok"));
      }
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
  for (size_t i = 0; i < keymap::kKeyCount; ++i) pinMode(keymap::kKeys[i].pin, INPUT_PULLUP);
  if (!WYVERN_SIM) Keyboard.begin(KEYBOARD_LAYOUT);

  Serial.begin(SERIAL_BAUD);
  Serial.println();
  Serial.println(F(PROJECT_NAME " v" FW_VERSION));
  if (WYVERN_SIM) Serial.println(F("[sim] 仿真模式：按键只打印到串口"));
  g_badKey = pad::findBadKey(keymap::kKeys, keymap::kKeyCount);
  if (g_badKey >= 0) {
    g_test = true;  // 配置有错时不往电脑发东西
    Serial.printf("[keymap] 第 %d 个键配置有误（引脚重复、动作为空或短按没有动作），已进入测试模式\n", g_badKey + 1);
  }
  printKeys();
  Serial.println(F("READY"));
}

void loop() {
  const uint32_t now = millis();
  g_uptime.update(now);

  bool anyDown = false;
  for (size_t i = 0; i < keymap::kKeyCount; ++i) {
    const pad::KeyDef& def = keymap::kKeys[i];
    const pad::Event ev = g_keys[i].update(now, digitalRead(def.pin) == LOW, def, DEBOUNCE_MS, HOLD_MS);
    if (ev != pad::Event::None) perform(def, ev);
    anyDown = anyDown || g_keys[i].down();
  }
  writeLed(anyDown);

  while (Serial.available() > 0) {
    if (g_line.feed(static_cast<char>(Serial.read()))) handleLine(g_line.line());
  }
}
