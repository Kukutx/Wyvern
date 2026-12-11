#pragma once
// 无线报文的编码、校验和解码。纯逻辑，可以在电脑上做单元测试和模糊测试。
//
// 格式（多字节字段都是小端）：
//   0     协议版本 kVersion
//   1     网络号：同一频率上的几套设备互不干扰
//   2-3   节点号
//   4-7   序号：每发一包加 1，网关靠它发现丢包、拒绝重放
//   8..   字段：类型 1 字节、长度 1 字节、值；网关不认识的类型按长度跳过，以后加字段不影响旧网关
//   末尾  签名 4 字节：HMAC-SHA256(密钥, 前面所有字节) 的前 4 字节
// 只签名不加密：别人能看到读数，但改不了、也冒充不了节点。

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "sha256.h"

namespace packet {

const uint8_t kVersion = 1;
const size_t kHeaderSize = 8;
const size_t kMacSize = 4;
const size_t kKeySize = 16;
const size_t kMaxSize = 64;  // 本项目的报文都远小于它；LoRa 一包最多 255 字节

enum Field : uint8_t {
  kTemperature = 0x01,  // int16，0.01 °C
  kHumidity = 0x02,     // uint16，0.01 %
  kPressure = 0x03,     // uint16，0.1 hPa
  kBattery = 0x04,      // uint16，mV
  kUptime = 0x05,       // uint32，秒
};

struct Reading {
  float temperatureC = NAN;
  float humidityPct = NAN;
  float pressureHpa = NAN;
  uint16_t batteryMv = 0;  // 0 = 没测
  uint32_t uptimeS = 0;
};

struct Header {
  uint8_t network = 0;
  uint16_t node = 0;
  uint32_t seq = 0;
};

inline void put16(uint8_t* p, uint16_t v) {
  p[0] = static_cast<uint8_t>(v);
  p[1] = static_cast<uint8_t>(v >> 8);
}
inline void put32(uint8_t* p, uint32_t v) {
  for (int i = 0; i < 4; ++i) p[i] = static_cast<uint8_t>(v >> (8 * i));
}
inline uint16_t get16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }
inline uint32_t get32(const uint8_t* p) {
  return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16) |
         (static_cast<uint32_t>(p[3]) << 24);
}

// 浮点按比例换成整数，超出范围的夹到边界；NAN 返回 false（不发这个字段）
inline bool scaled(float v, float scale, float lo, float hi, long& out) {
  if (isnan(v)) return false;
  float x = v * scale;
  x = x < lo ? lo : (x > hi ? hi : x);
  out = lround(x);
  return true;
}

inline void mac(const uint8_t key[kKeySize], const uint8_t* data, size_t n, uint8_t out[kMacSize]) {
  uint8_t full[crypto::kSha256Size];
  crypto::hmacSha256(key, kKeySize, data, n, full);
  memcpy(out, full, kMacSize);
}

// 编码并签名，返回报文长度；cap 不够时返回 0
inline size_t encode(const Header& h, const Reading& r, const uint8_t key[kKeySize], uint8_t* out, size_t cap) {
  uint8_t buf[kMaxSize];
  size_t n = 0;
  buf[n++] = kVersion;
  buf[n++] = h.network;
  put16(buf + n, h.node);
  n += 2;
  put32(buf + n, h.seq);
  n += 4;
  long v = 0;
  if (scaled(r.temperatureC, 100.0f, -32768.0f, 32767.0f, v)) {
    buf[n++] = kTemperature;
    buf[n++] = 2;
    put16(buf + n, static_cast<uint16_t>(static_cast<int16_t>(v)));
    n += 2;
  }
  if (scaled(r.humidityPct, 100.0f, 0.0f, 10000.0f, v)) {
    buf[n++] = kHumidity;
    buf[n++] = 2;
    put16(buf + n, static_cast<uint16_t>(v));
    n += 2;
  }
  if (scaled(r.pressureHpa, 10.0f, 0.0f, 65535.0f, v)) {
    buf[n++] = kPressure;
    buf[n++] = 2;
    put16(buf + n, static_cast<uint16_t>(v));
    n += 2;
  }
  if (r.batteryMv > 0) {
    buf[n++] = kBattery;
    buf[n++] = 2;
    put16(buf + n, r.batteryMv);
    n += 2;
  }
  buf[n++] = kUptime;
  buf[n++] = 4;
  put32(buf + n, r.uptimeS);
  n += 4;
  if (n + kMacSize > cap) return 0;
  mac(key, buf, n, buf + n);
  n += kMacSize;
  memcpy(out, buf, n);
  return n;
}

