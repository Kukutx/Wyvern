// lora-link：LoRa 点对点传感器链路
// 开发板：ESP32 DevKit V1 + SX1276（RFM95W 等）或 SX1262 模块。引脚和无线参数在 config.h；
// 报文格式在 packet.h，序号、防重放、占空比在 lora_link.h（都是纯逻辑，有单元测试）。
//
// 同一份固件，串口 role node / role gateway 切换：
//   节点：定时测温湿度，签名后发出；
//   网关：校验签名和序号，每收到一包打印一行 JSON，电脑端脚本读串口即可。
//
// 串口（115200）输入 help 查看命令。启动完成时打印一行 READY，
// 仿真测试和自动化脚本以它为准，改动时请保留。

#include <Arduino.h>
#include <Wyvern.h>  // 共享库 libraries/Wyvern：按行读串口、开机秒数
#include <Preferences.h>
#include <SPI.h>

#include "app.h"
#include "config.h"
#include "lora_link.h"
#include "packet.h"
#include "sensors.h"

#if !WYVERN_SIM
#include <RadioLib.h>

#include "radio_irq.h"
#endif

namespace {

uint8_t g_key[packet::kKeySize];
uint8_t g_role = DEFAULT_ROLE;
uint16_t g_nodeId = DEFAULT_NODE_ID;
Preferences g_prefs;
wyvern::LineReader<SERIAL_LINE_MAX> g_line;
wyvern::Uptime g_uptime;
bool g_ledLevel = false;
uint32_t g_activityMs = 0;  // 最近一次收发的时刻，之后 100 ms 内 LED 常亮
bool g_activity = false;

// 节点
lora::SeqAllocator g_seq;
lora::DutyCycle g_duty(LORA_DUTY_PERCENT);
bool g_sensorOk = false;
bool g_txBusy = false;
#if !WYVERN_SIM
uint32_t g_txStartMs = 0;
#endif
uint32_t g_lastSendMs = 0;
bool g_sendNow = true;  // 开机先发一包
bool g_waitNoticed = false;
uint8_t g_lastPacket[packet::kMaxSize];
size_t g_lastLen = 0;
uint32_t g_lastSeq = 0;
uint32_t g_txDone = 0;
uint32_t g_txFail = 0;

// 网关
lora::ReplayGuard<MAX_NODES> g_guard;
uint32_t g_rxOk = 0;
uint32_t g_rxBadMac = 0;
uint32_t g_rxRejected = 0;
uint32_t g_rxCrc = 0;
uint32_t g_rxOther = 0;

bool g_radioOk = false;

#if !WYVERN_SIM
#if LORA_CHIP == LORA_CHIP_SX1262
SX1262 g_radio = new Module(PIN_LORA_NSS, PIN_LORA_IRQ, PIN_LORA_RST, PIN_LORA_BUSY);
const char* const kRadioName = "sx1262";
#else
SX1276 g_radio = new Module(PIN_LORA_NSS, PIN_LORA_IRQ, PIN_LORA_RST, RADIOLIB_NC);
const char* const kRadioName = "sx1276";
#endif
#else
const char* const kRadioName = "sim";
#endif

}  // namespace

// ---------- 无线 ----------

bool radioBegin() {
#if WYVERN_SIM
  Serial.println(F("[radio] 仿真：没有 LoRa 模块，发出的包回送给本机的网关逻辑"));
  return true;
#else
  SPI.begin(PIN_LORA_SCK, PIN_LORA_MISO, PIN_LORA_MOSI, PIN_LORA_NSS);
#if LORA_CHIP == LORA_CHIP_SX1262
  g_radio.tcxoVoltage = LORA_SX1262_TCXO_V;
#endif
  ConfigLoRa_t c;
  c.frequency = RADIOLIB_UNIT_KILO(LORA_FREQ_KHZ);
  c.bandwidth = RADIOLIB_UNIT_KILO(LORA_BW_KHZ);
  c.spreadingFactor = LORA_SF;
  c.codingRate = LORA_CR;
  c.syncWord = LORA_SYNC_WORD;
  c.power = LORA_POWER_DBM;
  c.preambleLength = LORA_PREAMBLE;
  const int16_t st = g_radio.begin(c);
  if (st != RADIOLIB_ERR_NONE) {
    Serial.print(F("[radio] 初始化失败，错误码 "));
    Serial.print(st);
    Serial.println(F("：检查接线、模块型号（config.h 的 LORA_CHIP）和供电"));
    return false;
  }
#if LORA_CHIP == LORA_CHIP_SX1262 && LORA_SX1262_DIO2_RFSW
  g_radio.setDio2AsRfSwitch(true);
#endif
  g_radio.setIrqAction(radio_irq::onIrq);
  Serial.print(F("[radio] "));
  Serial.print(kRadioName);
  Serial.print(F(" 就绪："));
  Serial.print(LORA_FREQ_KHZ / 1000.0, 3);
  Serial.print(F(" MHz，SF"));
  Serial.print(LORA_SF);
  Serial.print(F("，"));
  Serial.print(LORA_POWER_DBM);
  Serial.println(F(" dBm"));
  return true;
#endif
}

