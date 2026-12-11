// 网页配网的模糊测试（libFuzzer）：网页提交的表单来自网络，任意内容都不能让解析越界，
// 也不能把设置改成不合法的样子；失败时设置原样不动；输出给网页的 JSON 和密码内容无关。
//
// 运行：python tools/native_fuzz.py projects/env-node/firmware -k provision --time 60

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>

#include "provision.h"

#define CHECK(cond)                                                       \
  do {                                                                    \
    if (!(cond)) {                                                        \
      fprintf(stderr, "%s:%d: 不变量不成立：%s\n", __FILE__, __LINE__, #cond); \
      abort();                                                            \
    }                                                                     \
  } while (0)

namespace {

env::NetConfig base() {
  env::NetConfig c;
  memset(&c, 0, sizeof(c));
  env::copyText(c.ssid, sizeof(c.ssid), "Home");
  env::copyText(c.pass, sizeof(c.pass), "Zq7#pw!long-secret");
  env::copyText(c.mqttHost, sizeof(c.mqttHost), "10.0.0.2");
  c.mqttPort = 1883;
  env::copyText(c.mqttUser, sizeof(c.mqttUser), "ha");
  env::copyText(c.mqttPass, sizeof(c.mqttPass), "Mx9$mqtt-secret");
  env::copyText(c.name, sizeof(c.name), "env-node");
  return c;
}

bool terminated(const char* s, size_t cap) { return memchr(s, '\0', cap) != nullptr; }

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  const std::string body(reinterpret_cast<const char*>(data), size);  // c_str() 在第一个 \0 处截断，和网页接口一致

  // 1. 用表单更新设置
  env::NetConfig cfg = base();
  CHECK(env::validate(cfg) == env::ConfigError::None);
  const env::NetConfig before = cfg;
  const env::ConfigError e = env::applyForm(cfg, body.c_str());
  CHECK(terminated(cfg.ssid, sizeof(cfg.ssid)) && terminated(cfg.pass, sizeof(cfg.pass)));
  CHECK(terminated(cfg.mqttHost, sizeof(cfg.mqttHost)) && terminated(cfg.name, sizeof(cfg.name)));
  CHECK(terminated(cfg.mqttUser, sizeof(cfg.mqttUser)) && terminated(cfg.mqttPass, sizeof(cfg.mqttPass)));
  if (e == env::ConfigError::None) {
    CHECK(env::validate(cfg) == env::ConfigError::None);
  } else {
    CHECK(memcmp(&before, &cfg, sizeof(cfg)) == 0);
    CHECK(env::configErrorField(e)[0] != '\0');
  }

  // 2. 给网页的 JSON 不受密码内容影响（只看有没有密码）：换掉密码，输出应该一字不差
  char json[600], masked[600];
  env::NetConfig other = cfg;
  if (other.pass[0]) env::copyText(other.pass, sizeof(other.pass), "########");
  if (other.mqttPass[0]) env::copyText(other.mqttPass, sizeof(other.mqttPass), "########");
  env::BufferSink s1(json, sizeof(json));
  env::BufferSink s2(masked, sizeof(masked));
  {
    env::TextOut<env::BufferSink> o1(s1);
    env::writeConfigJson(o1, cfg, true, true);
    env::TextOut<env::BufferSink> o2(s2);
    env::writeConfigJson(o2, other, true, true);
  }
  CHECK(!s1.overflow);
  CHECK(strcmp(json, masked) == 0);

  // 3. 任意字节按百分号编码后能原样解回（控制字符除外，它们必须被拒绝）
  if (size <= 64) {
    std::string encoded;
    bool hasControl = false;
    static const char kHex[] = "0123456789ABCDEF";
    for (size_t i = 0; i < size; ++i) {
      const unsigned char c = data[i];
      if (c < 0x20 || c == 0x7f) hasControl = true;
      encoded += '%';
      encoded += kHex[c >> 4];
      encoded += kHex[c & 0xF];
    }
    char out[80];
    const bool ok = env::urlDecode(encoded.data(), encoded.size(), out, sizeof(out));
    CHECK(ok == !hasControl);
    if (ok) CHECK(size == strlen(out) && memcmp(out, data, size) == 0);
  }

  // 4. 扫描结果整理：没有空名字，没有重名，按信号从强到弱
  env::ScanEntry entries[16];
  size_t n = 0;
  for (size_t i = 0; i + 2 < size && n < 16; i += 3) {
    const char names[][6] = {"", "a", "b", "Home", "\"q\"", "\\x"};
    env::copyText(entries[n].ssid, sizeof(entries[n].ssid), names[data[i] % 6]);
    entries[n].rssi = -static_cast<int32_t>(data[i + 1] % 100);
    entries[n].open = (data[i + 2] & 1) != 0;
    ++n;
  }
  const size_t m = env::tidyScan(entries, n);
  CHECK(m <= n);
  for (size_t i = 0; i < m; ++i) {
    CHECK(entries[i].ssid[0] != '\0');
    if (i > 0) CHECK(entries[i - 1].rssi >= entries[i].rssi);
    for (size_t j = 0; j < i; ++j) CHECK(strcmp(entries[i].ssid, entries[j].ssid) != 0);
  }
  return 0;
}