enum class Error : uint8_t { None, TooShort, TooLong, Version, Network, BadMac, BadField };

inline const char* errorName(Error e) {
  switch (e) {
    case Error::None:
      return "ok";
    case Error::TooShort:
      return "too_short";
    case Error::TooLong:
      return "too_long";
    case Error::Version:
      return "version";
    case Error::Network:
      return "network";
    case Error::BadMac:
      return "bad_mac";
    case Error::BadField:
    default:
      return "bad_field";
  }
}

// 校验签名并解码。先查签名再解析字段：签名不对的数据一个字节都不信。
inline Error decode(const uint8_t* in, size_t n, uint8_t network, const uint8_t key[kKeySize], Header& h,
                    Reading& r) {
  if (n < kHeaderSize + kMacSize) return Error::TooShort;
  if (n > kMaxSize) return Error::TooLong;
  if (in[0] != kVersion) return Error::Version;
  if (in[1] != network) return Error::Network;
  uint8_t expected[kMacSize];
  mac(key, in, n - kMacSize, expected);
  if (!crypto::equalConstTime(expected, in + n - kMacSize, kMacSize)) return Error::BadMac;

  Header hh;
  hh.network = in[1];
  hh.node = get16(in + 2);
  hh.seq = get32(in + 4);
  Reading rr;
  size_t i = kHeaderSize;
  const size_t end = n - kMacSize;
  while (i < end) {
    if (end - i < 2) return Error::BadField;
    const uint8_t type = in[i];
    const uint8_t len = in[i + 1];
    i += 2;
    if (len > end - i) return Error::BadField;
    const uint8_t* v = in + i;
    switch (type) {
      case kTemperature:
        if (len != 2) return Error::BadField;
        rr.temperatureC = static_cast<float>(static_cast<int16_t>(get16(v))) / 100.0f;
        break;
      case kHumidity:
        if (len != 2) return Error::BadField;
        rr.humidityPct = static_cast<float>(get16(v)) / 100.0f;
        break;
      case kPressure:
        if (len != 2) return Error::BadField;
        rr.pressureHpa = static_cast<float>(get16(v)) / 10.0f;
        break;
      case kBattery:
        if (len != 2) return Error::BadField;
        rr.batteryMv = get16(v);
        break;
      case kUptime:
        if (len != 4) return Error::BadField;
        rr.uptimeS = get32(v);
        break;
      default:
        break;  // 不认识的字段：跳过
    }
    i += len;
  }
  h = hh;
  r = rr;
  return Error::None;
}

// "00112233..."（32 个十六进制字符）解析成 16 字节密钥
inline bool parseKey(const char* hex, uint8_t out[kKeySize]) {
  if (hex == nullptr || strlen(hex) != 2 * kKeySize) return false;
  uint8_t k[kKeySize];
  for (size_t i = 0; i < 2 * kKeySize; ++i) {
    const char c = hex[i];
    int v = -1;
    if (c >= '0' && c <= '9') v = c - '0';
    if (c >= 'a' && c <= 'f') v = c - 'a' + 10;
    if (c >= 'A' && c <= 'F') v = c - 'A' + 10;
    if (v < 0) return false;
    if (i % 2 == 0) {
      k[i / 2] = static_cast<uint8_t>(v << 4);
    } else {
      k[i / 2] = static_cast<uint8_t>(k[i / 2] | v);
    }
  }
  memcpy(out, k, kKeySize);
  return true;
}

}  // namespace packet
