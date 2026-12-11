// fan-controller：4 针 PWM 风扇温控
// 开发板：STM32F411CE Black Pill。引脚和参数在 config.h；调速和保护规则在 fan.h（纯逻辑，有单元测试）。
//
// 串口（115200，板上的 USB-C）输入 help 查看命令。启动完成时打印一行 READY，
// 自动化脚本以它为准，改动时请保留。

#include <Arduino.h>
#include <Wyvern.h>  // 共享库 libraries/Wyvern：按行读串口、开机秒数、CRC
#include <EEPROM.h>  // 用其中的闪存模拟 EEPROM 接口（stm32_eeprom.h）

#include "app.h"
#include "config.h"
#include "fan.h"
#include "settings.h"

namespace {

const fan::Point kDefaultPoints[] = FAN_CURVE_DEFAULT;
const size_t kDefaultCount = sizeof(kDefaultPoints) / sizeof(kDefaultPoints[0]);
static_assert(kDefaultCount >= 2 && kDefaultCount <= fan::kMaxPoints, "FAN_CURVE_DEFAULT 要有 2 到 6 个点");
static_assert(FAN_MIN_DUTY <= fan::kMaxMinDuty, "FAN_MIN_DUTY 不能超过 60");

const fan::Policy kPolicy = {
    FAN_MIN_DUTY,     FAN_ALLOW_STOP != 0, FAN_STOP_BELOW_C, FAN_START_ABOVE_C, FAN_KICK_MS,
    FAN_FALL_STEP_MS, STALL_RPM,           STALL_SPINUP_MS,  STALL_MS,
};

}  // namespace

// 出厂设置（config.h）。放在匿名命名空间外：.ino 会给顶层函数自动生成原型
settings::Settings defaultSettings() {
  settings::Settings s = {};
  s.curve.count = static_cast<uint8_t>(kDefaultCount);
  for (size_t i = 0; i < kDefaultCount; ++i) s.curve.pts[i] = kDefaultPoints[i];
  s.minDuty = FAN_MIN_DUTY;
  return s;
}

namespace {

fan::Controller g_ctrl(defaultSettings().curve, kPolicy);
wyvern::LineReader<SERIAL_LINE_MAX> g_line;
wyvern::Uptime g_uptime;

HardwareTimer* g_pwmTimer = nullptr;
uint32_t g_pwmChannel = 0;

volatile uint32_t g_tachPulses = 0;
fan::PulseFilter g_tachFilter;  // 只在中断里用

int16_t g_manual = fan::kAuto;
float g_tempC = NAN;
uint16_t g_rpm = 0;
bool g_watch = false;
bool g_ledLevel = false;
bool g_lastSensorFault = false;
bool g_lastStalled = false;
uint32_t g_lastSampleMs = 0;

}  // namespace

// ---------- 硬件 ----------

void tachIsr() {
  if (g_tachFilter.accept(micros(), TACH_MIN_GAP_US)) g_tachPulses = g_tachPulses + 1;
}

// 25 kHz 硬件 PWM：用 PA8 所在的定时器通道，占空比改的是比较寄存器，CPU 不参与翻转
void pwmBegin() {
  const PinName pn = digitalPinToPinName(PIN_FAN_PWM);
  TIM_TypeDef* instance = static_cast<TIM_TypeDef*>(pinmap_peripheral(pn, PinMap_TIM));
  g_pwmChannel = STM_PIN_CHANNEL(pinmap_function(pn, PinMap_TIM));
  g_pwmTimer = new HardwareTimer(instance);
  g_pwmTimer->setPWM(g_pwmChannel, PIN_FAN_PWM, PWM_FREQ_HZ, 100);  // 上电先全速，温度读到之前不让风扇停着
#if PWM_OPEN_DRAIN
  LL_GPIO_SetPinOutputType(get_GPIO_Port(STM_PORT(pn)), STM_LL_GPIO_PIN(pn), LL_GPIO_OUTPUT_OPENDRAIN);
#endif
}

void pwmWrite(uint8_t duty) { g_pwmTimer->setCaptureCompare(g_pwmChannel, duty, PERCENT_COMPARE_FORMAT); }

float readTemperature() {
  uint32_t sum = 0;
  for (int i = 0; i < NTC_SAMPLES; ++i) sum += static_cast<uint32_t>(analogRead(PIN_NTC));
  const fan::Ntc ntc = {NTC_SERIES_OHM, NTC_R25_OHM, NTC_BETA};
  return fan::ntcCelsius((sum + NTC_SAMPLES / 2) / NTC_SAMPLES, (1UL << ADC_BITS) - 1, ntc);
}

