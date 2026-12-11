// packet.h 的模糊测试（libFuzzer）：任意字节当作收到的报文解码不能越界；
// 签名对的报文重新编码再解码，内容不变；随机读数编码后能原样解出，改任何一个字节都过不了签名。
//
// 运行：python tools/native_fuzz.py projects/lora-link/firmware -k packet --time 60

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "packet.h"

#define CHECK(cond)                                                       \
  do {                                                                    \
    if (!(cond)) {                                                        \
      fprintf(stderr, "%s:%d: 不变量不成立：%s\n", __FILE__, __LINE__, #cond); \
      abort();                                                            \
    }                                                                     \
  } while (0)

static const uint8_t kKey[packet::kKeySize] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};

static bool sameFloat(float a, float b, float tol) { return (isnan(a) && isnan(b)) || fabsf(a - b) <= tol; }

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  // 1. 原样当作收到的报文（多数会因签名不对被拒，签名对的部分靠第 2 步覆盖）
  packet::Header h;
  packet::Reading r;
  const uint8_t network = size > 0 ? static_cast<uint8_t>(data[0] & 3) : 0;
  const packet::Error e = packet::decode(data, size, network, kKey, h, r);
  CHECK(e <= packet::Error::BadField);

  if (size < 16) return 0;
  // 2. 用输入拼一个读数和报头，编码、解码、比对
  packet::Header in;
  in.network = data[0];
  in.node = packet::get16(data + 1);
  in.seq = packet::get32(data + 3);
  packet::Reading rd;
  const int16_t t = static_cast<int16_t>(packet::get16(data + 7));
  rd.temperatureC = (data[15] & 1) ? NAN : static_cast<float>(t) / 37.0f;
  rd.humidityPct = (data[15] & 2) ? NAN : static_cast<float>(data[9]) * 0.7f - 20.0f;
  rd.pressureHpa = (data[15] & 4) ? NAN : static_cast<float>(packet::get16(data + 10)) / 9.0f;
  rd.batteryMv = (data[15] & 8) ? 0 : packet::get16(data + 12);
  rd.uptimeS = packet::get32(data + 11);
  uint8_t buf[packet::kMaxSize];
  const size_t n = packet::encode(in, rd, kKey, buf, sizeof(buf));
  CHECK(n >= packet::kHeaderSize + 6 + packet::kMacSize && n <= sizeof(buf));
  packet::Header out;
  packet::Reading ro;
  CHECK(packet::decode(buf, n, in.network, kKey, out, ro) == packet::Error::None);
  CHECK(out.node == in.node && out.seq == in.seq && out.network == in.network);
  CHECK(ro.uptimeS == rd.uptimeS);
  CHECK(ro.batteryMv == rd.batteryMv);
  // 数值按比例取整，超出范围的夹到边界
  const float tc = isnan(rd.temperatureC) ? NAN : fminf(fmaxf(rd.temperatureC, -327.68f), 327.67f);
  const float hc = isnan(rd.humidityPct) ? NAN : fminf(fmaxf(rd.humidityPct, 0.0f), 100.0f);
  const float pc = isnan(rd.pressureHpa) ? NAN : fminf(fmaxf(rd.pressureHpa, 0.0f), 6553.5f);
  CHECK(sameFloat(ro.temperatureC, tc, 0.006f));
  CHECK(sameFloat(ro.humidityPct, hc, 0.006f));
  CHECK(sameFloat(ro.pressureHpa, pc, 0.06f));

  // 3. 改一个字节：版本或网络号变了报对应错误，其余一律签名错误
  const size_t at = data[14] % n;
  buf[at] ^= static_cast<uint8_t>(data[15] | 1);
  const packet::Error te = packet::decode(buf, n, in.network, kKey, out, ro);
  if (at == 0) {
    CHECK(te == packet::Error::Version);
  } else if (at == 1) {
    CHECK(te == packet::Error::Network);
  } else {
    CHECK(te == packet::Error::BadMac);
  }
  return 0;
}
