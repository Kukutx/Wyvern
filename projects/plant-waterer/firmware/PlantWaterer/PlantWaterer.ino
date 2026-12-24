// plant-waterer：自动浇花控制器
// 开发板：Arduino Uno R3。引脚和出厂参数在 config.h；浇水规则在 controller.h（纯逻辑，有单元测试）。
//
// 串口（115200）输入 help 查看命令。启动完成时打印一行 READY，
// 仿真测试和自动化脚本以它为准，改动时请保留。

#include <Arduino.h>
#include <EEPROM.h>
#include <Wyvern.h>  // 共享库 libraries/Wyvern：按键、消抖、按行读串口、运行时间

#include "config.h"
#include "console.h"
#include "controller.h"
#include "display.h"
#include "settings.h"
#include "soil.h"

#if USE_LCD
#include <LiquidCrystal_I2C.h>
#include <Wire.h>
#endif

namespace {

const int kSettingsAddr = 0;

plant::Settings g_settings;
plant::Controller g_ctrl;
plant::Smoother g_soil(0.2f);   // 只收可信读数，算湿度用
plant::Smoother g_rawAvg(0.2f); // 收全部读数，校准用
// 短按在松开时报（不识别双击），长按在按满 BUTTON_LONG_MS 时报，之后松开不再算短按
wyvern::ButtonLogic g_button(BUTTON_DEBOUNCE_MS, 0, BUTTON_LONG_MS);
wyvern::Debouncer g_tank(2000);  // 浮球开关：状态稳定 2 秒才算数（水面会晃）
wyvern::LineReader<SERIAL_LINE_MAX> g_line;
wyvern::Uptime g_uptime;

int g_raw = -1;
uint8_t g_soilFails = 0;
uint32_t g_lastSoilMs = 0;
plant::Phase g_lastPhase = plant::Phase::Idle;
bool g_stopped = false;  // 本轮是被手动停止的（只影响日志）

#if USE_LCD
LiquidCrystal_I2C g_lcd(LCD_ADDRESS, 16, 2);
char g_lcdShown[2][17];
uint32_t g_lastLcdMs = 0;
#endif

}  // namespace

// ---------- 硬件 ----------

void writePump(bool on) {
  digitalWrite(PIN_PUMP, (on != (PUMP_ACTIVE_LOW != 0)) ? HIGH : LOW);
}

bool tankHasWater() {
#if USE_TANK_SWITCH
  return digitalRead(PIN_TANK) == LOW;  // 浮球开关闭合 = 有水
#else
  return true;
#endif
}

void readSoil() {
  g_raw = analogRead(PIN_SOIL);
  g_rawAvg.add(g_raw);
  if (plant::rawPlausible(g_raw, plant::calibrationOf(g_settings))) {
    g_soilFails = 0;
    g_soil.add(g_raw);
  } else if (g_soilFails < 255) {
    ++g_soilFails;
    if (g_soilFails == SOIL_FAIL_LIMIT) g_soil.reset();
  }
}

// 当前湿度（%），传感器故障时为 NAN
float moisture() {
  if (g_soilFails >= SOIL_FAIL_LIMIT) return NAN;
  return plant::moisturePercent(g_soil.value(), plant::calibrationOf(g_settings));
}

int roundedMoisture() { return static_cast<int>(moisture() + 0.5f); }

// ---------- 参数 ----------

void saveSettings() { EEPROM.put(kSettingsAddr, g_settings); }  // put 只写有变化的字节

void loadSettings() {
  EEPROM.get(kSettingsAddr, g_settings);
  if (!plant::valid(g_settings)) {
    g_settings = plant::defaults();
    saveSettings();
    Serial.println(F("[cfg] EEPROM 里没有有效参数，已写入出厂值"));
  }
}

// ---------- 串口输出 ----------

void printKey(const __FlashStringHelper* key, long value) {
  Serial.print(F(",\""));
  Serial.print(key);
  Serial.print(F("\":"));
  Serial.print(value);
}

void printBool(const __FlashStringHelper* key, bool value) {
  Serial.print(F(",\""));
  Serial.print(key);
  Serial.print(F("\":"));
  Serial.print(value ? F("true") : F("false"));
}

