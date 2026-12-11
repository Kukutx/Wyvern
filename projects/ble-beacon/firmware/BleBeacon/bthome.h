#pragma once
// BTHome v2 广播包（https://bthome.io/format/）。纯逻辑，不依赖 Arduino，可在电脑上测试。
//
// 一个 BLE 广播包最多 31 字节，由若干 AD 结构组成，每个结构是“长度、类型、内容”：
//   02 01 06                      Flags：一般可发现、不支持经典蓝牙
//   len 16 D2 FC 40 <对象...>     Service Data，UUID 0xFCD2（BTHome），40 = v2、不加密、定时发送
//   len 08 <名字>                 Shortened Local Name（放得下才加）
// 对象按 ID 从小到大排列，Home Assistant 收到后自动建出对应的传感器。

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace bthome {

const uint16_t kUuid = 0xFCD2;
const uint8_t kDeviceInfoV2 = 0x40;  // 版本 2 << 5，不加密，定时发送
const size_t kLegacyMax = 31;        // 传统广播包的长度上限

// 本项目用到的对象 ID（值都是小端序）
const uint8_t kPacketId = 0x00;      // uint8，相同编号的包接收端只处理一次
const uint8_t kBattery = 0x01;       // uint8，%
const uint8_t kTemperature = 0x02;   // sint16，0.01 °C
const uint8_t kHumidity = 0x03;      // uint16，0.01 %
const uint8_t kVoltage = 0x0C;       // uint16，0.001 V

struct Reading {
  float temperatureC = NAN;  // NAN 表示没有读数，不发这一项
  float humidityPct = NAN;
  uint16_t batteryMv = 0;    // 0 表示没有测量
  uint8_t batteryPct = 0;
};

inline int32_t roundToInt(float x) { return static_cast<int32_t>(x < 0 ? x - 0.5f : x + 0.5f); }

// 写入 Service Data 的内容（不含 AD 头和 UUID）：设备信息 + 对象。返回长度，cap 不够时返回 0。
inline size_t encodeServiceData(uint8_t* out, size_t cap, const Reading& r, uint8_t packetId) {
  uint8_t buf[16];
  size_t n = 0;
  buf[n++] = kDeviceInfoV2;
  buf[n++] = kPacketId;
  buf[n++] = packetId;
  if (r.batteryMv > 0) {
    buf[n++] = kBattery;
    buf[n++] = r.batteryPct > 100 ? 100 : r.batteryPct;
  }
  // 物理范围以外的读数不发（sint16 也装不下）
  if (!isnan(r.temperatureC) && r.temperatureC >= -40.0f && r.temperatureC <= 85.0f) {
    const int16_t v = static_cast<int16_t>(roundToInt(r.temperatureC * 100.0f));
    buf[n++] = kTemperature;
    buf[n++] = static_cast<uint8_t>(static_cast<uint16_t>(v) & 0xFF);
    buf[n++] = static_cast<uint8_t>(static_cast<uint16_t>(v) >> 8);
  }
  if (!isnan(r.humidityPct) && r.humidityPct >= 0.0f && r.humidityPct <= 100.0f) {
    const uint16_t v = static_cast<uint16_t>(roundToInt(r.humidityPct * 100.0f));
    buf[n++] = kHumidity;
    buf[n++] = static_cast<uint8_t>(v & 0xFF);
    buf[n++] = static_cast<uint8_t>(v >> 8);
  }
  if (r.batteryMv > 0) {
    buf[n++] = kVoltage;
    buf[n++] = static_cast<uint8_t>(r.batteryMv & 0xFF);
    buf[n++] = static_cast<uint8_t>(r.batteryMv >> 8);
  }
  if (n > cap) return 0;
  memcpy(out, buf, n);
  return n;
}

// 完整的广播包（Flags + Service Data + 可选的名字）。返回长度，放不下 Service Data 时返回 0。
// 名字只取放得下的前若干个字符，用 Shortened Local Name 类型。
inline size_t buildAdvert(uint8_t* out, size_t cap, const Reading& r, uint8_t packetId, const char* name) {
  if (cap > kLegacyMax) cap = kLegacyMax;
  uint8_t svc[16];
  const size_t svcLen = encodeServiceData(svc, sizeof(svc), r, packetId);
  const size_t need = 3 + 4 + svcLen;
  if (svcLen == 0 || need > cap) return 0;
  size_t n = 0;
  out[n++] = 0x02;
  out[n++] = 0x01;  // Flags
  out[n++] = 0x06;
  out[n++] = static_cast<uint8_t>(3 + svcLen);
  out[n++] = 0x16;  // Service Data - 16-bit UUID
  out[n++] = static_cast<uint8_t>(kUuid & 0xFF);
  out[n++] = static_cast<uint8_t>(kUuid >> 8);
  memcpy(out + n, svc, svcLen);
  n += svcLen;
  if (name != nullptr && cap - n > 2) {
    size_t len = strlen(name);
    if (len > cap - n - 2) len = cap - n - 2;
    if (len > 0) {
      out[n++] = static_cast<uint8_t>(len + 1);
      out[n++] = 0x08;  // Shortened Local Name
      memcpy(out + n, name, len);
      n += len;
    }
  }
  return n;
}

// 解析 Service Data（设备信息 + 对象），用于测试和串口调试。只认本项目用到的对象；
// 遇到不认识的对象、加密包或版本不对时返回 false。
struct Decoded {
  bool hasPacketId = false;
  uint8_t packetId = 0;
  bool hasBattery = false;
  uint8_t batteryPct = 0;
  bool hasTemperature = false;
  int16_t temperature = 0;  // 0.01 °C
  bool hasHumidity = false;
  uint16_t humidity = 0;    // 0.01 %
  bool hasVoltage = false;
  uint16_t voltageMv = 0;
};

inline bool decodeServiceData(const uint8_t* p, size_t n, Decoded& d) {
  d = Decoded();
  if (n < 1 || p[0] != kDeviceInfoV2) return false;
  int lastId = -1;
  size_t i = 1;
  while (i < n) {
    const uint8_t id = p[i++];
    if (static_cast<int>(id) <= lastId) return false;  // 必须按 ID 从小到大
    lastId = id;
    size_t size;
    switch (id) {
      case kPacketId:
      case kBattery:
        size = 1;
        break;
      case kTemperature:
      case kHumidity:
      case kVoltage:
        size = 2;
        break;
      default:
        return false;
    }
    if (n - i < size) return false;
    const uint16_t v = static_cast<uint16_t>(size == 1 ? p[i] : (p[i] | (p[i + 1] << 8U)));
    i += size;
    switch (id) {
      case kPacketId:
        d.hasPacketId = true;
        d.packetId = static_cast<uint8_t>(v);
        break;
      case kBattery:
        d.hasBattery = true;
        d.batteryPct = static_cast<uint8_t>(v);
        break;
      case kTemperature:
        d.hasTemperature = true;
        d.temperature = static_cast<int16_t>(v);
        break;
      case kHumidity:
        d.hasHumidity = true;
        d.humidity = v;
        break;
      default:
        d.hasVoltage = true;
        d.voltageMv = v;
        break;
    }
  }
  return true;
}

// 十六进制输出（串口调试用），out 至少 2 * n + 1 字节
inline void toHex(char* out, const uint8_t* p, size_t n) {
  static const char kHex[] = "0123456789ABCDEF";
  for (size_t i = 0; i < n; ++i) {
    out[2 * i] = kHex[p[i] >> 4];
    out[2 * i + 1] = kHex[p[i] & 0x0F];
  }
  out[2 * n] = '\0';
}

}  // namespace bthome
