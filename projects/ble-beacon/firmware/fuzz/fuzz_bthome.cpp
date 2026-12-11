// 广播包编码和发送策略的模糊测试（libFuzzer）：任意读数（包括 NAN、无穷大、超范围）都要得到
// 合法的 BTHome 包，解码后和输入一致；发送策略的计数不出错。
//
// 运行：python tools/native_fuzz.py projects/ble-beacon/firmware -k bthome --time 60

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "beacon.h"
#include "bthome.h"

#define CHECK(cond)                                                       \
  do {                                                                    \
    if (!(cond)) {                                                        \
      fprintf(stderr, "%s:%d: 不变量不成立：%s\n", __FILE__, __LINE__, #cond); \
      abort();                                                            \
    }                                                                     \
  } while (0)

namespace {

struct Input {
  const uint8_t* p;
  size_t n;
  uint8_t u8() {
    if (n == 0) return 0;
    --n;
    return *p++;
  }
  uint16_t u16() { return static_cast<uint16_t>(u8() | (u8() << 8U)); }
  float f32() {
    uint32_t v = 0;
    for (int i = 0; i < 4; ++i) v |= static_cast<uint32_t>(u8()) << (8 * i);
    float f;
    memcpy(&f, &v, sizeof(f));
    return f;
  }
};

bthome::Reading reading(Input& in) {
  bthome::Reading r;
  const uint8_t mode = in.u8();
  // 一半用任意位模式（含 NAN、无穷大），一半用有物理意义的范围，后者更容易触到边界
  r.temperatureC = (mode & 1) ? in.f32() : static_cast<float>(static_cast<int16_t>(in.u16())) / 100.0f;
  r.humidityPct = (mode & 2) ? in.f32() : static_cast<float>(in.u16()) / 100.0f;
  r.batteryMv = in.u16();
  r.batteryPct = beacon::liionPercent(r.batteryMv);
  return r;
}

void checkAdvert(const bthome::Reading& r, uint8_t packetId, const char* name) {
  uint8_t adv[40];
  memset(adv, 0xEE, sizeof(adv));
  const size_t n = bthome::buildAdvert(adv, sizeof(adv), r, packetId, name);
  CHECK(n > 0 && n <= bthome::kLegacyMax);
  CHECK(adv[bthome::kLegacyMax] == 0xEE);  // 不写超过 31 字节

  // AD 结构首尾相接，正好铺满 n 字节；第二个是 BTHome 的 Service Data
  size_t i = 0;
  int index = 0;
  const uint8_t* svc = nullptr;
  size_t svcLen = 0;
  while (i < n) {
    const size_t len = adv[i];
    CHECK(len >= 1 && i + 1 + len <= n);
    if (index == 1) {
      CHECK(adv[i + 1] == 0x16 && adv[i + 2] == 0xD2 && adv[i + 3] == 0xFC);
      svc = adv + i + 4;
      svcLen = len - 3;
    }
    i += 1 + len;
    ++index;
  }
  CHECK(i == n && svc != nullptr);

  bthome::Decoded d;
  CHECK(bthome::decodeServiceData(svc, svcLen, d));
  CHECK(d.hasPacketId && d.packetId == packetId);
  CHECK(d.hasBattery == (r.batteryMv > 0));
  CHECK(d.hasVoltage == (r.batteryMv > 0));
  if (d.hasVoltage) CHECK(d.voltageMv == r.batteryMv && d.batteryPct <= 100);
  const bool tOk = !isnan(r.temperatureC) && r.temperatureC >= -40.0f && r.temperatureC <= 85.0f;
  const bool hOk = !isnan(r.humidityPct) && r.humidityPct >= 0.0f && r.humidityPct <= 100.0f;
  CHECK(d.hasTemperature == tOk);
  CHECK(d.hasHumidity == hOk);
  if (tOk) CHECK(fabsf(d.temperature / 100.0f - r.temperatureC) <= 0.0051f);
  if (hOk) CHECK(fabsf(d.humidity / 100.0f - r.humidityPct) <= 0.0051f);
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  Input in{data, size};
  char name[24];
  const size_t nameLen = in.u8() % sizeof(name);
  for (size_t i = 0; i < nameLen; ++i) name[i] = static_cast<char>(in.u8() % 94 + 33);
  name[nameLen] = '\0';

  beacon::Memory m;
  beacon::reset(m);
  beacon::Policy p;
  p.heartbeatWakes = static_cast<uint16_t>(in.u8() % 20 + 1);

  while (in.n > 0) {
    const bthome::Reading r = reading(in);
    const bool force = (in.u8() & 0x80) != 0;
    const beacon::Memory before = m;
    const bool sent = beacon::onWake(m, r, p, force);
    CHECK(m.wakes == before.wakes + 1);
    if (sent) {
      CHECK(m.packetId == static_cast<uint8_t>(before.packetId + 1U));
      CHECK(m.wakesSinceSend == 0 && m.sends == before.sends + 1 && m.haveLast);
      checkAdvert(r, m.packetId, nameLen > 0 ? name : nullptr);
    } else {
      CHECK(!force && before.haveLast);
      CHECK(m.packetId == before.packetId && m.sends == before.sends);
      CHECK(m.wakesSinceSend == before.wakesSinceSend + 1);
      CHECK(m.wakesSinceSend < p.heartbeatWakes);  // 心跳：连续不发的次数有上限
    }
  }
  return 0;
}