// 一行 JSON。参数字段名与 set 命令一致
void printStatus(uint32_t now) {
  const plant::Settings& s = g_settings;
  Serial.print(F("{\"fw\":\"" FW_VERSION "\",\"uptime_s\":"));
  Serial.print(g_uptime.update(now));
  Serial.print(F(",\"moisture\":"));
  if (isnan(moisture())) {
    Serial.print(F("null"));
  } else {
    Serial.print(roundedMoisture());
  }
  printKey(F("raw"), g_raw);
  Serial.print(F(",\"phase\":\""));
  Serial.print(plant::phaseName(g_ctrl.phase()));
  Serial.print('"');
  printBool(F("pump"), g_ctrl.pumpOn());
  printKey(F("pulse_no"), g_ctrl.pulse());
  printKey(F("remaining_s"), (g_ctrl.remainingMs(now, s) + 999UL) / 1000UL);
  printBool(F("tank"), g_tank.state());
  printKey(F("today_s"), g_ctrl.usedTodayMs() / 1000UL);
  printBool(F("daily_limit"), g_ctrl.dailyLimitReached(s));
  printKey(F("start"), s.startPct);
  printKey(F("target"), s.targetPct);
  printKey(F("pulse"), s.pulseS);
  printKey(F("soak"), s.soakS);
  printKey(F("pulses"), s.maxPulses);
  printKey(F("cooldown"), s.cooldownMin);
  printKey(F("daily"), s.dailyMaxS);
  printKey(F("dry"), s.rawDry);
  printKey(F("wet"), s.rawWet);
  Serial.println('}');
}

void printHelp() {
  Serial.println(F("命令："));
  Serial.println(F("  status           当前状态（一行 JSON）"));
  Serial.println(F("  water            手动浇一次（同短按按键）"));
  Serial.println(F("  stop             停止当前这一轮（浇水时短按按键也可以）"));
  Serial.println(F("  clear            解除锁定（同长按按键）"));
  Serial.println(F("  set <参数> <值>  改参数并保存：start target pulse soak pulses cooldown daily dry wet"));
  Serial.println(F("  cal dry          传感器擦干放在空气里，记录干燥读数"));
  Serial.println(F("  cal wet          传感器插进一杯水里（不超过刻线），记录湿润读数"));
  Serial.println(F("  defaults         恢复出厂参数"));
}

void logPhase(plant::Phase from, plant::Phase to, uint32_t now) {
  const plant::Settings& s = g_settings;
  switch (to) {
    case plant::Phase::Watering:
      Serial.print(F("[pump] 开泵，第 "));
      Serial.print(g_ctrl.pulse());
      Serial.print('/');
      Serial.print(g_ctrl.trigger() == plant::Trigger::Manual ? 1 : s.maxPulses);
      Serial.print(g_ctrl.trigger() == plant::Trigger::Manual ? F(" 次（手动），") : F(" 次（自动），"));
      Serial.print((g_ctrl.remainingMs(now, s) + 999UL) / 1000UL);
      Serial.println(F(" 秒"));
      break;
    case plant::Phase::Soaking:
      Serial.print(F("[pump] 停泵，等 "));
      Serial.print(s.soakS);
      Serial.println(F(" 秒让水渗开"));
      break;
    case plant::Phase::Cooldown:
      if (from == plant::Phase::Watering || from == plant::Phase::Soaking) {
        Serial.print(g_stopped ? F("[cycle] 已停止，湿度 ") : F("[cycle] 本轮结束，湿度 "));
        Serial.print(roundedMoisture());
        Serial.print(F("%，"));
        Serial.print((g_ctrl.remainingMs(now, s) + 59999UL) / 60000UL);
        Serial.println(F(" 分钟内不自动浇水"));
      }
      break;
    case plant::Phase::Idle:
      if (from == plant::Phase::Soaking) {
        Serial.print(F("[cycle] 手动浇水结束，湿度 "));
        Serial.print(roundedMoisture());
        Serial.println('%');
      } else if (from == plant::Phase::Cooldown) {
        Serial.println(F("[cycle] 间隔结束，恢复自动浇水"));
      } else if (from == plant::Phase::TankEmpty) {
        Serial.println(F("[tank] 已加水"));
      } else if (from == plant::Phase::SensorFault) {
        Serial.println(F("[soil] 传感器读数恢复"));
      } else if (from == plant::Phase::Lockout) {
        Serial.println(F("[fault] 已解除锁定"));
      }
      break;
    case plant::Phase::TankEmpty:
      Serial.println(F("[tank] 水箱缺水，水泵停止"));
      break;
    case plant::Phase::SensorFault:
      Serial.print(F("[soil] 传感器读数异常（原始值 "));
      Serial.print(g_raw);
      Serial.println(F("），水泵停止。检查接线，或重新校准"));
      break;
    case plant::Phase::Lockout:
      Serial.print(F("[fault] 浇了 "));
      Serial.print(g_ctrl.pulse());
      Serial.println(F(" 次湿度几乎没变，水泵已锁定。检查水泵、水管和传感器后，长按按键或输入 clear"));
      break;
  }
  if (to != plant::Phase::Watering && to != plant::Phase::Soaking) g_stopped = false;
}