void printJsonNumber(const char* key, float v, int digits) {
  if (isnan(v)) return;
  Serial.print(F(",\""));
  Serial.print(key);
  Serial.print(F("\":"));
  Serial.print(v, digits);
}

// 网关处理一包：先验签名，再查序号，都通过才打印数据
void handlePacket(const uint8_t* buf, size_t n, float rssi, float snr, uint32_t now) {
  packet::Header h;
  packet::Reading r;
  const packet::Error e = packet::decode(buf, n, NETWORK_ID, g_key, h, r);
  if (e == packet::Error::BadMac) {
    ++g_rxBadMac;
    Serial.println(F("[rx] 签名不对，丢弃：密钥和节点不一致，或者有人伪造"));
    return;
  }
  if (e != packet::Error::None) {
    ++g_rxOther;
    Serial.print(F("[rx] 不是本网络的包或格式不对（"));
    Serial.print(packet::errorName(e));
    Serial.println(F("），忽略"));
    return;
  }
  const lora::NodeStats* before = g_guard.find(h.node);
  const uint32_t lastSeq = before != nullptr ? before->lastSeq : 0;
  uint32_t lost = 0;
  const lora::Verdict v = g_guard.check(h.node, h.seq, now, lost);
  if (v == lora::Verdict::Duplicate || v == lora::Verdict::Old) {
    ++g_rxRejected;
    Serial.print(F("[rx] 节点 "));
    Serial.print(h.node);
    Serial.print(F(" 的 #"));
    Serial.print(h.seq);
    Serial.print(v == lora::Verdict::Duplicate ? F(" 是重复的包") : F(" 比上次的 #"));
    if (v == lora::Verdict::Old) {
      Serial.print(lastSeq);
      Serial.print(F(" 还旧（重放，或节点的闪存被清过：网关上输入 forget "));
      Serial.print(h.node);
      Serial.print(F(" 重新接受）"));
    }
    Serial.println(F("，丢弃"));
    return;
  }
  ++g_rxOk;
  g_guard.noteSignal(h.node, rssi, snr);
  g_activity = true;
  g_activityMs = now;

  Serial.print(F("{\"node\":"));
  Serial.print(h.node);
  Serial.print(F(",\"seq\":"));
  Serial.print(h.seq);
  printJsonNumber("rssi", rssi, 1);
  printJsonNumber("snr", snr, 1);
  Serial.print(F(",\"lost\":"));
  Serial.print(lost);
  printJsonNumber("temp_c", r.temperatureC, 2);
  printJsonNumber("hum_pct", r.humidityPct, 2);
  printJsonNumber("pressure_hpa", r.pressureHpa, 1);
  if (r.batteryMv > 0) {
    Serial.print(F(",\"battery_mv\":"));
    Serial.print(r.batteryMv);
  }
  Serial.print(F(",\"uptime_s\":"));
  Serial.print(r.uptimeS);
  Serial.println('}');
  if (lost > 0) {
    Serial.print(F("[rx] 节点 "));
    Serial.print(h.node);
    Serial.print(F(" 中间丢了 "));
    Serial.print(lost);
    Serial.println(F(" 包"));
  }
}

void printHex(const uint8_t* p, size_t n) {
  static const char kHex[] = "0123456789ABCDEF";
  for (size_t i = 0; i < n; ++i) {
    Serial.print(kHex[p[i] >> 4]);
    Serial.print(kHex[p[i] & 0x0F]);
  }
}

