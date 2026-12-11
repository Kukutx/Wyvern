// ble-beacon：电池供电的温湿度信标。醒来 → 测量 → 变化够大就用 BLE 广播 BTHome 包 → 深度睡眠。
// Home Assistant 的 BTHome 集成会自动发现它，不需要 Wi-Fi、网关或配对。
// 开发板：ESP32-C3-DevKitM-1。引脚和参数在 config.h，纯逻辑在 bthome.h、beacon.h（可单元测试）。
//
// 上电或按复位键后有 30 秒调试窗口：串口（115200）输入 help 查看命令，启动完成时打印一行 READY，
// 仿真测试以它为准，改动时请保留。之后进入深度睡眠，定时醒来时串口不再输出。

#include <Arduino.h>
#include <Wyvern.h>  // 共享库 libraries/Wyvern：按行读串口
#include <esp_sleep.h>
#include <esp_system.h>
#if !WYVERN_SIM
#include <BLE.h>
#endif

#include "app.h"
#include "beacon.h"
#include "bthome.h"
#include "config.h"
#include "sensors.h"

// 深度睡眠时保留，冷启动时为全 0（magic 不对，会重新初始化）
RTC_DATA_ATTR static beacon::Memory g_mem;

static wyvern::LineReader<SERIAL_LINE_MAX> g_line;
static bool g_sensorOk = false;
static bthome::Reading g_reading;  // 最近一次测量
static uint32_t g_windowStartMs = 0;
static uint32_t g_lastSendMs = 0;

static beacon::Policy policy() {
  beacon::Policy p;
  p.minDeltaC = MIN_DELTA_C;
  p.minDeltaPct = MIN_DELTA_PCT;
  p.minDeltaBattery = MIN_DELTA_BATTERY;
  p.heartbeatWakes = HEARTBEAT_WAKES;
  return p;
}

static void writeLed(bool on) { digitalWrite(PIN_STATUS_LED, (on != (LED_ACTIVE_LOW != 0)) ? HIGH : LOW); }

static uint32_t readBatteryAdcMv() {
  uint32_t sum = 0;
  for (int i = 0; i < 8; ++i) sum += analogReadMilliVolts(PIN_BATTERY);
  return sum / 8U;
}

static bthome::Reading measure() {
  bthome::Reading r;
  if (g_sensorOk) r = sensors::read();
  if (BATTERY_ENABLED && !WYVERN_SIM) {
    r.batteryMv = beacon::batteryMv(readBatteryAdcMv(), BATTERY_R1, BATTERY_R2);
    r.batteryPct = beacon::liionPercent(r.batteryMv);
  }
  return r;
}

// 广播一次 BTHome 包，持续 ADV_DURATION_MS。仿真里只打印。
static void advertise(const bthome::Reading& r, uint8_t packetId, bool verbose) {
  uint8_t adv[bthome::kLegacyMax];
  const size_t n = bthome::buildAdvert(adv, sizeof(adv), r, packetId, BLE_NAME);
  if (verbose) {
    char hex[2 * bthome::kLegacyMax + 1];
    bthome::toHex(hex, adv, n);
    Serial.printf("[adv] #%u %s\n", static_cast<unsigned>(packetId), hex);
  }
#if !WYVERN_SIM
  static bool ready = false;
  if (!ready) {
    const BTStatus st = BLE.begin(BLE_NAME);
    if (!st) {
      if (verbose) Serial.printf("[ble] 初始化失败：%s\n", st.toString());
      return;
    }
    ready = true;
  }
  BLEAdvertisementData data;
  data.addRaw(adv, n);
  BLEAdvertising a = BLE.getAdvertising();
  a.setAdvertisementData(data);
  a.setType(BLEAdvType::NonConnectable);
  a.setInterval(ADV_INTERVAL_MIN_MS, ADV_INTERVAL_MAX_MS);
  if (verbose) writeLed(true);
  a.start();
  delay(ADV_DURATION_MS);
  a.stop();
  if (verbose) writeLed(false);
#else
  delay(ADV_DURATION_MS);
#endif
}

// 测量一次，按策略决定发不发；force 时一定发
static void cycle(bool force, bool verbose) {
  g_reading = measure();
  const bool send = beacon::onWake(g_mem, g_reading, policy(), force);
  if (verbose) {
    Serial.printf("[read] 温度 %.2f °C，湿度 %.1f %%，电池 %u mV（%u%%）%s\n", g_reading.temperatureC,
                  g_reading.humidityPct, static_cast<unsigned>(g_reading.batteryMv),
                  static_cast<unsigned>(g_reading.batteryPct), send ? "" : "，变化不大，不发");
  }
  if (send) advertise(g_reading, g_mem.packetId, verbose);
}

