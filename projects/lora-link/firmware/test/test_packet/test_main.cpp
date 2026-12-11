// sha256.h 和 packet.h 的单元测试：pio test -e native
// 哈希用 NIST 和 RFC 4231 的标准向量核对；报文签名用 Python 的 hmac 模块算出的值核对。
#include <math.h>
#include <string.h>
#include <unity.h>

#include "packet.h"
#include "sha256.h"

void setUp() {}
void tearDown() {}

static void hex(const uint8_t* p, size_t n, char* out) {
  static const char kHex[] = "0123456789abcdef";
  for (size_t i = 0; i < n; ++i) {
    out[2 * i] = kHex[p[i] >> 4];
    out[2 * i + 1] = kHex[p[i] & 0x0F];
  }
  out[2 * n] = '\0';
}

static void assertSha(const char* msg, size_t n, const char* expected) {
  uint8_t d[crypto::kSha256Size];
  crypto::sha256(reinterpret_cast<const uint8_t*>(msg), n, d);
  char s[65];
  hex(d, sizeof(d), s);
  TEST_ASSERT_EQUAL_STRING(expected, s);
}

static void test_sha256_vectors() {
  assertSha("abc", 3, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  assertSha("", 0, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
  const char* m = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";  // 56 字节：填充跨块
  assertSha(m, strlen(m), "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
}

static void test_sha256_streaming_million_a() {
  crypto::Sha256 s;
  uint8_t chunk[1000];
  memset(chunk, 'a', sizeof(chunk));
  size_t left = 1000000;
  size_t step = 1;
  while (left > 0) {  // 长短不一地喂，覆盖块内、跨块、整块各种情况
    const size_t take = step < left ? step : left;
    s.update(chunk, take);
    left -= take;
    step = (step * 7 + 13) % sizeof(chunk) + 1;
  }
  uint8_t d[crypto::kSha256Size];
  s.finish(d);
  char out[65];
  hex(d, sizeof(d), out);
  TEST_ASSERT_EQUAL_STRING("cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0", out);
}

static void assertHmac(const uint8_t* key, size_t keyLen, const char* msg, const char* expected) {
  uint8_t d[crypto::kSha256Size];
  crypto::hmacSha256(key, keyLen, reinterpret_cast<const uint8_t*>(msg), strlen(msg), d);
  char s[65];
  hex(d, sizeof(d), s);
  TEST_ASSERT_EQUAL_STRING(expected, s);
}

static void test_hmac_rfc4231() {
  uint8_t k1[20];
  memset(k1, 0x0b, sizeof(k1));
  assertHmac(k1, sizeof(k1), "Hi There", "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7");
  assertHmac(reinterpret_cast<const uint8_t*>("Jefe"), 4, "what do ya want for nothing?",
             "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843");
  uint8_t k6[131];
  memset(k6, 0xaa, sizeof(k6));  // 比一个块长的密钥：先哈希
  assertHmac(k6, sizeof(k6), "Test Using Larger Than Block-Size Key - Hash Key First",
             "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54");
}

static const uint8_t kKey[packet::kKeySize] = {0x01, 0x23, 0x45, 0x67, 0x89, 0xab, 0xcd, 0xef,
                                               0x01, 0x23, 0x45, 0x67, 0x89, 0xab, 0xcd, 0xef};

static void test_encode_matches_reference() {
  // 只有运行时间的最小报文：Python 的 hmac 模块算出签名 4f98d146
  packet::Header h;
  h.network = 1;
  h.node = 1;
  h.seq = 7;
  packet::Reading r;
  r.uptimeS = 300;
  uint8_t buf[packet::kMaxSize];
  const size_t n = packet::encode(h, r, kKey, buf, sizeof(buf));
  const uint8_t expected[] = {0x01, 0x01, 0x01, 0x00, 0x07, 0x00, 0x00, 0x00, 0x05, 0x04,
                              0x2C, 0x01, 0x00, 0x00, 0x4f, 0x98, 0xd1, 0x46};
  TEST_ASSERT_EQUAL_UINT(sizeof(expected), n);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, buf, n);
}

static void test_roundtrip_all_fields() {
  packet::Header h;
  h.network = 3;
  h.node = 513;
  h.seq = 0xA1B2C3D4u;
  packet::Reading r;
  r.temperatureC = -12.34f;
  r.humidityPct = 56.78f;
  r.pressureHpa = 1013.2f;
  r.batteryMv = 3987;
  r.uptimeS = 123456;
  uint8_t buf[packet::kMaxSize];
  const size_t n = packet::encode(h, r, kKey, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_UINT(34, n);  // 头 8 + 四个 2 字节字段 16 + 运行时间 6 + 签名 4
  packet::Header h2;
  packet::Reading r2;
  TEST_ASSERT_EQUAL(static_cast<int>(packet::Error::None), static_cast<int>(packet::decode(buf, n, 3, kKey, h2, r2)));
  TEST_ASSERT_EQUAL_UINT16(513, h2.node);
  TEST_ASSERT_EQUAL_HEX32(0xA1B2C3D4u, h2.seq);
  TEST_ASSERT_FLOAT_WITHIN(0.006f, -12.34f, r2.temperatureC);
  TEST_ASSERT_FLOAT_WITHIN(0.006f, 56.78f, r2.humidityPct);
  TEST_ASSERT_FLOAT_WITHIN(0.06f, 1013.2f, r2.pressureHpa);
  TEST_ASSERT_EQUAL_UINT16(3987, r2.batteryMv);
  TEST_ASSERT_EQUAL_UINT32(123456, r2.uptimeS);
}

static void test_missing_fields_stay_nan() {
  packet::Header h;
  h.network = 1;
  packet::Reading r;
  r.humidityPct = 40.0f;
  uint8_t buf[packet::kMaxSize];
  const size_t n = packet::encode(h, r, kKey, buf, sizeof(buf));
  packet::Header h2;
  packet::Reading r2;
  TEST_ASSERT_EQUAL(static_cast<int>(packet::Error::None), static_cast<int>(packet::decode(buf, n, 1, kKey, h2, r2)));
  TEST_ASSERT_TRUE(isnan(r2.temperatureC));
  TEST_ASSERT_TRUE(isnan(r2.pressureHpa));
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 40.0f, r2.humidityPct);
  TEST_ASSERT_EQUAL_UINT16(0, r2.batteryMv);
}

static void test_tampering_is_rejected() {
  packet::Header h;
  h.network = 1;
  h.node = 2;
  h.seq = 99;
  packet::Reading r;
  r.temperatureC = 20.0f;
  uint8_t buf[packet::kMaxSize];
  const size_t n = packet::encode(h, r, kKey, buf, sizeof(buf));
  packet::Header h2;
  packet::Reading r2;
  for (size_t i = 2; i < n; ++i) {  // 改任何一个字节（版本和网络号另有检查）都过不了签名
    uint8_t copy[packet::kMaxSize];
    memcpy(copy, buf, n);
    copy[i] ^= 0x01;
    TEST_ASSERT_EQUAL(static_cast<int>(packet::Error::BadMac), static_cast<int>(packet::decode(copy, n, 1, kKey, h2, r2)));
  }
  uint8_t other[packet::kKeySize];
  memcpy(other, kKey, sizeof(other));
  other[0] ^= 0x80;  // 密钥不同
  TEST_ASSERT_EQUAL(static_cast<int>(packet::Error::BadMac), static_cast<int>(packet::decode(buf, n, 1, other, h2, r2)));
  TEST_ASSERT_EQUAL(static_cast<int>(packet::Error::Network), static_cast<int>(packet::decode(buf, n, 2, kKey, h2, r2)));
  TEST_ASSERT_EQUAL(static_cast<int>(packet::Error::TooShort), static_cast<int>(packet::decode(buf, 11, 1, kKey, h2, r2)));
  buf[0] = 9;
  TEST_ASSERT_EQUAL(static_cast<int>(packet::Error::Version), static_cast<int>(packet::decode(buf, n, 1, kKey, h2, r2)));
}

// 手工拼一个签名正确的报文，检查字段解析的边界
static size_t signedPacket(const uint8_t* body, size_t bodyLen, uint8_t* out) {
  const uint8_t header[] = {packet::kVersion, 1, 1, 0, 1, 0, 0, 0};
  memcpy(out, header, sizeof(header));
  memcpy(out + sizeof(header), body, bodyLen);
  const size_t n = sizeof(header) + bodyLen;
  packet::mac(kKey, out, n, out + n);
  return n + packet::kMacSize;
}

static void test_fields_are_parsed_strictly() {
  packet::Header h;
  packet::Reading r;
  uint8_t buf[packet::kMaxSize];
  const uint8_t unknown[] = {0x7E, 3, 1, 2, 3, 0x05, 4, 10, 0, 0, 0};  // 不认识的字段跳过，后面的照常解析
  size_t n = signedPacket(unknown, sizeof(unknown), buf);
  TEST_ASSERT_EQUAL(static_cast<int>(packet::Error::None), static_cast<int>(packet::decode(buf, n, 1, kKey, h, r)));
  TEST_ASSERT_EQUAL_UINT32(10, r.uptimeS);
  const uint8_t wrongLen[] = {0x01, 3, 1, 2, 3};  // 温度字段长度不对
  n = signedPacket(wrongLen, sizeof(wrongLen), buf);
  TEST_ASSERT_EQUAL(static_cast<int>(packet::Error::BadField), static_cast<int>(packet::decode(buf, n, 1, kKey, h, r)));
  const uint8_t overrun[] = {0x05, 9, 1, 2};  // 长度超出报文
  n = signedPacket(overrun, sizeof(overrun), buf);
  TEST_ASSERT_EQUAL(static_cast<int>(packet::Error::BadField), static_cast<int>(packet::decode(buf, n, 1, kKey, h, r)));
  const uint8_t dangling[] = {0x05};  // 只剩类型没有长度
  n = signedPacket(dangling, sizeof(dangling), buf);
  TEST_ASSERT_EQUAL(static_cast<int>(packet::Error::BadField), static_cast<int>(packet::decode(buf, n, 1, kKey, h, r)));
}

static void test_values_are_clamped() {
  packet::Header h;
  packet::Reading r;
  r.temperatureC = 500.0f;     // 超出 int16 × 0.01 的范围
  r.humidityPct = -5.0f;
  uint8_t buf[packet::kMaxSize];
  const size_t n = packet::encode(h, r, kKey, buf, sizeof(buf));
  packet::Header h2;
  packet::Reading r2;
  TEST_ASSERT_EQUAL(static_cast<int>(packet::Error::None), static_cast<int>(packet::decode(buf, n, 0, kKey, h2, r2)));
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 327.67f, r2.temperatureC);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, r2.humidityPct);
  TEST_ASSERT_EQUAL_UINT(0, packet::encode(h, r, kKey, buf, 10));  // 缓冲区不够
}

static void test_parse_key() {
  uint8_t k[packet::kKeySize];
  TEST_ASSERT_TRUE(packet::parseKey("0123456789abcdefABCDEF0123456789", k));
  TEST_ASSERT_EQUAL_HEX8(0x01, k[0]);
  TEST_ASSERT_EQUAL_HEX8(0xEF, k[7]);
  TEST_ASSERT_EQUAL_HEX8(0xAB, k[8]);
  TEST_ASSERT_FALSE(packet::parseKey("0123", k));
  TEST_ASSERT_FALSE(packet::parseKey("0123456789abcdefABCDEF012345678g", k));
  TEST_ASSERT_FALSE(packet::parseKey(nullptr, k));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_sha256_vectors);
  RUN_TEST(test_sha256_streaming_million_a);
  RUN_TEST(test_hmac_rfc4231);
  RUN_TEST(test_encode_matches_reference);
  RUN_TEST(test_roundtrip_all_fields);
  RUN_TEST(test_missing_fields_stay_nan);
  RUN_TEST(test_tampering_is_rejected);
  RUN_TEST(test_fields_are_parsed_strictly);
  RUN_TEST(test_values_are_clamped);
  RUN_TEST(test_parse_key);
  return UNITY_END();
}
