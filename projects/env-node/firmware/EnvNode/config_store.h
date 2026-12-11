#pragma once
// 网页里保存的网络设置存在闪存（NVS，Preferences 库），优先于 secrets.h 里编译进去的值。
// 串口命令 forget 清除，回到编译时的设置。

#include <Preferences.h>

#include "config.h"
#include "provision.h"

namespace store {

const char* const kNamespace = "envnode";

// secrets.h / config.h 里编译进去的设置
inline env::NetConfig compiled() {
  env::NetConfig c;
  memset(&c, 0, sizeof(c));
  env::copyText(c.ssid, sizeof(c.ssid), WIFI_SSID);
  env::copyText(c.pass, sizeof(c.pass), WIFI_PASS);
  env::copyText(c.mqttHost, sizeof(c.mqttHost), MQTT_HOST);
  c.mqttPort = MQTT_PORT;
  env::copyText(c.mqttUser, sizeof(c.mqttUser), MQTT_USER);
  env::copyText(c.mqttPass, sizeof(c.mqttPass), MQTT_PASS);
  env::copyText(c.name, sizeof(c.name), NODE_NAME);
  return c;
}

// 读出保存的设置；没有保存过或内容不合法时返回 false，cfg 不变
inline bool load(env::NetConfig& cfg) {
  Preferences p;
  if (!p.begin(kNamespace, true)) return false;  // 从没保存过时命名空间不存在
  env::NetConfig c = cfg;
  const bool have = p.isKey("name");
  if (have) {
    p.getString("ssid", c.ssid, sizeof(c.ssid));
    p.getString("pass", c.pass, sizeof(c.pass));
    p.getString("mqtt_host", c.mqttHost, sizeof(c.mqttHost));
    c.mqttPort = p.getUShort("mqtt_port", c.mqttPort);
    p.getString("mqtt_user", c.mqttUser, sizeof(c.mqttUser));
    p.getString("mqtt_pass", c.mqttPass, sizeof(c.mqttPass));
    p.getString("name", c.name, sizeof(c.name));
  }
  p.end();
  if (!have || env::validate(c) != env::ConfigError::None) return false;
  cfg = c;
  return true;
}

inline bool save(const env::NetConfig& c) {
  Preferences p;
  if (!p.begin(kNamespace, false)) return false;
  p.putString("ssid", c.ssid);
  p.putString("pass", c.pass);
  p.putString("mqtt_host", c.mqttHost);
  p.putUShort("mqtt_port", c.mqttPort);
  p.putString("mqtt_user", c.mqttUser);
  p.putString("mqtt_pass", c.mqttPass);
  const bool ok = p.putString("name", c.name) > 0;  // 最后写 name，load() 以它判断是否保存过
  p.end();
  return ok;
}

inline void clear() {
  Preferences p;
  if (!p.begin(kNamespace, false)) return;
  p.clear();
  p.end();
}

}  // namespace store