// 发出一包（节点）。duty 已检查过。
void transmit(const uint8_t* data, size_t n, uint32_t seq, uint32_t now) {
#if WYVERN_SIM
  const uint32_t airtimeMs = SIM_AIRTIME_MS;
#else
  const uint32_t airtimeMs = static_cast<uint32_t>((g_radio.getTimeOnAir(n) + 999UL) / 1000UL);
  const int16_t st = g_radio.startTransmit(data, n);
  if (st != RADIOLIB_ERR_NONE) {
    ++g_txFail;
    Serial.print(F("[tx] 发送失败，错误码 "));
    Serial.println(st);
    return;
  }
  g_txBusy = true;
  g_txStartMs = now;
#endif
  g_duty.onSent(now, airtimeMs);
  g_activity = true;
  g_activityMs = now;
  Serial.print(F("[tx] #"));
  Serial.print(seq);
  Serial.print(F("，"));
  Serial.print(static_cast<unsigned>(n));
  Serial.print(F(" 字节，空中时间 "));
  Serial.print(airtimeMs);
  Serial.print(F(" ms："));
  printHex(data, n);
  Serial.println();
#if WYVERN_SIM
  ++g_txDone;
  handlePacket(data, n, -60.0f, 9.5f, now);  // 回送
#endif
}

void sendReading(uint32_t now) {
  packet::Reading r;
  r.uptimeS = g_uptime.update(now);
  if (g_sensorOk) {
    bool ok = false;
    sensors::read(r, ok);
    if (!ok) Serial.println(F("[sensor] 这次没读到，只发运行时间"));
  }
  packet::Header h;
  h.network = NETWORK_ID;
  h.node = g_nodeId;
  bool persist = false;
  h.seq = g_seq.take(persist);
  if (persist) g_prefs.putUInt("seq", g_seq.reserved());  // 先存再发：断电也不会重用序号
  const size_t n = packet::encode(h, r, g_key, g_lastPacket, sizeof(g_lastPacket));
  if (n == 0) {
    Serial.println(F("[tx] 报文太长，没有发送"));
    return;
  }
  g_lastLen = n;
  g_lastSeq = h.seq;
  transmit(g_lastPacket, n, h.seq, now);
}

void serviceRadio(uint32_t now) {
#if !WYVERN_SIM
  if (g_txBusy && now - g_txStartMs >= TX_TIMEOUT_MS) {
    g_radio.finishTransmit();
    g_txBusy = false;
    ++g_txFail;
    Serial.println(F("[tx] 发送超时：检查 IRQ 引脚接线"));
  }
  if (!radio_irq::g_pending) return;
  radio_irq::g_pending = false;
  if (g_role == ROLE_NODE) {
    if (!g_txBusy) return;
    g_radio.finishTransmit();
    g_radio.sleep();  // 两包之间让模块睡眠
    g_txBusy = false;
    ++g_txDone;
    return;
  }
  uint8_t buf[256];
  size_t n = g_radio.getPacketLength();
  if (n > sizeof(buf)) n = sizeof(buf);
  const int16_t st = g_radio.readData(buf, n);
  const float rssi = g_radio.getRSSI();
  const float snr = g_radio.getSNR();
  if (st == RADIOLIB_ERR_NONE) {
    handlePacket(buf, n, rssi, snr, now);
  } else if (st == RADIOLIB_ERR_CRC_MISMATCH) {
    ++g_rxCrc;
    Serial.println(F("[rx] CRC 错误：信号太弱或受干扰"));
  } else {
    ++g_rxOther;
    Serial.print(F("[rx] 读取失败，错误码 "));
    Serial.println(st);
  }
  g_radio.startReceive();
#else
  (void)now;
#endif
}

void startRole() {
#if !WYVERN_SIM
  if (!g_radioOk) return;
  if (g_role == ROLE_GATEWAY) {
    const int16_t st = g_radio.startReceive();
    if (st != RADIOLIB_ERR_NONE) {
      Serial.print(F("[radio] 开始接收失败，错误码 "));
      Serial.println(st);
    }
  } else {
    g_radio.sleep();
  }
#endif
}

// ---------- 串口 ----------

