#pragma once
// 网页配网：表单解析、字段校验、和已保存设置的合并、设置的 JSON 输出（不含密码）。
// 纯逻辑，可在电脑上测试；存取闪存在 config_store.h，网页接口在 web.h。

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "text_out.h"

namespace env {

struct NetConfig {
  char ssid[33];      // Wi-Fi 名称，最长 32 字节；空 = 不连路由器，只开热点
  char pass[65];      // 空 = 开放网络；否则 8~63 个可打印 ASCII 字符，或 64 位十六进制
  char mqttHost[64];  // 空 = 不用 MQTT
  uint16_t mqttPort;
  char mqttUser[65];
  char mqttPass[65];
  char name[25];      // 节点名，节点 ID、mDNS 主机名、Home Assistant 设备名都由它来
};

enum class ConfigError : uint8_t { None, Ssid, Pass, MqttHost, MqttPort, MqttUser, MqttPass, Name };

// 出错字段在表单里的名字，网页据此标红对应输入框
inline const char* configErrorField(ConfigError e) {
  switch (e) {
    case ConfigError::Ssid:
      return "ssid";
    case ConfigError::Pass:
      return "pass";
    case ConfigError::MqttHost:
      return "mqtt_host";
    case ConfigError::MqttPort:
      return "mqtt_port";
    case ConfigError::MqttUser:
      return "mqtt_user";
    case ConfigError::MqttPass:
      return "mqtt_pass";
    case ConfigError::Name:
      return "name";
    case ConfigError::None:
    default:
      return "";
  }
}

inline void copyText(char* out, size_t cap, const char* s) {
  if (cap == 0) return;
  size_t n = strlen(s);
  if (n >= cap) n = cap - 1;
  memcpy(out, s, n);
  out[n] = '\0';
}

inline int hexDigit(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

// 解码 application/x-www-form-urlencoded 的一个值（+ → 空格，%XX → 一个字节）。
// 不完整的 %、控制字符（包括 %00）、写不下时返回 false。允许 UTF-8，Wi-Fi 名称可以是中文。
inline bool urlDecode(const char* in, size_t n, char* out, size_t cap) {
  if (cap == 0) return false;
  size_t len = 0;
  for (size_t i = 0; i < n; ++i) {
    unsigned char c = static_cast<unsigned char>(in[i]);
    if (c == '+') {
      c = ' ';
    } else if (c == '%') {
      if (i + 2 >= n) return false;
      const int hi = hexDigit(in[i + 1]);
      const int lo = hexDigit(in[i + 2]);
      if (hi < 0 || lo < 0) return false;
      c = static_cast<unsigned char>(hi * 16 + lo);
      i += 2;
    }
    if (c < 0x20 || c == 0x7f) return false;
    if (len + 1 >= cap) return false;
    out[len++] = static_cast<char>(c);
  }
  out[len] = '\0';
  return true;
}

// 在表单 body 里找 key 的值并解码。返回 1：找到且合法；0：没有这个字段；-1：值不合法或太长。
// 同名字段只认第一个。
inline int formValue(const char* body, const char* key, char* out, size_t cap) {
  const size_t keyLen = strlen(key);
  const char* p = body;
  while (*p) {
    const char* end = strchr(p, '&');
    if (!end) end = p + strlen(p);
    const char* eq = static_cast<const char*>(memchr(p, '=', static_cast<size_t>(end - p)));
    const char* nameEnd = eq ? eq : end;
    if (static_cast<size_t>(nameEnd - p) == keyLen && memcmp(p, key, keyLen) == 0) {
      const char* v = eq ? eq + 1 : end;
      return urlDecode(v, static_cast<size_t>(end - v), out, cap) ? 1 : -1;
    }
    p = *end ? end + 1 : end;
  }
  return 0;
}

// 只含可打印 ASCII（0x20~0x7E）
inline bool printableAscii(const char* s) {
  for (; *s; ++s) {
    const unsigned char c = static_cast<unsigned char>(*s);
    if (c < 0x20 || c > 0x7e) return false;
  }
  return true;
}

// 不含控制字符（允许 UTF-8）
inline bool noControl(const char* s) {
  for (; *s; ++s) {
    const unsigned char c = static_cast<unsigned char>(*s);
    if (c < 0x20 || c == 0x7f) return false;
  }
  return true;
}

inline bool hex64(const char* s) {
  size_t n = 0;
  for (; s[n]; ++n) {
    if (hexDigit(s[n]) < 0) return false;
  }
  return n == 64;
}

// 主机名或 IPv4：字母、数字、点、连字符，1~63 个字符，不以点或连字符开头结尾
inline bool hostName(const char* s) {
  const size_t n = strlen(s);
  if (n == 0 || n > 63) return false;
  for (size_t i = 0; i < n; ++i) {
    const char c = s[i];
    const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' ||
                    c == '-';
    if (!ok) return false;
  }
  return s[0] != '.' && s[0] != '-' && s[n - 1] != '.' && s[n - 1] != '-';
}

inline bool hasAlnum(const char* s) {
  for (; *s; ++s) {
    const char c = *s;
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) return true;
  }
  return false;
}

inline ConfigError validate(const NetConfig& c) {
  const size_t passLen = strlen(c.pass);
  if (strlen(c.ssid) > 32 || !noControl(c.ssid)) return ConfigError::Ssid;
  if (passLen > 0) {
    const bool passphrase = passLen >= 8 && passLen <= 63 && printableAscii(c.pass);
    if (!passphrase && !hex64(c.pass)) return ConfigError::Pass;
    if (c.ssid[0] == '\0') return ConfigError::Ssid;  // 有密码没名称，多半是漏填
  }
  if (c.mqttHost[0] != '\0' && !hostName(c.mqttHost)) return ConfigError::MqttHost;
  if (c.mqttPort == 0) return ConfigError::MqttPort;
  if (strlen(c.mqttUser) > 64 || !printableAscii(c.mqttUser)) return ConfigError::MqttUser;
  if (strlen(c.mqttPass) > 64 || !printableAscii(c.mqttPass)) return ConfigError::MqttPass;
  if (strlen(c.name) > 24 || !printableAscii(c.name) || !hasAlnum(c.name)) return ConfigError::Name;
  return ConfigError::None;
}

// 读一个文本字段：没提交就保留原值
template <size_t N>
inline bool takeText(const char* body, const char* key, char (&field)[N]) {
  char tmp[N];
  const int r = formValue(body, key, tmp, N);
  if (r < 0) return false;
  if (r > 0) copyText(field, N, tmp);
  return true;
}

// 读一个密码字段。留空表示“不改”，前提是它对应的名字（Wi-Fi 名称、MQTT 用户名）没变；
// 名字改了而密码留空，视为没有密码。
template <size_t N>
inline bool takeSecret(const char* body, const char* key, char (&field)[N], bool sameOwner) {
  char tmp[N];
  const int r = formValue(body, key, tmp, N);
  if (r < 0) return false;
  if (r == 0) return true;
  if (tmp[0] != '\0') {
    copyText(field, N, tmp);
  } else if (!sameOwner) {
    field[0] = '\0';
  }
  return true;
}

// 用网页提交的表单更新设置；任何一项不合法时 cfg 不变，返回出错的字段。
inline ConfigError applyForm(NetConfig& cfg, const char* body) {
  NetConfig next = cfg;
  if (!takeText(body, "ssid", next.ssid)) return ConfigError::Ssid;
  if (!takeSecret(body, "pass", next.pass, strcmp(next.ssid, cfg.ssid) == 0)) return ConfigError::Pass;
  if (!takeText(body, "mqtt_host", next.mqttHost)) return ConfigError::MqttHost;
  char port[8];
  const int r = formValue(body, "mqtt_port", port, sizeof(port));
  if (r < 0) return ConfigError::MqttPort;
  if (r > 0) {
    if (port[0] == '\0') return ConfigError::MqttPort;
    unsigned long v = 0;
    for (const char* q = port; *q; ++q) {
      if (*q < '0' || *q > '9') return ConfigError::MqttPort;
      v = v * 10 + static_cast<unsigned long>(*q - '0');
    }
    if (v == 0 || v > 65535) return ConfigError::MqttPort;
    next.mqttPort = static_cast<uint16_t>(v);
  }
  if (!takeText(body, "mqtt_user", next.mqttUser)) return ConfigError::MqttUser;
  if (!takeSecret(body, "mqtt_pass", next.mqttPass, strcmp(next.mqttUser, cfg.mqttUser) == 0)) {
    return ConfigError::MqttPass;
  }
  if (!takeText(body, "name", next.name)) return ConfigError::Name;
  const ConfigError e = validate(next);
  if (e == ConfigError::None) cfg = next;
  return e;
}

// 当前设置的 JSON（给网页回填表单）。密码只输出“有没有”，不输出内容。
template <class Sink>
void writeConfigJson(TextOut<Sink>& o, const NetConfig& c, bool viaAp, bool saved) {
  o.ch('{');
  o.key("ssid").str(c.ssid).ch(',');
  o.key("has_pass").raw(c.pass[0] ? "true" : "false").ch(',');
  o.key("mqtt_host").str(c.mqttHost).ch(',');
  o.key("mqtt_port").u32(c.mqttPort).ch(',');
  o.key("mqtt_user").str(c.mqttUser).ch(',');
  o.key("has_mqtt_pass").raw(c.mqttPass[0] ? "true" : "false").ch(',');
  o.key("name").str(c.name).ch(',');
  o.key("via_ap").raw(viaAp ? "true" : "false").ch(',');
  o.key("saved").raw(saved ? "true" : "false");
  o.ch('}');
}

// ---- 附近的 Wi-Fi ----

struct ScanEntry {
  char ssid[33];
  int32_t rssi;
  bool open;
};

// 整理扫描结果：去掉隐藏网络，同名只留信号最强的，按信号从强到弱排序。返回剩下的个数。
inline size_t tidyScan(ScanEntry* e, size_t n) {
  size_t m = 0;
  for (size_t i = 0; i < n; ++i) {
    if (e[i].ssid[0] == '\0') continue;
    size_t j = 0;
    while (j < m && strcmp(e[j].ssid, e[i].ssid) != 0) ++j;
    if (j == m) {
      e[m++] = e[i];
    } else if (e[i].rssi > e[j].rssi) {
      e[j] = e[i];
    }
  }
  for (size_t i = 1; i < m; ++i) {  // 插入排序，m 很小
    const ScanEntry x = e[i];
    size_t j = i;
    while (j > 0 && e[j - 1].rssi < x.rssi) {
      e[j] = e[j - 1];
      --j;
    }
    e[j] = x;
  }
  return m;
}

template <class Sink>
void writeScanJson(TextOut<Sink>& o, const ScanEntry* e, size_t n, bool scanning) {
  o.ch('{').key("scanning").raw(scanning ? "true" : "false").ch(',').key("networks").ch('[');
  for (size_t i = 0; i < n; ++i) {
    if (i > 0) o.ch(',');
    o.ch('{').key("ssid").str(e[i].ssid).ch(',');
    o.key("rssi").i32(e[i].rssi).ch(',');
    o.key("open").raw(e[i].open ? "true" : "false").ch('}');
  }
  o.raw("]}");
}

}  // namespace env
