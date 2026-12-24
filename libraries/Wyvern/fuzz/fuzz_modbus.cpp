// wyvern_modbus.h 的模糊测试（libFuzzer）：任意请求参数和任意回复字节都不能越界或触发未定义行为；
// 请求的接受 / 拒绝和组出的帧、回复的判定结果和取出的数值，都要和这里独立写的参考实现一致
// （CRC 也是另写的一份）；结束后再来的字节不改变结果，update() 恰好报告一次，超时按无符号时间差算。
//
// 输入：前 8 字节是请求（功能码、地址、起始、个数 / 数值、缓冲区大小、回复的构造方式、发送时刻），
// 其余字节是回复或对一份正确回复的改动。
//
// 运行：python tools/native_fuzz.py libraries/Wyvern -k modbus --time 60

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <vector>

#include "wyvern_modbus.h"

#define CHECK(cond)                                                            \
  do {                                                                         \
    if (!(cond)) {                                                             \
      fprintf(stderr, "%s:%d: 不变量不成立：%s\n", __FILE__, __LINE__, #cond); \
      abort();                                                                 \
    }                                                                          \
  } while (0)

using wyvern::ModbusRtu;

namespace {

const uint8_t kFns[] = {1, 2, 3, 4, 5, 6, 16};

// 参考 CRC：按 Modbus 规范的文字描述逐位算（与库里的模板实现分开写）
uint16_t refCrc(const std::vector<uint8_t>& b, size_t n) {
  uint32_t reg = 0xFFFF;
  for (size_t i = 0; i < n; i++) {
    reg ^= b[i];
    for (int k = 0; k < 8; k++) {
      bool lsb = (reg & 1u) != 0;
      reg >>= 1;
      if (lsb) reg ^= 0xA001u;
    }
  }
  return static_cast<uint16_t>(reg);
}

void appendCrc(std::vector<uint8_t>& b) {
  uint16_t c = refCrc(b, b.size());
  b.push_back(static_cast<uint8_t>(c));
  b.push_back(static_cast<uint8_t>(c >> 8));
}

struct Req {
  uint8_t fn, addr;
  uint16_t start, n;  // n：读的个数、写的个数，或单写的数值
  uint8_t cap;
  std::vector<uint16_t> values;
};

bool isRead(uint8_t fn) { return fn >= 1 && fn <= 4; }
bool isBits(uint8_t fn) { return fn == 1 || fn == 2; }

// 回复里数据部分的字节数（读请求）
unsigned dataLen(const Req& r) { return isBits(r.fn) ? (r.n + 7u) / 8u : 2u * r.n; }

// 参考：请求是否合法（规范上限、缓冲区放得下请求和回复）
bool refValid(const Req& r) {
  if (r.addr > 247) return false;
  if (r.cap < 8) return false;
  if (isRead(r.fn)) {
    if (r.addr == 0 || r.n == 0) return false;
    if (r.n > (isBits(r.fn) ? 2000u : 125u)) return false;
    if (unsigned(r.start) + r.n > 65536u) return false;
    return 5u + dataLen(r) <= r.cap;
  }
  if (r.fn == 16) {
    if (r.n == 0 || r.n > 123 || unsigned(r.start) + r.n > 65536u) return false;
    return 9u + 2u * r.n <= r.cap;
  }
  return true;  // 05、06
}

std::vector<uint8_t> refFrame(const Req& r) {
  std::vector<uint8_t> f;
  f.push_back(r.addr);
  f.push_back(r.fn);
  f.push_back(static_cast<uint8_t>(r.start >> 8));
  f.push_back(static_cast<uint8_t>(r.start));
  uint16_t second = r.n;
  if (r.fn == 5) second = r.n != 0 ? 0xFF00 : 0;
  f.push_back(static_cast<uint8_t>(second >> 8));
  f.push_back(static_cast<uint8_t>(second));
  if (r.fn == 16) {
    f.push_back(static_cast<uint8_t>(2 * r.n));
    for (uint16_t v : r.values) {
      f.push_back(static_cast<uint8_t>(v >> 8));
      f.push_back(static_cast<uint8_t>(v));
    }
  }
  appendCrc(f);
  return f;
}

struct Outcome {
  ModbusRtu::Status status;
  std::vector<uint8_t> frame;  // 去掉开头杂波后的回复
  size_t used;                 // 判定时用掉的输入字节数（之后的字节不该有影响）
};

// 参考：按规范逐字节判定回复
Outcome refParse(const Req& r, const std::vector<uint8_t>& request, const std::vector<uint8_t>& in) {
  Outcome o{ModbusRtu::Waiting, {}, in.size()};
  for (size_t i = 0; i < in.size(); i++) {
    uint8_t b = in[i];
    if (o.frame.empty() && (b == 0x00 || b == 0xFF)) continue;
    o.frame.push_back(b);
    const std::vector<uint8_t>& f = o.frame;
    size_t need = 0;
    bool exc = f.size() >= 2 && f[1] == (r.fn | 0x80);
    if (f.size() == 1 && f[0] != r.addr) o.status = ModbusRtu::BadReply;
    if (f.size() == 2 && !exc && f[1] != r.fn) o.status = ModbusRtu::BadReply;
    if (f.size() >= 2 && o.status == ModbusRtu::Waiting) {
      if (exc) {
        need = 5;
      } else if (!isRead(r.fn)) {
        need = 8;
      } else if (f.size() >= 3) {
        if (f[2] != dataLen(r)) {
          o.status = ModbusRtu::BadReply;
        } else {
          need = 5 + f[2];
        }
      }
    }
    if (o.status == ModbusRtu::Waiting && need != 0 && f.size() == need) {
      uint16_t c = refCrc(f, need - 2);
      if (f[need - 2] != (c & 0xFF) || f[need - 1] != (c >> 8)) {
        o.status = ModbusRtu::CrcError;
      } else if (exc) {
        o.status = ModbusRtu::Exception;
      } else if (!isRead(r.fn) && !std::equal(f.begin() + 2, f.begin() + 6, request.begin() + 2)) {
        o.status = ModbusRtu::BadReply;
      } else {
        o.status = ModbusRtu::Ok;
      }
    }
    if (o.status != ModbusRtu::Waiting) {
      o.used = i + 1;
      break;
    }
  }
  return o;
}

bool issue(ModbusRtu& m, const Req& r) {
  switch (r.fn) {
    case 1:
      return m.readCoils(r.addr, r.start, r.n);
    case 2:
      return m.readDiscreteInputs(r.addr, r.start, r.n);
    case 3:
      return m.readHolding(r.addr, r.start, r.n);
    case 4:
      return m.readInput(r.addr, r.start, r.n);
    case 5:
      return m.writeCoil(r.addr, r.start, r.n != 0);
    case 6:
      return m.writeRegister(r.addr, r.start, r.n);
    default:
      return m.writeRegisters(r.addr, r.start, r.values.empty() ? nullptr : r.values.data(),
                              static_cast<uint16_t>(r.n));
  }
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  if (size < 8) return 0;
  Req r;
  r.fn = kFns[data[0] % 7];
  r.addr = data[1];
  r.start = static_cast<uint16_t>(data[2] << 8 | data[3]);
  r.n = static_cast<uint16_t>(data[4] << 8 | data[5]);
  if (isRead(r.fn) || r.fn == 16) {
    if (data[7] & 0x80) r.n = static_cast<uint16_t>(r.n % 130);  // 多数时候用合理的个数
    if (isBits(r.fn) && (data[7] & 0x40)) r.n = static_cast<uint16_t>(data[5] * 8 % 2004);
  }
  r.cap = data[6];
  const uint8_t mode = data[7] & 3;
  const uint32_t now = 0xFFFFFF00u + data[7];  // 靠近 millis() 回绕
  data += 8;
  size -= 8;
  if (r.fn == 16 && r.n <= 123) {
    for (uint16_t i = 0; i < r.n; i++) r.values.push_back(static_cast<uint16_t>(i * 7919u));
  }

  std::vector<uint8_t> storage(r.cap + 1u, 0xA5);  // 多一个哨兵字节：库不能写过 cap
  ModbusRtu m(storage.data(), r.cap, 100);
  const bool valid = refValid(r) && (r.fn != 16 || !r.values.empty());
  const bool accepted = issue(m, r);
  CHECK(accepted == valid);
  CHECK(storage[r.cap] == 0xA5);
  if (!accepted) {
    CHECK(m.status() == ModbusRtu::Idle);
    CHECK(m.frameLength() == 0);
    return 0;
  }
  const std::vector<uint8_t> request = refFrame(r);
  CHECK(m.status() == ModbusRtu::Pending);
  CHECK(m.frameLength() == request.size());
  CHECK(memcmp(m.frame(), request.data(), request.size()) == 0);
  CHECK(!issue(m, r));  // 正忙

  // 回复：0 = 原样用输入；1、2 = 一份正确的回复再按输入改动；3 = 异常回复
  std::vector<uint8_t> in;
  if (mode == 0) {
    in.assign(data, data + size);
  } else {
    std::vector<uint8_t> good;
    good.push_back(r.addr);
    if (mode == 3) {
      good.push_back(static_cast<uint8_t>(r.fn | 0x80));
      good.push_back(size > 0 ? data[0] : 2);
    } else if (isRead(r.fn)) {
      good.push_back(r.fn);
      good.push_back(static_cast<uint8_t>(dataLen(r)));
      for (unsigned i = 0; i < dataLen(r); i++) good.push_back(i < size ? data[i] : static_cast<uint8_t>(i));
    } else {
      good.assign(request.begin(), request.begin() + 6);
    }
    appendCrc(good);
    // 改动：每 2 字节一组（位置、异或值），位置 0xFE 表示在开头插杂波，0xFD 表示截掉最后一个字节
    if (mode == 2) {
      for (size_t i = 0; i + 1 < size && i < 8; i += 2) {
        uint8_t at = data[i], x = data[i + 1];
        if (at == 0xFE) {
          good.insert(good.begin(), (x & 1) ? 0xFF : 0x00);
        } else if (at == 0xFD) {
          if (!good.empty()) good.pop_back();
        } else if (!good.empty()) {
          good[at % good.size()] ^= x;
        }
      }
    }
    in = good;
    in.insert(in.end(), data, data + (size < 4 ? size : 4));  // 后面再跟几个多余字节
  }

  const bool broadcast = r.addr == 0;
  m.sent(now, 7);
  if (broadcast) {
    CHECK(m.status() == ModbusRtu::Ok);
    CHECK(m.update(now));
    CHECK(!m.update(now + 1000));
    for (uint8_t b : in) m.feed(b);
    CHECK(m.ok());
    CHECK(m.count() == 0);
    return 0;
  }
  CHECK(m.status() == ModbusRtu::Waiting);
  CHECK(!m.update(now + 106));  // 超时 100 + 7 ms

  Outcome want = refParse(r, request, in);
  for (size_t i = 0; i < in.size(); i++) {
    m.feed(in[i]);
    CHECK(storage[r.cap] == 0xA5);
    if (i + 1 < want.used) CHECK(m.status() == ModbusRtu::Waiting);
  }
  CHECK(m.status() == want.status);

  if (want.status == ModbusRtu::Waiting) {
    CHECK(!m.update(now + 106));
    CHECK(m.update(now + 107));
    CHECK(m.status() == ModbusRtu::Timeout);
  } else {
    CHECK(m.update(now + 106));
  }
  CHECK(!m.update(now + 5000));
  CHECK(!m.busy());

  // 取值和参考一致；越界、类型不符时为 0 / false
  const std::vector<uint8_t>& f = want.frame;
  const bool ok = m.status() == ModbusRtu::Ok;
  CHECK(m.exceptionCode() == (m.status() == ModbusRtu::Exception ? f[2] : 0));
  CHECK(m.count() == (ok && isRead(r.fn) ? r.n : 0));
  for (uint32_t i = 0; i < 2100; i += (i < 300 ? 1 : 97)) {
    uint16_t idx = static_cast<uint16_t>(i);
    uint16_t reg = 0;
    if (ok && (r.fn == 3 || r.fn == 4) && i < r.n) reg = static_cast<uint16_t>(f[3 + 2 * i] << 8 | f[4 + 2 * i]);
    CHECK(m.reg(idx) == reg);
    bool bit = ok && isBits(r.fn) && i < r.n && ((f[3 + i / 8] >> (i % 8)) & 1);
    CHECK(m.bitAt(idx) == bit);
    uint32_t hi = 0, lo = 0;
    if (ok && (r.fn == 3 || r.fn == 4) && i + 1 < r.n) {
      hi = static_cast<uint32_t>(reg) << 16 | (f[5 + 2 * i] << 8 | f[6 + 2 * i]);
      lo = static_cast<uint32_t>(f[5 + 2 * i] << 8 | f[6 + 2 * i]) << 16 | reg;
    }
    CHECK(m.u32(idx) == hi);
    CHECK(m.u32(idx, true) == lo);
  }

  // 结束后再来的字节不改结果
  ModbusRtu::Status s = m.status();
  for (size_t i = 0; i < size; i++) m.feed(data[i]);
  CHECK(m.status() == s);
  CHECK(!m.update(now + 6000));
  return 0;
}
