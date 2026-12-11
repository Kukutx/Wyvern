#pragma once
// SHA-256 和 HMAC-SHA256（FIPS 180-4、RFC 2104）。纯 C++，不依赖平台库，电脑上和 ESP32 上结果一致，
// 单元测试用 NIST 和 RFC 4231 的标准向量核对。报文只用它做签名，不加密。

#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace crypto {

const size_t kSha256Size = 32;
const size_t kSha256Block = 64;

class Sha256 {
 public:
  Sha256() { reset(); }

  void reset() {
    static const uint32_t kInit[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                      0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    memcpy(h_, kInit, sizeof(h_));
    bufLen_ = 0;
    totalBytes_ = 0;
  }

  void update(const uint8_t* data, size_t n) {
    totalBytes_ += n;
    while (n > 0) {
      const size_t take = (kSha256Block - bufLen_ < n) ? kSha256Block - bufLen_ : n;
      memcpy(buf_ + bufLen_, data, take);
      bufLen_ += take;
      data += take;
      n -= take;
      if (bufLen_ == kSha256Block) {
        block(buf_);
        bufLen_ = 0;
      }
    }
  }

  void finish(uint8_t out[kSha256Size]) {
    const uint64_t bits = totalBytes_ * 8ULL;
    const uint8_t one = 0x80;
    const uint8_t zero = 0x00;
    update(&one, 1);
    while (bufLen_ != 56) update(&zero, 1);
    uint8_t len[8];
    for (int i = 0; i < 8; ++i) len[i] = static_cast<uint8_t>(bits >> (56 - 8 * i));
    update(len, 8);
    for (int i = 0; i < 8; ++i) {
      out[4 * i] = static_cast<uint8_t>(h_[i] >> 24);
      out[4 * i + 1] = static_cast<uint8_t>(h_[i] >> 16);
      out[4 * i + 2] = static_cast<uint8_t>(h_[i] >> 8);
      out[4 * i + 3] = static_cast<uint8_t>(h_[i]);
    }
    reset();
  }

 private:
  static uint32_t rotr(uint32_t x, unsigned n) { return (x >> n) | (x << (32 - n)); }

  void block(const uint8_t* p) {
    static const uint32_t k[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
        0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
        0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
        0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
        0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
        0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
        0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
    uint32_t w[64];
    for (int i = 0; i < 16; ++i) {
      w[i] = (static_cast<uint32_t>(p[4 * i]) << 24) | (static_cast<uint32_t>(p[4 * i + 1]) << 16) |
             (static_cast<uint32_t>(p[4 * i + 2]) << 8) | static_cast<uint32_t>(p[4 * i + 3]);
    }
    for (int i = 16; i < 64; ++i) {
      const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
      const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
      w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = h_[0], b = h_[1], c = h_[2], d = h_[3], e = h_[4], f = h_[5], g = h_[6], h = h_[7];
    for (int i = 0; i < 64; ++i) {
      const uint32_t t1 = h + (rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25)) + ((e & f) ^ (~e & g)) + k[i] + w[i];
      const uint32_t t2 = (rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
      h = g;
      g = f;
      f = e;
      e = d + t1;
      d = c;
      c = b;
      b = a;
      a = t1 + t2;
    }
    h_[0] += a;
    h_[1] += b;
    h_[2] += c;
    h_[3] += d;
    h_[4] += e;
    h_[5] += f;
    h_[6] += g;
    h_[7] += h;
  }

  uint32_t h_[8];
  uint8_t buf_[kSha256Block];
  size_t bufLen_;
  uint64_t totalBytes_;
};

inline void sha256(const uint8_t* data, size_t n, uint8_t out[kSha256Size]) {
  Sha256 s;
  s.update(data, n);
  s.finish(out);
}

// HMAC-SHA256。密钥长于 64 字节时先做一次哈希（RFC 2104）。
inline void hmacSha256(const uint8_t* key, size_t keyLen, const uint8_t* msg, size_t msgLen,
                       uint8_t out[kSha256Size]) {
  uint8_t k[kSha256Block] = {};
  if (keyLen > kSha256Block) {
    sha256(key, keyLen, k);
  } else if (keyLen > 0) {
    memcpy(k, key, keyLen);
  }
  uint8_t pad[kSha256Block];
  Sha256 s;
  for (size_t i = 0; i < kSha256Block; ++i) pad[i] = static_cast<uint8_t>(k[i] ^ 0x36);
  s.update(pad, sizeof(pad));
  s.update(msg, msgLen);
  uint8_t inner[kSha256Size];
  s.finish(inner);
  for (size_t i = 0; i < kSha256Block; ++i) pad[i] = static_cast<uint8_t>(k[i] ^ 0x5c);
  s.update(pad, sizeof(pad));
  s.update(inner, sizeof(inner));
  s.finish(out);
}

// 比较时间和内容无关，不会因为“前几个字节就不同所以返回得早”泄露信息
inline bool equalConstTime(const uint8_t* a, const uint8_t* b, size_t n) {
  uint8_t diff = 0;
  for (size_t i = 0; i < n; ++i) diff = static_cast<uint8_t>(diff | (a[i] ^ b[i]));
  return diff == 0;
}

}  // namespace crypto