static void sleepNow() {
  Serial.printf("[sleep] 深度睡眠 %d 秒\n", WAKE_PERIOD_S);
  Serial.flush();
  esp_sleep_enable_timer_wakeup(static_cast<uint64_t>(WAKE_PERIOD_S) * 1000000ULL);
  esp_deep_sleep_start();
}

// JSON 里没有读数写 null（printf 会把 NAN 打成 nan，不是合法 JSON）
static const char* jsonNumber(char* buf, size_t cap, float v, int decimals) {
  if (isnan(v)) return "null";
  snprintf(buf, cap, "%.*f", decimals, v);
  return buf;
}

// 状态统一输出成一行 JSON，方便电脑端脚本解析。wakes 是测量次数（含调试窗口里的）。
static void printStatus() {
  char t[16];
  char h[16];
  Serial.printf(
      "{\"fw\":\"" FW_VERSION "\",\"sensor\":\"%s\",\"sensor_ok\":%s,\"temperature_c\":%s,\"humidity_pct\":%s,"
      "\"battery_mv\":%u,\"battery_pct\":%u,\"packet_id\":%u,\"wakes\":%lu,\"sends\":%lu,\"sensor_fails\":%lu}\n",
      sensors::name(), g_sensorOk ? "true" : "false", jsonNumber(t, sizeof(t), g_reading.temperatureC, 2),
      jsonNumber(h, sizeof(h), g_reading.humidityPct, 1), static_cast<unsigned>(g_reading.batteryMv),
      static_cast<unsigned>(g_reading.batteryPct), static_cast<unsigned>(g_mem.packetId),
      static_cast<unsigned long>(g_mem.wakes), static_cast<unsigned long>(g_mem.sends),
      static_cast<unsigned long>(g_mem.sensorFails));
}

static void printHelp() {
  Serial.println(F("命令："));
  Serial.println(F("  help    显示本帮助"));
  Serial.println(F("  status  打印状态（JSON）"));
  Serial.println(F("  send    立即测量并广播"));
  Serial.println(F("  sleep   结束调试窗口，进入深度睡眠"));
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
    case app::Cmd::Send:
      cycle(true, true);
      g_lastSendMs = millis();
      break;
    case app::Cmd::Sleep:
      if (WYVERN_SIM) {
        Serial.println(F("仿真里不睡眠"));
      } else {
        sleepNow();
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
  const bool wokeFromSleep = esp_reset_reason() == ESP_RST_DEEPSLEEP && beacon::valid(g_mem);
  if (!beacon::valid(g_mem)) beacon::reset(g_mem);
  g_sensorOk = sensors::begin(!wokeFromSleep);

  if (wokeFromSleep && !WYVERN_SIM) {
    // 定时唤醒：不开串口日志，测完、发完就睡，醒着的时间越短越省电
    cycle(false, false);
    sleepNow();
  }

  pinMode(PIN_STATUS_LED, OUTPUT);
  writeLed(false);
  Serial.begin(SERIAL_BAUD);
  delay(200);
  Serial.println();
  Serial.println(F(PROJECT_NAME " v" FW_VERSION));
  if (WYVERN_SIM) Serial.println(F("[sim] 仿真模式：不睡眠，广播包只打印到串口"));
  Serial.printf(g_sensorOk ? "[sensor] %s 就绪\n" : "[sensor] 找不到 %s，检查接线；只发电量\n", sensors::name());
  Serial.printf("[debug] %d 秒调试窗口，每 %d 秒发一次；输入 help 查看命令\n", DEBUG_WINDOW_MS / 1000,
                DEBUG_SEND_PERIOD_MS / 1000);
  Serial.println(F("READY"));
  g_windowStartMs = millis();
  cycle(true, true);
  g_lastSendMs = millis();
}

// 只在调试窗口里运行（仿真里一直运行）
void loop() {
  const uint32_t now = millis();
  while (Serial.available() > 0) {
    if (g_line.feed(static_cast<char>(Serial.read()))) handleLine(g_line.line());
  }
  if (now - g_lastSendMs >= DEBUG_SEND_PERIOD_MS) {
    g_lastSendMs = now;
    cycle(true, true);
  }
  if (!WYVERN_SIM && now - g_windowStartMs >= DEBUG_WINDOW_MS) sleepNow();
}