void printStatus() {
  const uint32_t now = millis();
  Serial.print(F("{\"fw\":\"" FW_VERSION "\",\"uptime_s\":"));
  Serial.print(g_uptime.update(now));
  Serial.print(F(",\"role\":\""));
  Serial.print(g_role == ROLE_GATEWAY ? "gateway" : "node");
  Serial.print(F("\",\"node_id\":"));
  Serial.print(g_nodeId);
  Serial.print(F(",\"network\":" ));
  Serial.print(NETWORK_ID);
  Serial.print(F(",\"radio\":\""));
  Serial.print(kRadioName);
  Serial.print(F("\",\"radio_ok\":"));
  Serial.print(g_radioOk ? "true" : "false");
  Serial.print(F(",\"key\":\""));
  Serial.print(LORA_KEY_IS_DEFAULT ? "default" : "custom");
  Serial.print(F("\",\"sensor_ok\":"));
  Serial.print(g_sensorOk ? "true" : "false");
  Serial.print(F(",\"next_seq\":"));
  Serial.print(g_seq.peek());
  Serial.print(F(",\"tx\":"));
  Serial.print(g_txDone);
  Serial.print(F(",\"tx_fail\":"));
  Serial.print(g_txFail);
  Serial.print(F(",\"duty_wait_s\":"));
  Serial.print((g_duty.waitLeft(now) + 999UL) / 1000UL);
  Serial.print(F(",\"rx_ok\":"));
  Serial.print(g_rxOk);
  Serial.print(F(",\"rx_bad_mac\":"));
  Serial.print(g_rxBadMac);
  Serial.print(F(",\"rx_rejected\":"));
  Serial.print(g_rxRejected);
  Serial.print(F(",\"rx_crc\":"));
  Serial.print(g_rxCrc);
  Serial.print(F(",\"rx_other\":"));
  Serial.print(g_rxOther);
  Serial.println('}');
}

void printNodes() {
  const uint32_t now = millis();
  bool any = false;
  for (size_t i = 0; i < g_guard.capacity(); ++i) {
    const lora::NodeStats& s = g_guard.at(i);
    if (!s.used) continue;
    any = true;
    Serial.print(F("节点 "));
    Serial.print(s.node);
    Serial.print(F("：收到 "));
    Serial.print(s.received);
    Serial.print(F("，丢 "));
    Serial.print(s.lost);
    Serial.print(F("，拒收 "));
    Serial.print(s.rejected);
    Serial.print(F("，最后 #"));
    Serial.print(s.lastSeq);
    Serial.print(F("，RSSI "));
    Serial.print(s.lastRssi, 1);
    Serial.print(F(" dBm，SNR "));
    Serial.print(s.lastSnr, 1);
    Serial.print(F(" dB，"));
    Serial.print((now - s.lastSeenMs) / 1000UL);
    Serial.println(F(" 秒前"));
  }
  if (!any) Serial.println(F("还没有收到过任何节点"));
}

void printHelp() {
  Serial.println(F("命令："));
  Serial.println(F("  help                显示本帮助"));
  Serial.println(F("  status              打印状态（JSON）"));
  Serial.println(F("  role node|gateway   切换角色（保存后重启）"));
  Serial.println(F("  id 1-65534          设置节点号（保存）"));
  Serial.println(F("  send                节点：马上发一包（仍受占空比限制）"));
  Serial.println(F("  replay              节点：把上一包原样再发一次，网关应拒收"));
  Serial.println(F("  nodes               网关：列出收到过的节点"));
  Serial.println(F("  forget 1-65534      网关：忘掉某个节点的序号（节点闪存被清过时用）"));
}