// ---------- 命令 ----------

void calibrate(const char* key) {
  const long raw = static_cast<long>(g_rawAvg.value() + 0.5f);
  if (plant::applySetting(g_settings, key, raw) == plant::SetResult::Ok) {
    saveSettings();
    Serial.print(F("[cfg] "));
    Serial.print(key);
    Serial.print(F(" = "));
    Serial.println(raw);
  } else {
    Serial.print(F("[cfg] 读数 "));
    Serial.print(raw);
    Serial.println(F(" 与另一端太接近（至少差 50），检查传感器是否放对了地方"));
  }
}

void handleLine(const char* line, uint32_t now) {
  const plant::Command c = plant::parseCommand(line);
  switch (c.cmd) {
    case plant::Cmd::None:
      break;
    case plant::Cmd::Help:
      printHelp();
      break;
    case plant::Cmd::Status:
      printStatus(now);
      break;
    case plant::Cmd::Water:
      if (!g_ctrl.manualWater(now, g_settings)) Serial.println(F("[cmd] 现在不能手动浇水（正在浇、缺水、传感器故障或已锁定）"));
      break;
    case plant::Cmd::Stop:
      if (g_ctrl.stop(now, g_settings)) {
        g_stopped = true;
      } else {
        Serial.println(F("[cmd] 现在没有在浇水"));
      }
      break;
    case plant::Cmd::Clear:
      if (!g_ctrl.clearFault(now)) Serial.println(F("[cmd] 没有锁定"));
      break;
    case plant::Cmd::Set:
      switch (plant::applySetting(g_settings, c.key, c.value)) {
        case plant::SetResult::Ok:
          saveSettings();
          Serial.print(F("[cfg] "));
          Serial.print(c.key);
          Serial.print(F(" = "));
          Serial.println(c.value);
          break;
        case plant::SetResult::UnknownKey:
          Serial.println(F("[cfg] 没有这个参数，输入 help 查看"));
          break;
        case plant::SetResult::OutOfRange:
          Serial.println(F("[cfg] 超出范围，未保存（注意 start 要小于 target，dry 和 wet 至少差 50）"));
          break;
      }
      break;
    case plant::Cmd::CalDry:
      calibrate("dry");
      break;
    case plant::Cmd::CalWet:
      calibrate("wet");
      break;
    case plant::Cmd::Defaults:
      g_settings = plant::defaults();
      saveSettings();
      Serial.println(F("[cfg] 已恢复出厂参数"));
      break;
    case plant::Cmd::Unknown:
    default:
      Serial.println(F("未知命令，输入 help 查看"));
      break;
  }
}

// ---------- 显示 ----------

#if USE_LCD
void updateLcd(uint32_t now) {
  if (now - g_lastLcdMs < LCD_REFRESH_MS) return;
  g_lastLcdMs = now;
  plant::View v;
  v.moisture = moisture();
  v.startPct = g_settings.startPct;
  v.targetPct = g_settings.targetPct;
  v.phase = g_ctrl.phase();
  v.pulse = g_ctrl.pulse();
  v.maxPulses = g_ctrl.trigger() == plant::Trigger::Manual ? 1 : g_settings.maxPulses;
  v.remainingS = (g_ctrl.remainingMs(now, g_settings) + 999UL) / 1000UL;
  v.usedTodayS = g_ctrl.usedTodayMs() / 1000UL;
  v.dailyLimit = g_ctrl.dailyLimitReached(g_settings);
  v.altPage = (now / 2000UL) % 2 == 1;
  char line[2][17];
  plant::formatLine1(line[0], v);
  plant::formatLine2(line[1], v);
  for (uint8_t row = 0; row < 2; ++row) {
    if (strcmp(line[row], g_lcdShown[row]) == 0) continue;  // 只重写变化的行，不闪烁
    g_lcd.setCursor(0, row);
    g_lcd.print(line[row]);
    strcpy(g_lcdShown[row], line[row]);
  }
}
#endif

