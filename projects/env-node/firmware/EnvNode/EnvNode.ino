// env-node：ESP32 环境数据节点。
// 定时读温湿度（和气压），保存 24 小时历史，提供网页仪表盘、JSON/CSV/Prometheus 接口，
// 可选 MQTT 与 Home Assistant 自动发现。说明见 ../../README.md，参数见 config.h。

#include "config.h"
#include "mqtt_link.h"
#include "net.h"
#include "node_logic.h"
#include "report.h"
#include "sensors.h"
#include "state.h"
#include "web.h"

namespace {

struct SerialSink {
  void write(const char* s, size_t n) { Serial.write(reinterpret_cast<const uint8_t*>(s), n); }
};

env::LineBuffer<64> serialLine;
uint32_t nextSampleMs = 0;
uint32_t nextInitMs = 0;
bool sensorReady = false;

}  // namespace

// 传感器没就绪时按 SENSOR_REINIT_MS 的间隔重新初始化（热插拔、接触不良后能自己恢复）
void ensureSensor(uint32_t now) {
  if (sensorReady || !env::reached(now, nextInitMs)) return;
  nextInitMs = now + SENSOR_REINIT_MS;
  sensorReady = sensors::begin();
  Serial.printf(sensorReady ? "[sensor] %s ready\n" : "[sensor] %s not found, check wiring\n",
                sensors::name());
}

void takeSample(uint32_t now) {
  node::State& s = node::state();
  ensureSensor(now);
  const env::Sample raw = sensorReady ? sensors::read() : env::emptySample();
  const env::Sample v = env::calibrate(env::sanitize(raw), TEMP_OFFSET_C, HUM_OFFSET_PCT);
  const bool wasOk = node::sensorOk();

  if (env::usable(v)) {
    s.health.success();
    s.last = v;
    s.lastOkMs = now;
    s.everOk = true;
    s.history.add(now, v);
  } else {
    s.health.failure();
    s.history.tick(now);
    if (!s.health.ok() && sensorReady) {
      sensorReady = false;  // 交给 ensureSensor() 定时重新初始化
      nextInitMs = now + SENSOR_REINIT_MS;
    }
  }

  if (node::sensorOk() != wasOk) {
    Serial.println(node::sensorOk() ? "[sensor] readings OK" : "[sensor] readings failing");
  }
}

void printHelp() {
  Serial.println("commands:");
  Serial.println("  status       current readings (JSON)");
  Serial.println("  history [n]  last n history points as CSV (default 10)");
  Serial.println("  net          Wi-Fi, hotspot and MQTT state");
  Serial.println("  reboot       restart the board");
}

void printNet() {
  const env::Snapshot snap = node::snapshot();
  Serial.printf("node %s, ip %s\n", snap.nodeId, snap.ip);
  if (net::haveSta()) {
    Serial.printf("wifi \"%s\": %s", net::ssid(), snap.wifi ? "connected" : "not connected");
    if (snap.wifi) Serial.printf(", rssi %ld dBm", static_cast<long>(snap.rssi));
    Serial.println();
  } else {
    Serial.println("wifi: not configured");
  }
  Serial.printf("hotspot: %s\n", net::apActive() ? AP_SSID : "off");
  Serial.printf("mqtt: %s\n", mqtt::enabled() ? (snap.mqtt ? "connected" : "not connected") : "disabled");
}

void handleLine(const char* line) {
  const env::Command c = env::parseCommand(line);
  SerialSink sink;
  switch (c.cmd) {
    case env::Cmd::None:
      return;
    case env::Cmd::Help:
      printHelp();
      return;
    case env::Cmd::Status: {
      env::TextOut<SerialSink> o(sink);
      env::writeNowJson(o, node::snapshot());
      o.raw("\r\n");
      return;
    }
    case env::Cmd::History: {
      const size_t n = c.arg < 0 ? 10 : static_cast<size_t>(c.arg > HISTORY_SIZE ? HISTORY_SIZE : c.arg);
      env::TextOut<SerialSink> o(sink);
      env::writeHistoryCsv(o, node::state().history.ring(), n, HISTORY_BUCKET_S, node::historyAgeS());
      return;
    }
    case env::Cmd::Net:
      printNet();
      return;
    case env::Cmd::Reboot:
      Serial.println("rebooting");
      Serial.flush();
      ESP.restart();
      return;
    case env::Cmd::Unknown:
    default:
      Serial.println("unknown command, type help");
      return;
  }
}

void setup() {
  Serial.begin(SERIAL_BAUD);
  pinMode(PIN_STATUS_LED, OUTPUT);

  // 节点 ID 用出厂 MAC 的后 3 字节，同一网络里多块板子不会重名
  const uint64_t efuse = ESP.getEfuseMac();
  uint8_t mac[6];
  for (int i = 0; i < 6; ++i) mac[i] = static_cast<uint8_t>(efuse >> (8 * i));
  env::makeNodeId(node::state().id, sizeof(node::state().id), NODE_NAME, mac);

  Serial.printf("\n%s %s, node %s, sensor %s%s\n", PROJECT_NAME, FW_VERSION, node::state().id,
                sensors::name(), WYVERN_SIM ? " (simulation)" : "");
  ensureSensor(millis());
  net::begin();
  web::begin();
  mqtt::begin();
  nextSampleMs = millis() + 2000;  // DHT22 上电后要等 1~2 秒才能读
  Serial.println("READY");
}

void loop() {
  const uint32_t now = millis();
  if (env::reached(now, nextSampleMs)) {
    nextSampleMs += SAMPLE_PERIOD_MS;
    if (env::reached(now, nextSampleMs)) nextSampleMs = now + SAMPLE_PERIOD_MS;  // 落后太多时重新对齐
    takeSample(now);
  }

  net::loop();
  web::loop();
  mqtt::loop();

  while (Serial.available() > 0) {
    if (serialLine.feed(static_cast<char>(Serial.read()))) {
      if (serialLine.overflowed()) {
        Serial.println("line too long");
      } else {
        handleLine(serialLine.line());
      }
    }
  }

  digitalWrite(PIN_STATUS_LED, env::statusLed(now, node::sensorOk(), net::connected()) ? HIGH : LOW);
  delay(2);  // 让出 CPU 给 Wi-Fi 任务，也降低功耗
}
