// env-node：ESP32 环境数据节点。
// 定时读温湿度（和气压），保存 24 小时历史，提供网页仪表盘、JSON/CSV/Prometheus 接口，
// 可选 MQTT 与 Home Assistant 自动发现；Wi-Fi 和 MQTT 可以在网页上设置。说明见 ../../README.md，参数见 config.h。

#include "config.h"
#include "config_store.h"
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
uint32_t lastSampleMs = 0;
uint32_t lastInitMs = 0;
bool initWait = false;  // 刚初始化过或刚判为故障：等 SENSOR_REINIT_MS 再试
bool sensorReady = false;

}  // namespace

// 传感器没就绪时按 SENSOR_REINIT_MS 的间隔重新初始化（热插拔、接触不良后能自己恢复）
void ensureSensor(uint32_t now) {
  if (sensorReady || (initWait && now - lastInitMs < SENSOR_REINIT_MS)) return;
  lastInitMs = now;
  initWait = true;
  sensorReady = sensors::begin();
  Serial.printf(sensorReady ? "[sensor] %s 就绪\n" : "[sensor] 找不到 %s，检查接线\n",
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
      lastInitMs = now;
      initWait = true;
    }
  }

  if (node::sensorOk() != wasOk) {
    Serial.println(node::sensorOk() ? "[sensor] 读数恢复正常" : "[sensor] 连续读取失败");
  }
}

void printHelp() {
  Serial.println("命令：");
  Serial.println("  status       当前读数（JSON）");
  Serial.println("  history [n]  最近 n 个历史点（CSV，默认 10）");
  Serial.println("  net          Wi-Fi、热点和 MQTT 状态");
  Serial.println("  identify     状态灯长亮短灭半分钟，用来找板子");
  Serial.println("  setup        打开热点，在网页上设置 Wi-Fi 和 MQTT");
  Serial.println("  forget       清除网页里保存的设置并重启");
  Serial.println("  reboot       重启");
}

void printNet() {
  const env::Snapshot snap = node::snapshot();
  Serial.printf("节点 %s，地址 %s\n", snap.nodeId, snap.ip);
  if (net::haveSta()) {
    Serial.printf("Wi-Fi \"%s\"：%s", net::ssid(), snap.wifi ? "已连接" : "未连接");
    if (snap.wifi) Serial.printf("，信号 %ld dBm", static_cast<long>(snap.rssi));
    Serial.println();
  } else {
    Serial.println("Wi-Fi：还没有设置（输入 setup 打开热点，在网页上设置）");
  }
  Serial.printf("热点：%s\n", net::apActive() ? AP_SSID : "关闭");
  Serial.printf("MQTT：%s\n", mqtt::enabled() ? (snap.mqtt ? "已连接" : "未连接") : "未启用");
  Serial.printf("设置来源：%s\n", node::state().cfgSaved ? "网页（forget 可清除）" : "编译时的 secrets.h / config.h");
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
    case env::Cmd::Identify:
      node::state().identify.start(millis());
      Serial.println("状态灯长亮短灭半分钟");
      return;
    case env::Cmd::Setup:
      if (WYVERN_SIM) {
        Serial.println("仿真里没有热点");
      } else if (net::apActive()) {
        Serial.printf("热点已经开着：连上 \"%s\" 后访问 http://%s/setup\n", AP_SSID,
                      WiFi.softAPIP().toString().c_str());
      } else {
        net::startAp();
      }
      return;
    case env::Cmd::Forget:
      store::clear();
      Serial.println("已清除网页里保存的设置，正在重启");
      Serial.flush();
      ESP.restart();
      return;
    case env::Cmd::Reboot:
      Serial.println("正在重启");
      Serial.flush();
      ESP.restart();
      return;
    case env::Cmd::Unknown:
    default:
      Serial.println("未知命令，输入 help 查看");
      return;
  }
}

void setup() {
  Serial.begin(SERIAL_BAUD);
  pinMode(PIN_STATUS_LED, OUTPUT);

  // 节点 ID 用出厂 MAC 的后 3 字节，同一网络里多块板子不会重名
  node::State& st = node::state();
  const uint64_t efuse = ESP.getEfuseMac();
  for (int i = 0; i < 6; ++i) st.mac[i] = static_cast<uint8_t>(efuse >> (8 * i));
  st.cfg = store::compiled();
  st.cfgSaved = store::load(st.cfg);
  env::makeNodeId(st.id, sizeof(st.id), st.cfg.name, st.mac);

  Serial.printf("\n%s %s，节点 %s，传感器 %s%s\n", PROJECT_NAME, FW_VERSION, node::state().id,
                sensors::name(), WYVERN_SIM ? "（仿真）" : "");
  if (st.cfgSaved) Serial.println("[cfg] 使用网页里保存的网络设置（串口输入 forget 可清除）");
  ensureSensor(millis());
  net::begin();
  web::begin();
  mqtt::begin();
  lastSampleMs = millis() + 2000UL - SAMPLE_PERIOD_MS;  // 2 秒后第一次采样：DHT22 上电后要等 1~2 秒才能读
  Serial.println("READY");
}

void loop() {
  const uint32_t now = millis();
  if (now - lastSampleMs >= SAMPLE_PERIOD_MS) {
    lastSampleMs += SAMPLE_PERIOD_MS;
    if (now - lastSampleMs >= SAMPLE_PERIOD_MS) lastSampleMs = now;  // 落后太多时重新对齐
    takeSample(now);
  }

  net::loop();
  web::loop();
  mqtt::loop();

  while (Serial.available() > 0) {
    if (serialLine.feed(static_cast<char>(Serial.read()))) {
      if (serialLine.overflowed()) {
        Serial.println("这一行太长，已丢弃");
      } else {
        handleLine(serialLine.line());
      }
    }
  }

  env::Identify& identify = node::state().identify;
  identify.tick(millis());
  digitalWrite(PIN_STATUS_LED,
               env::statusLed(now, node::sensorOk(), net::connected(), identify.active()) ? HIGH : LOW);
  delay(2);  // 让出 CPU 给 Wi-Fi 任务，也降低功耗
}