// ---------- 主程序 ----------

void setup() {
  writePump(false);  // 先写电平再设为输出，上电时水泵不会动一下
  pinMode(PIN_PUMP, OUTPUT);
  pinMode(PIN_STATUS_LED, OUTPUT);
  pinMode(PIN_BUTTON, INPUT_PULLUP);
#if USE_TANK_SWITCH
  pinMode(PIN_TANK, INPUT_PULLUP);
#endif
  Serial.begin(SERIAL_BAUD);

  loadSettings();
  for (uint8_t i = 0; i < 5; ++i) readSoil();  // 先读几次，让平滑值有个起点
  g_button.reset(digitalRead(PIN_BUTTON) == LOW, millis());  // 开机时按着的键不算一次按键
  g_tank.reset(tankHasWater());

#if USE_LCD
  g_lcd.init();
#if defined(WIRE_HAS_TIMEOUT)
  Wire.setWireTimeout(3000, true);  // LCD 没接或接触不良时不让 I2C 卡死主循环
#endif
  g_lcd.backlight();
  g_lcd.setCursor(0, 0);
  g_lcd.print(F(PROJECT_NAME));
  g_lcd.setCursor(0, 1);
  g_lcd.print(F("v" FW_VERSION));
  g_lcdShown[0][0] = g_lcdShown[1][0] = '\0';
#endif

  g_ctrl.begin(millis());
  Serial.print(F(PROJECT_NAME " " FW_VERSION));
  Serial.println(WYVERN_SIM ? F("（仿真）") : F(""));
  printStatus(millis());
  Serial.println(F("READY"));
}

void loop() {
  const uint32_t now = millis();
  g_uptime.update(now);

  if (now - g_lastSoilMs >= SOIL_SAMPLE_MS) {
    g_lastSoilMs = now;
    readSoil();
  }
  g_tank.update(tankHasWater(), now);

  // 短按：浇水时停止，否则手动浇一次；长按：解除锁定
  switch (g_button.update(digitalRead(PIN_BUTTON) == LOW, now)) {
    case wyvern::ButtonLogic::Click:
      if (g_ctrl.stop(now, g_settings)) {
        g_stopped = true;
      } else if (!g_ctrl.manualWater(now, g_settings)) {
        Serial.println(F("[button] 现在不能手动浇水"));
      }
      break;
    case wyvern::ButtonLogic::LongPress:
      if (!g_ctrl.clearFault(now)) Serial.println(F("[button] 没有锁定"));
      break;
    default:
      break;
  }

  while (Serial.available() > 0) {
    switch (g_line.push(static_cast<char>(Serial.read()))) {
      case wyvern::LineResult::Line:
        handleLine(g_line.line(), now);
        break;
      case wyvern::LineResult::TooLong:
        Serial.println(F("这一行太长，已丢弃"));
        break;
      default:
        break;
    }
  }

  g_ctrl.update(now, moisture(), g_tank.state(), g_settings);
  writePump(g_ctrl.pumpOn());  // 先动作再打日志，仿真测试看到日志时引脚已经变了
  if (g_ctrl.phase() != g_lastPhase) {
    logPhase(g_lastPhase, g_ctrl.phase(), now);
    g_lastPhase = g_ctrl.phase();
  }

  // 状态灯：水泵工作时常亮；故障时快闪；正常每 2 秒短闪一下
  const plant::Phase p = g_ctrl.phase();
  const bool fault = p == plant::Phase::TankEmpty || p == plant::Phase::SensorFault || p == plant::Phase::Lockout;
  const bool led = g_ctrl.pumpOn() || (fault ? (now / 125UL) % 2 == 0 : now % 2000UL < 60);
  digitalWrite(PIN_STATUS_LED, led ? HIGH : LOW);

#if USE_LCD
  updateLcd(now);
#endif
}