void handleLine(const char* line) {
  const app::Command c = app::parseCommand(line);
  const uint32_t now = millis();
  switch (c.cmd) {
    case app::Cmd::None:
      break;
    case app::Cmd::Help:
      printHelp();
      break;
    case app::Cmd::Status:
      printStatus();
      break;
    case app::Cmd::Nodes:
      printNodes();
      break;
    case app::Cmd::RoleNode:
    case app::Cmd::RoleGateway:
      g_prefs.putUChar("role", c.cmd == app::Cmd::RoleNode ? ROLE_NODE : ROLE_GATEWAY);
      Serial.println(F("ok，重启中……"));
      Serial.flush();
      ESP.restart();
      break;
    case app::Cmd::SetId:
      g_nodeId = c.value;
      g_prefs.putUShort("id", g_nodeId);
      Serial.println(F("ok"));
      break;
    case app::Cmd::Forget:
      if (g_guard.forget(c.value)) {
        Serial.println(F("ok：下一包按新节点接受"));
      } else {
        Serial.println(F("没有这个节点"));
      }
      break;
    case app::Cmd::Send:
      if (g_role != ROLE_NODE) {
        Serial.println(F("网关不发数据，先 role node"));
      } else {
        g_sendNow = true;
        g_waitNoticed = false;
      }
      break;
    case app::Cmd::Replay:
      if (g_role != ROLE_NODE || g_lastLen == 0 || g_txBusy) {
        Serial.println(F("还没有可以重发的包"));
      } else if (!g_duty.ready(now)) {
        Serial.print(F("[tx] 占空比限制：还要等 "));
        Serial.print((g_duty.waitLeft(now) + 999UL) / 1000UL);
        Serial.println(F(" 秒"));
      } else {
        Serial.println(F("[tx] 重发上一包（序号不变）"));
        transmit(g_lastPacket, g_lastLen, g_lastSeq, now);
      }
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

void writeLed(bool on) {
  g_ledLevel = on;
  digitalWrite(PIN_STATUS_LED, (on != (LED_ACTIVE_LOW != 0)) ? HIGH : LOW);
}

void setup() {
  pinMode(PIN_STATUS_LED, OUTPUT);
  writeLed(false);
  Serial.begin(SERIAL_BAUD);
  Serial.println();
  Serial.println(F(PROJECT_NAME " v" FW_VERSION));

  if (!packet::parseKey(LORA_KEY, g_key)) {
    Serial.println(F("[cfg] LORA_KEY 不是 32 个十六进制字符，改用默认密钥"));
    packet::parseKey("00000000000000000000000000000000", g_key);
  }
  if (LORA_KEY_IS_DEFAULT) {
    Serial.println(F("[cfg] 没有 secrets.h，用的是公开的默认密钥：能通信，但任何人都能伪造报文"));
  }

  g_prefs.begin("lora", false);
  g_role = g_prefs.getUChar("role", DEFAULT_ROLE);
  if (g_role != ROLE_NODE && g_role != ROLE_GATEWAY) g_role = DEFAULT_ROLE;
  g_nodeId = g_prefs.getUShort("id", DEFAULT_NODE_ID);
  g_prefs.putUInt("seq", g_seq.begin(g_prefs.getUInt("seq", 0)));

  Serial.print(F("[cfg] 角色："));
  Serial.print(g_role == ROLE_GATEWAY ? F("网关") : F("节点"));
  Serial.print(F("，节点号 "));
  Serial.print(g_nodeId);
  Serial.print(F("，网络号 "));
  Serial.println(NETWORK_ID);

  if (g_role == ROLE_NODE) {
    g_sensorOk = sensors::begin();
    if (SENSOR_ENABLED && !g_sensorOk) Serial.println(F("[sensor] 没找到 BME280，只发运行时间"));
  }
  g_radioOk = radioBegin();
  startRole();
  Serial.println(F("READY"));
}

void loop() {
  const uint32_t now = millis();
  g_uptime.update(now);

  while (Serial.available() > 0) {
    if (g_line.feed(static_cast<char>(Serial.read()))) handleLine(g_line.line());
  }

  serviceRadio(now);

  if (g_role == ROLE_NODE && g_radioOk && !g_txBusy) {
    const bool due = g_sendNow || now - g_lastSendMs >= SEND_PERIOD_S * 1000UL;
    if (due) {
      if (g_duty.ready(now)) {
        g_sendNow = false;
        g_waitNoticed = false;
        g_lastSendMs = now;
        sendReading(now);
      } else if (!g_waitNoticed) {
        g_waitNoticed = true;
        Serial.print(F("[tx] 占空比限制：还要等 "));
        Serial.print((g_duty.waitLeft(now) + 999UL) / 1000UL);
        Serial.println(F(" 秒"));
      }
    }
  }

  if (g_activity && now - g_activityMs >= 100) g_activity = false;
  const bool level = app::ledOn(now, g_activity, HEARTBEAT_PERIOD_MS, HEARTBEAT_ON_MS);
  if (level != g_ledLevel) writeLed(level);
}
