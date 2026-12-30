#pragma once
// MQTT：定时发布当前读数，连上时发送 Home Assistant 自动发现配置；接受一条指令 identify（让状态灯长亮短灭，找板子）。
// 没有设置 MQTT 服务器（默认）时整个模块不工作。主题和负载格式见 ../../docs/api.md。

#include <Arduino.h>
#include <PubSubClient.h>
#include <WiFi.h>
#include <stdio.h>
#include <string.h>

#include "config.h"
#include "node_logic.h"
#include "report.h"
#include "state.h"

namespace mqtt {

inline const env::NetConfig& cfg() { return node::state().cfg; }
inline bool enabled() { return !WYVERN_SIM && cfg().mqttHost[0] != '\0'; }

struct Link {
  WiFiClient tcp;
  PubSubClient client{tcp};
  env::Backoff retry{MQTT_RETRY_MIN_MS, MQTT_RETRY_MAX_MS};
  uint32_t lastPublishMs = 0;
  bool lastSensorOk = false;
  char stateTopic[96] = {0};
  char statusTopic[96] = {0};
  char identifyTopic[96] = {0};
};

inline Link& link() {
  static Link l;
  return l;
}

// 用 TextOut 把主题拼进定长数组
template <class F>
inline bool compose(char* buf, size_t cap, F f) {
  env::BufferSink sink(buf, cap);
  {
    env::TextOut<env::BufferSink> o(sink);
    f(o);
  }
  return !sink.overflow;
}

inline bool publishState() {
  Link& l = link();
  char payload[384];
  const env::Snapshot snap = node::snapshot();
  compose(payload, sizeof(payload), [&](env::TextOut<env::BufferSink>& o) { env::writeNowJson(o, snap); });
  l.lastSensorOk = snap.sensorOk;
  return l.client.publish(l.stateTopic, payload, true);
}

inline void announce() {
  Link& l = link();
  const char* id = node::state().id;
  char url[64];
  snprintf(url, sizeof(url), "http://%s.local/", id);
  const env::HaDevice dev = {id, cfg().name, FW_VERSION, "Wyvern env-node", url, MQTT_TOPIC_PREFIX};
  for (size_t i = 0; i < env::kHaSensorCount; ++i) {
    const env::HaSensor& x = env::kHaSensors[i];
    char topic[128];
    compose(topic, sizeof(topic), [&](env::TextOut<env::BufferSink>& o) {
      env::writeHaTopic(o, HA_DISCOVERY_PREFIX, id, x);
    });
    if (strcmp(x.key, "p") == 0 && !sensors::hasPressure()) {
      l.client.publish(topic, "", true);  // 删除旧配置（换过传感器时）
      continue;
    }
    char payload[800];
    if (!compose(payload, sizeof(payload), [&](env::TextOut<env::BufferSink>& o) { env::writeHaConfig(o, dev, x); })) {
      Serial.printf("[mqtt] %s 的自动发现配置太长，跳过\n", x.key);
      continue;
    }
    l.client.publish(topic, payload, true);
  }

  char topic[128];
  char payload[800];
  compose(topic, sizeof(topic), [&](env::TextOut<env::BufferSink>& o) {
    env::writeHaIdentifyTopic(o, HA_DISCOVERY_PREFIX, id);
  });
  if (compose(payload, sizeof(payload), [&](env::TextOut<env::BufferSink>& o) { env::writeHaIdentifyConfig(o, dev); })) {
    l.client.publish(topic, payload, true);
  }
}

// 收到消息。只订阅了 identify 一个主题；内容不对的不理会。topic 和 payload 指向库的收发缓冲区，这里不能发布。
inline void onMessage(char* topic, uint8_t* payload, unsigned int n) {
  if (strcmp(topic, link().identifyTopic) != 0 || !env::payloadIs(payload, n, env::kIdentifyPayload)) return;
  node::state().identify.start(millis());
  Serial.println("[mqtt] 收到 identify，状态灯长亮短灭");
}

inline bool connect() {
  Link& l = link();
  const char* id = node::state().id;
  const char* user = cfg().mqttUser[0] != '\0' ? cfg().mqttUser : nullptr;
  const char* pass = cfg().mqttUser[0] != '\0' ? cfg().mqttPass : nullptr;
  // 遗嘱：断线后服务器替我们把 status 置为 offline，Home Assistant 里实体显示为不可用
  if (!l.client.connect(id, user, pass, l.statusTopic, 1, true, "offline")) return false;
  l.client.publish(l.statusTopic, "online", true);
  if (!l.client.subscribe(l.identifyTopic, 1)) Serial.println("[mqtt] 订阅指令主题失败，这次连接收不到 identify");
  announce();
  return publishState();
}

inline void begin() {
  if (!enabled()) return;
  Link& l = link();
  const char* id = node::state().id;
  compose(l.stateTopic, sizeof(l.stateTopic), [&](env::TextOut<env::BufferSink>& o) {
    env::writeNodeTopic(o, MQTT_TOPIC_PREFIX, id, "state");
  });
  compose(l.statusTopic, sizeof(l.statusTopic), [&](env::TextOut<env::BufferSink>& o) {
    env::writeNodeTopic(o, MQTT_TOPIC_PREFIX, id, "status");
  });
  compose(l.identifyTopic, sizeof(l.identifyTopic), [&](env::TextOut<env::BufferSink>& o) {
    env::writeNodeTopic(o, MQTT_TOPIC_PREFIX, id, env::kIdentifyLeaf);
  });
  l.client.setCallback(onMessage);
  l.client.setServer(cfg().mqttHost, cfg().mqttPort);  // 只保存指针，cfg 一直有效
  l.client.setBufferSize(1024);  // 默认 256 字节放不下自动发现配置
  l.client.setKeepAlive(30);
  l.client.setSocketTimeout(5);
  Serial.printf("[mqtt] 服务器 %s:%u，状态主题 %s\n", cfg().mqttHost, static_cast<unsigned>(cfg().mqttPort),
                l.stateTopic);
}

inline void loop() {
  if (!enabled()) return;
  Link& l = link();
  node::State& s = node::state();
  const uint32_t now = millis();

  if (WiFi.status() != WL_CONNECTED) {
    s.mqtt = false;
    return;
  }
  if (!l.client.connected()) {
    if (s.mqtt) Serial.println("[mqtt] 连接断开");
    s.mqtt = false;
    if (!l.retry.due(now)) return;
    if (connect()) {
      s.mqtt = true;
      l.retry.reset();
      l.lastPublishMs = now;
      Serial.println("[mqtt] 已连接");
    } else {
      l.retry.fail(now);
      Serial.printf("[mqtt] 连接失败（状态 %d），%lu 秒后重试\n", l.client.state(),
                    static_cast<unsigned long>(l.retry.waitMs() / 1000UL));
    }
    return;
  }

  l.client.loop();
  // 定时发布；传感器故障或恢复时立即发布
  const bool sensorOk = node::sensorOk();
  if (now - l.lastPublishMs >= MQTT_PUBLISH_MS || sensorOk != l.lastSensorOk) {
    l.lastPublishMs = now;
    publishState();
  }
}

}  // namespace mqtt