uint32_t takeTachPulses() {
  noInterrupts();
  const uint32_t n = g_tachPulses;
  g_tachPulses = 0;
  interrupts();
  return n;
}

void writeLed(bool on) {
  g_ledLevel = on;
  digitalWrite(PIN_STATUS_LED, (on != (LED_ACTIVE_LOW != 0)) ? HIGH : LOW);
}

// ---------- 设置存取 ----------
// 闪存模拟 EEPROM：先把整页读进缓冲，改完一次写回。逐字节写的话每个字节都要擦一次扇区。

bool loadSettings(settings::Settings& out) {
  uint8_t buf[settings::kSize];
  eeprom_buffer_fill();
  for (size_t i = 0; i < settings::kSize; ++i) buf[i] = eeprom_buffered_read_byte(i);
  return settings::decode(buf, sizeof(buf), out);
}

void saveSettings(const settings::Settings& s) {
  uint8_t buf[settings::kSize];
  settings::encode(s, buf);
  eeprom_buffer_fill();
  for (size_t i = 0; i < settings::kSize; ++i) eeprom_buffered_write_byte(i, buf[i]);
  eeprom_buffer_flush();
}

settings::Settings currentSettings() {
  settings::Settings s = {};
  s.curve = g_ctrl.curve();
  s.minDuty = g_ctrl.policy().minDuty;
  return s;
}

void applySettings(const settings::Settings& s) {
  g_ctrl.setCurve(s.curve);
  g_ctrl.setMinDuty(s.minDuty);
}

// ---------- 串口输出 ----------

void printCurve() {
  const fan::Curve& c = g_ctrl.curve();
  Serial.print(F("curve"));
  for (size_t i = 0; i < c.count; ++i) {
    Serial.print(' ');
    Serial.print(c.pts[i].tempC);
    Serial.print(':');
    Serial.print(c.pts[i].duty);
  }
  Serial.print(F("  minduty "));
  Serial.println(g_ctrl.policy().minDuty);
}

// 状态统一输出成一行 JSON，方便电脑端脚本解析；温度读不到时是 null
void printStatus() {
  Serial.print(F("{\"fw\":\"" FW_VERSION "\",\"uptime_s\":"));
  Serial.print(g_uptime.update(millis()));
  Serial.print(F(",\"temp_c\":"));
  if (isnan(g_tempC)) {
    Serial.print(F("null"));
  } else {
    Serial.print(g_tempC, 1);
  }
  Serial.print(F(",\"rpm\":"));
  Serial.print(g_rpm);
  Serial.print(F(",\"duty\":"));
  Serial.print(g_ctrl.duty());
  Serial.print(F(",\"mode\":\""));
  Serial.print(g_manual == fan::kAuto ? "auto" : "manual");
  Serial.print(F("\",\"state\":\""));
  Serial.print(fan::stateName(g_ctrl.state()));
  Serial.print(F("\",\"sensor_ok\":"));
  Serial.print(g_ctrl.sensorFault() ? "false" : "true");
  Serial.print(F(",\"stall\":"));
  Serial.print(g_ctrl.stalled() ? "true" : "false");
  Serial.print(F(",\"min_duty\":"));
  Serial.print(g_ctrl.policy().minDuty);
  Serial.println('}');
}

void printHelp() {
  Serial.println(F("命令："));
  Serial.println(F("  help                     显示本帮助"));
  Serial.println(F("  status                   打印状态（JSON）"));
  Serial.println(F("  watch on|off             每秒自动打印状态"));
  Serial.println(F("  curve                    显示温度曲线"));
  Serial.println(F("  curve 25:20 45:70 55:100 设置曲线：温度:占空比，2 到 6 个点"));
  Serial.println(F("  minduty 20               风扇能稳定转的最低占空比（0-60）"));
  Serial.println(F("  fan 0-100 | fan auto     固定占空比（调试用）/ 回到自动"));
  Serial.println(F("  save                     保存曲线和最低占空比（断电不丢）"));
  Serial.println(F("  defaults                 恢复出厂曲线（save 后才写入）"));
}

