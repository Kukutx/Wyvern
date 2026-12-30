#pragma once
// 各接口的输出格式：当前读数 JSON、历史 JSON/CSV、Prometheus 指标、Home Assistant 自动发现。
// 只依赖 text_out.h / history.h，可在电脑上测试；网页和 MQTT 都调这里，格式只有一份。

#include <stddef.h>
#include <stdint.h>

#include "env_math.h"
#include "history.h"
#include "text_out.h"

namespace env {

// 生成输出所需的节点状态快照，由固件填好再传进来
struct Snapshot {
  const char* nodeId;
  const char* fw;
  const char* sensor;  // "bme280"、"dht22"
  uint32_t uptimeS;
  bool sensorOk;
  uint32_t sensorErrors;
  Sample now;          // 最近一次读数（已校准）
  uint32_t ageS;       // 最近一次读数距今秒数
  bool hasPressure;    // 传感器是否支持气压
  bool wifi;           // 是否连上路由器
  int32_t rssi;        // dBm，未连接时无意义
  const char* ip;      // 当前地址，可能是热点地址
  bool mqtt;           // MQTT 是否已连接
};

// 当前读数（/api/now、MQTT 状态主题、串口 status 共用）。
// 传感器故障时读数写 null，免得下游把旧值当成新值。
template <class Sink>
void writeNowJson(TextOut<Sink>& o, const Snapshot& s) {
  const Sample v = s.sensorOk ? s.now : emptySample();
  o.ch('{');
  o.key("node").str(s.nodeId).ch(',');
  o.key("fw").str(s.fw).ch(',');
  o.key("sensor").str(s.sensor).ch(',');
  o.key("ok").raw(s.sensorOk ? "true" : "false").ch(',');
  o.key("t").num(v.t, 1).ch(',');
  o.key("h").num(v.h, 1).ch(',');
  o.key("p").num(s.hasPressure ? v.p : NAN, 1).ch(',');
  o.key("dew").num(dewPoint(v.t, v.h), 1).ch(',');
  o.key("age_s").u32(s.ageS).ch(',');
  o.key("uptime_s").u32(s.uptimeS).ch(',');
  o.key("rssi");
  if (s.wifi) {
    o.i32(s.rssi);
  } else {
    o.raw("null");
  }
  o.ch('}');
}

// 设备信息（/api/info）
template <class Sink>
void writeInfoJson(TextOut<Sink>& o, const Snapshot& s, uint32_t samplePeriodS, uint32_t bucketS,
                   size_t historyCap) {
  o.ch('{');
  o.key("node").str(s.nodeId).ch(',');
  o.key("fw").str(s.fw).ch(',');
  o.key("sensor").str(s.sensor).ch(',');
  o.key("sensor_ok").raw(s.sensorOk ? "true" : "false").ch(',');
  o.key("sensor_errors").u32(s.sensorErrors).ch(',');
  o.key("pressure").raw(s.hasPressure ? "true" : "false").ch(',');
  o.key("sample_s").u32(samplePeriodS).ch(',');
  o.key("bucket_s").u32(bucketS).ch(',');
  o.key("history_max").u32(static_cast<uint32_t>(historyCap)).ch(',');
  o.key("uptime_s").u32(s.uptimeS).ch(',');
  o.key("wifi").raw(s.wifi ? "true" : "false").ch(',');
  o.key("rssi");
  if (s.wifi) {
    o.i32(s.rssi);
  } else {
    o.raw("null");
  }
  o.ch(',');
  o.key("ip").str(s.ip).ch(',');
  o.key("mqtt").raw(s.mqtt ? "true" : "false");
  o.ch('}');
}

// 取最近 lastN 个桶的起始下标
template <size_t N>
size_t historyStart(const Ring<N>& ring, size_t lastN) {
  return lastN < ring.size() ? ring.size() - lastN : 0;
}

// 历史 JSON：列式数组，旧在前新在后。age_s 是最新一个点距今的秒数，
// 第 i 个点的时间 = 现在 - age_s - (count-1-i)*bucket_s。
template <class Sink, size_t N>
void writeHistoryJson(TextOut<Sink>& o, const Ring<N>& ring, size_t lastN, uint32_t bucketS,
                      uint32_t ageS) {
  const size_t start = historyStart(ring, lastN);
  o.ch('{');
  o.key("bucket_s").u32(bucketS).ch(',');
  o.key("age_s").u32(ageS).ch(',');
  o.key("count").u32(static_cast<uint32_t>(ring.size() - start));
  static const char* const kKeys[] = {"t", "h", "p"};
  static const Field kFields[] = {Field::Temperature, Field::Humidity, Field::Pressure};
  for (int f = 0; f < 3; ++f) {
    o.ch(',').key(kKeys[f]).ch('[');
    for (size_t i = start; i < ring.size(); ++i) {
      if (i > start) o.ch(',');
      o.num(fieldOf(unpack(ring.at(i)), kFields[f]), f == 0 ? 2 : 1);
    }
    o.ch(']');
  }
  o.ch('}');
}

// 历史 CSV：每行一个桶，第一列是相对现在的秒数（负数），方便表格软件直接画图
template <class Sink, size_t N>
void writeHistoryCsv(TextOut<Sink>& o, const Ring<N>& ring, size_t lastN, uint32_t bucketS,
                     uint32_t ageS) {
  const size_t start = historyStart(ring, lastN);
  const size_t count = ring.size() - start;
  o.raw("seconds_ago,temperature_c,humidity_pct,pressure_hpa,dew_point_c\r\n");
  for (size_t i = start; i < ring.size(); ++i) {
    const Sample s = unpack(ring.at(i));
    const uint32_t ago = ageS + static_cast<uint32_t>(count - 1 - (i - start)) * bucketS;
    o.ch('-').u32(ago).ch(',');
    o.num(s.t, 2, "").ch(',');
    o.num(s.h, 1, "").ch(',');
    o.num(s.p, 1, "").ch(',');
    o.num(dewPoint(s.t, s.h), 1, "");
    o.raw("\r\n");
  }
}

// ---- Prometheus ----

template <class Sink>
void metricHeader(TextOut<Sink>& o, const char* name, const char* help, const char* type) {
  o.raw("# HELP ").raw(name).ch(' ').raw(help).raw("\n# TYPE ").raw(name).ch(' ').raw(type).ch('\n');
}

template <class Sink>
void metricLabels(TextOut<Sink>& o, const char* name, const Snapshot& s) {
  // 节点 ID 只含小写字母、数字和连字符，不需要转义
  o.raw(name).raw("{node=\"").raw(s.nodeId).raw("\"} ");
}

// 缺失的值不输出这一行，Prometheus 会把它当作没有数据，而不是 0
template <class Sink>
void gauge(TextOut<Sink>& o, const char* name, const char* help, const Snapshot& s, float value,
           uint8_t decimals) {
  metricHeader(o, name, help, "gauge");
  if (isnan(value)) return;
  metricLabels(o, name, s);
  o.num(value, decimals).ch('\n');
}

template <class Sink>
void writeMetrics(TextOut<Sink>& o, const Snapshot& s) {
  const bool fresh = s.sensorOk;
  gauge(o, "wyvern_temperature_celsius", "Air temperature.", s, fresh ? s.now.t : NAN, 2);
  gauge(o, "wyvern_humidity_percent", "Relative humidity.", s, fresh ? s.now.h : NAN, 1);
  if (s.hasPressure) {
    gauge(o, "wyvern_pressure_pascals", "Barometric pressure.", s,
          fresh && has(s.now.p) ? s.now.p * 100.0f : NAN, 0);
  }
  gauge(o, "wyvern_dew_point_celsius", "Dew point.", s, fresh ? dewPoint(s.now.t, s.now.h) : NAN,
        2);
  gauge(o, "wyvern_sensor_up", "1 if the last sensor readings succeeded.", s,
        s.sensorOk ? 1.0f : 0.0f, 0);

  metricHeader(o, "wyvern_sensor_errors_total", "Failed sensor readings since boot.", "counter");
  metricLabels(o, "wyvern_sensor_errors_total", s);
  o.u32(s.sensorErrors).ch('\n');

  metricHeader(o, "wyvern_uptime_seconds", "Seconds since boot.", "gauge");
  metricLabels(o, "wyvern_uptime_seconds", s);
  o.u32(s.uptimeS).ch('\n');

  if (s.wifi) {
    metricHeader(o, "wyvern_wifi_rssi_dbm", "Wi-Fi signal strength.", "gauge");
    metricLabels(o, "wyvern_wifi_rssi_dbm", s);
    o.i32(s.rssi).ch('\n');
  }

  metricHeader(o, "wyvern_info", "Firmware and sensor information.", "gauge");
  o.raw("wyvern_info{node=\"").raw(s.nodeId).raw("\",fw=\"").raw(s.fw);
  o.raw("\",sensor=\"").raw(s.sensor).raw("\"} 1\n");
}

// ---- Home Assistant MQTT 自动发现 ----

struct HaSensor {
  const char* key;          // 状态 JSON 里的字段
  const char* name;         // 实体名（Home Assistant 里可改）
  const char* deviceClass;
  const char* unit;
  uint8_t precision;
  bool diagnostic;
};

const HaSensor kHaSensors[] = {
    {"t", "Temperature", "temperature", "\xC2\xB0" "C", 1, false},
    {"h", "Humidity", "humidity", "%", 1, false},
    {"p", "Pressure", "atmospheric_pressure", "hPa", 1, false},
    {"dew", "Dew point", "temperature", "\xC2\xB0" "C", 1, false},
    {"rssi", "Wi-Fi signal", "signal_strength", "dBm", 0, true},
};
const size_t kHaSensorCount = sizeof(kHaSensors) / sizeof(kHaSensors[0]);

// 发现配置的主题：<prefix>/sensor/<nodeId>/<key>/config
template <class Sink>
void writeHaTopic(TextOut<Sink>& o, const char* prefix, const char* nodeId, const HaSensor& x) {
  o.raw(prefix).raw("/sensor/").raw(nodeId).ch('/').raw(x.key).raw("/config");
}

// 状态与在线主题：<topicPrefix>/<nodeId>/state、<topicPrefix>/<nodeId>/status
template <class Sink>
void writeNodeTopic(TextOut<Sink>& o, const char* topicPrefix, const char* nodeId,
                    const char* leaf) {
  o.raw(topicPrefix).ch('/').raw(nodeId).ch('/').raw(leaf);
}

struct HaDevice {
  const char* nodeId;
  const char* name;       // 设备名，显示在 Home Assistant
  const char* fw;
  const char* model;
  const char* configUrl;  // 设备网页，可为空字符串
  const char* topicPrefix;
};

// 各实体共用的部分：在线主题，以及它们都属于哪台设备。写到 JSON 结束。
template <class Sink>
void writeHaDevice(TextOut<Sink>& o, const HaDevice& d) {
  o.key("availability_topic").ch('"');
  writeNodeTopic(o, d.topicPrefix, d.nodeId, "status");
  o.raw("\",");
  o.key("device").ch('{');
  o.key("identifiers").raw("[\"").raw(d.nodeId).raw("\"],");
  o.key("name").str(d.name).ch(',');
  o.key("model").str(d.model).ch(',');
  o.key("manufacturer").str("Wyvern").ch(',');
  o.key("sw_version").str(d.fw);
  if (d.configUrl[0] != '\0') o.ch(',').key("configuration_url").str(d.configUrl);
  o.raw("}}");
}

// 一个传感器的发现配置 JSON
template <class Sink>
void writeHaConfig(TextOut<Sink>& o, const HaDevice& d, const HaSensor& x) {
  o.ch('{');
  o.key("name").str(x.name).ch(',');
  o.key("unique_id").raw("\"").raw(d.nodeId).ch('_').raw(x.key).raw("\",");
  o.key("state_topic").ch('"');
  writeNodeTopic(o, d.topicPrefix, d.nodeId, "state");
  o.raw("\",");
  o.key("value_template").raw("\"{{ value_json.").raw(x.key).raw(" }}\",");
  o.key("device_class").str(x.deviceClass).ch(',');
  o.key("unit_of_measurement").str(x.unit).ch(',');
  o.key("state_class").str("measurement").ch(',');
  o.key("suggested_display_precision").u32(x.precision).ch(',');
  if (x.diagnostic) o.key("entity_category").str("diagnostic").ch(',');
  writeHaDevice(o, d);
}

// “找板子”按钮：主题 <topicPrefix>/<nodeId>/identify，内容 PRESS
const char* const kIdentifyLeaf = "identify";
const char* const kIdentifyPayload = "PRESS";

template <class Sink>
void writeHaIdentifyTopic(TextOut<Sink>& o, const char* prefix, const char* nodeId) {
  o.raw(prefix).raw("/button/").raw(nodeId).raw("/identify/config");
}

template <class Sink>
void writeHaIdentifyConfig(TextOut<Sink>& o, const HaDevice& d) {
  o.ch('{');
  o.key("name").str("Identify").ch(',');
  o.key("unique_id").raw("\"").raw(d.nodeId).raw("_identify\",");
  o.key("command_topic").ch('"');
  writeNodeTopic(o, d.topicPrefix, d.nodeId, kIdentifyLeaf);
  o.raw("\",");
  o.key("payload_press").str(kIdentifyPayload).ch(',');
  o.key("device_class").str("identify").ch(',');
  o.key("entity_category").str("config").ch(',');
  writeHaDevice(o, d);
}

}  // namespace env