void handleLine(const char* line) {
  const app::Command c = app::parseCommand(line);
  switch (c.cmd) {
    case app::Cmd::None:
      break;
    case app::Cmd::Help:
      printHelp();
      break;
    case app::Cmd::Status:
      printStatus();
      break;
    case app::Cmd::WatchOn:
      g_watch = true;
      Serial.println(F("ok"));
      break;
    case app::Cmd::WatchOff:
      g_watch = false;
      Serial.println(F("ok"));
      break;
    case app::Cmd::ShowCurve:
      printCurve();
      break;
    case app::Cmd::SetCurve:
      g_ctrl.setCurve(c.curve);
      printCurve();
      Serial.println(F("ok（输入 save 保存）"));
      break;
    case app::Cmd::MinDuty:
      g_ctrl.setMinDuty(c.value);
      printCurve();
      Serial.println(F("ok（输入 save 保存）"));
      break;
    case app::Cmd::FanAuto:
      g_manual = fan::kAuto;
      Serial.println(F("ok：自动调速"));
      break;
    case app::Cmd::FanManual:
      g_manual = c.value;
      Serial.println(F("ok：固定占空比，输入 fan auto 回到自动"));
      break;
    case app::Cmd::Save:
      Serial.println(F("[cfg] 正在写闪存，会停顿一两秒……"));
      Serial.flush();
      saveSettings(currentSettings());
      Serial.println(F("[cfg] 已保存"));
      break;
    case app::Cmd::Defaults:
      applySettings(defaultSettings());
      printCurve();
      Serial.println(F("ok：已恢复出厂曲线（输入 save 保存）"));
      break;
    case app::Cmd::BadArgs:
      Serial.print(F("参数不对："));
      Serial.println(line);
      Serial.println(F("输入 help 查看用法"));
      break;
    case app::Cmd::Unknown:
    default:
      Serial.print(F("未知命令："));
      Serial.println(line);
      Serial.println(F("输入 help 查看可用命令"));
      break;
  }
}

// 每个采样周期：测温度、算转速、更新占空比，故障出现和消失时各打印一行
void sample(uint32_t now) {
  const uint32_t window = now - g_lastSampleMs;
  g_lastSampleMs = now;
  g_rpm = fan::rpmFromPulses(takeTachPulses(), window, TACH_PULSES_PER_REV);
  g_tempC = readTemperature();
  pwmWrite(g_ctrl.update(now, g_tempC, g_rpm, g_manual));

  if (g_ctrl.sensorFault() != g_lastSensorFault) {
    g_lastSensorFault = g_ctrl.sensorFault();
    Serial.println(g_lastSensorFault ? F("[temp] 温度读不到（NTC 开路或短路），自动模式全速运行")
                                     : F("[temp] 温度恢复正常"));
  }
  if (g_ctrl.stalled() != g_lastStalled) {
    g_lastStalled = g_ctrl.stalled();
    if (g_lastStalled) {
      Serial.print(F("[fan] 风扇不转（"));
      Serial.print(g_rpm);
      Serial.println(F(" RPM），检查是否卡住、测速线是否接好；自动模式已全速运行"));
    } else {
      Serial.println(F("[fan] 转速恢复正常"));
    }
  }
  if (g_watch) printStatus();
}

void setup() {
  pinMode(PIN_STATUS_LED, OUTPUT);
  writeLed(false);
  pwmBegin();

  pinMode(PIN_FAN_TACH, INPUT);  // 外接 10k 上拉；没接外部上拉时可以改成 INPUT_PULLUP（内部约 40k，偏弱）
  attachInterrupt(digitalPinToInterrupt(PIN_FAN_TACH), tachIsr, FALLING);
  analogReadResolution(ADC_BITS);

  Serial.begin(SERIAL_BAUD);
  // 原生 USB 串口：最多等 2 秒让电脑打开串口，免得开机信息丢失；没接电脑时照常运行
  for (const uint32_t t0 = millis(); !Serial && millis() - t0 < 2000UL;) {
    delay(10);
  }
  Serial.println();
  Serial.println(F(PROJECT_NAME " v" FW_VERSION));

  settings::Settings s = defaultSettings();
  if (loadSettings(s)) {
    Serial.println(F("[cfg] 已读取保存的曲线"));
  } else {
    Serial.println(F("[cfg] 没有保存的曲线，用出厂值"));
  }
  applySettings(s);
  printCurve();

  g_lastSampleMs = millis();
  takeTachPulses();
  sample(g_lastSampleMs);
  Serial.println(F("READY"));
}

void loop() {
  const uint32_t now = millis();
  g_uptime.update(now);

  while (Serial.available() > 0) {
    if (g_line.feed(static_cast<char>(Serial.read()))) handleLine(g_line.line());
  }

  if (now - g_lastSampleMs >= SAMPLE_PERIOD_MS) sample(now);

  const bool fault = g_ctrl.sensorFault() || g_ctrl.stalled();
  const bool level = app::ledOn(now, fault, HEARTBEAT_PERIOD_MS, HEARTBEAT_ON_MS);
  if (level != g_ledLevel) writeLed(level);
}
