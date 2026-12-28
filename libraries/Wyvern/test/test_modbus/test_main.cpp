// 纯逻辑：Modbus RTU 主站的组帧、收回复、校验和超时。报文样例和 CRC 用独立实现核对过，
// 部分取自 Modbus 规范和常见设备手册（XY-MD02 温湿度变送器、继电器板）。
#include <string.h>
#include <unity.h>

#include <wyvern_modbus.h>

using namespace wyvern;

void setUp() {}
void tearDown() {}

static void expectFrame(const ModbusRtu& m, const uint8_t* want, uint8_t len) {
  TEST_ASSERT_EQUAL(ModbusRtu::Pending, m.status());
  TEST_ASSERT_EQUAL_UINT8(len, m.frameLength());
  TEST_ASSERT_EQUAL_HEX8_ARRAY(want, m.frame(), len);
}

static void feedAll(ModbusRtu& m, const uint8_t* b, size_t n) {
  for (size_t i = 0; i < n; i++) m.feed(b[i]);
}

void test_modbus_request_frames() {
  uint8_t buf[41];
  ModbusRtu m(buf, sizeof(buf));

  const uint8_t readHolding[] = {0x01, 0x03, 0x00, 0x00, 0x00, 0x0A, 0xC5, 0xCD};
  TEST_ASSERT_TRUE(m.readHolding(1, 0, 10));
  expectFrame(m, readHolding, sizeof(readHolding));
  m.cancel();

  const uint8_t readInput[] = {0x01, 0x04, 0x00, 0x01, 0x00, 0x02, 0x20, 0x0B};  // XY-MD02 读温湿度
  TEST_ASSERT_TRUE(m.readInput(1, 1, 2));
  expectFrame(m, readInput, sizeof(readInput));
  m.cancel();

  const uint8_t writeReg[] = {0x01, 0x06, 0x00, 0x01, 0x00, 0x03, 0x98, 0x0B};
  TEST_ASSERT_TRUE(m.writeRegister(1, 1, 3));
  expectFrame(m, writeReg, sizeof(writeReg));
  m.cancel();

  const uint8_t coilOn[] = {0x01, 0x05, 0x00, 0x00, 0xFF, 0x00, 0x8C, 0x3A};  // 继电器板 1 号吸合
  TEST_ASSERT_TRUE(m.writeCoil(1, 0, true));
  expectFrame(m, coilOn, sizeof(coilOn));
  m.cancel();

  const uint8_t readCoils[] = {0x01, 0x01, 0x00, 0x00, 0x00, 0x08, 0x3D, 0xCC};
  TEST_ASSERT_TRUE(m.readCoils(1, 0, 8));
  expectFrame(m, readCoils, sizeof(readCoils));
  m.cancel();

  const uint16_t values[] = {0x000A, 0x0102};
  const uint8_t writeRegs[] = {0x01, 0x10, 0x00, 0x10, 0x00, 0x02, 0x04, 0x00, 0x0A, 0x01, 0x02, 0x52, 0xF0};
  TEST_ASSERT_TRUE(m.writeRegisters(1, 0x10, values, 2));
  expectFrame(m, writeRegs, sizeof(writeRegs));
}

void test_modbus_rejects_bad_requests() {
  uint8_t buf[13];  // 13 字节：最多读 4 个寄存器或 64 个线圈，写 2 个寄存器
  ModbusRtu m(buf, sizeof(buf));
  const uint16_t v[3] = {1, 2, 3};
  TEST_ASSERT_FALSE(m.readHolding(0, 0, 1));  // 广播不能读
  TEST_ASSERT_FALSE(m.readHolding(248, 0, 1));
  TEST_ASSERT_FALSE(m.readHolding(1, 0, 0));
  TEST_ASSERT_FALSE(m.readHolding(1, 0, 5));       // 回复 5 + 10 字节放不下
  TEST_ASSERT_FALSE(m.readHolding(1, 0xFFFF, 2));  // 地址越过 0xFFFF
  TEST_ASSERT_FALSE(m.readCoils(1, 0, 65));        // 回复数据 9 字节放不下
  TEST_ASSERT_FALSE(m.writeRegisters(1, 0, v, 3));
  TEST_ASSERT_FALSE(m.writeRegisters(1, 0, nullptr, 1));
  TEST_ASSERT_FALSE(m.writeRegister(250, 0, 1));
  TEST_ASSERT_EQUAL(ModbusRtu::Idle, m.status());
  TEST_ASSERT_EQUAL_UINT8(0, m.frameLength());

  TEST_ASSERT_TRUE(m.readCoils(1, 0, 64));
  TEST_ASSERT_TRUE(m.busy());
  TEST_ASSERT_FALSE(m.readHolding(1, 0, 1));  // 正忙
  m.sent(0);
  TEST_ASSERT_FALSE(m.writeRegister(1, 0, 1));

  uint8_t big[255];
  ModbusRtu wide(big, sizeof(big));
  TEST_ASSERT_TRUE(wide.readHolding(1, 0, 125));
  wide.cancel();
  TEST_ASSERT_FALSE(wide.readHolding(1, 0, 126));  // 规范上限
  TEST_ASSERT_TRUE(wide.readDiscreteInputs(1, 0, 2000));
  wide.cancel();
  TEST_ASSERT_FALSE(wide.readDiscreteInputs(1, 0, 2001));
}

void test_modbus_read_registers_reply() {
  uint8_t buf[41];
  ModbusRtu m(buf, sizeof(buf));
  TEST_ASSERT_TRUE(m.readInput(1, 1, 2));
  m.sent(1000);
  TEST_ASSERT_EQUAL(ModbusRtu::Waiting, m.status());
  TEST_ASSERT_EQUAL_UINT8(0, m.frameLength());
  TEST_ASSERT_FALSE(m.update(1100));
  const uint8_t reply[] = {0x01, 0x04, 0x04, 0x01, 0x31, 0x02, 0x22, 0x2A, 0xCE};  // 30.5 ℃、54.6 %
  feedAll(m, reply, sizeof(reply) - 1);
  TEST_ASSERT_FALSE(m.update(1150));
  m.feed(reply[sizeof(reply) - 1]);
  TEST_ASSERT_TRUE(m.update(1150));
  TEST_ASSERT_FALSE(m.update(1151));  // 只报告一次
  TEST_ASSERT_TRUE(m.ok());
  TEST_ASSERT_FALSE(m.busy());
  TEST_ASSERT_EQUAL_UINT16(2, m.count());
  TEST_ASSERT_EQUAL_UINT16(305, m.reg(0));
  TEST_ASSERT_EQUAL_UINT16(546, m.reg(1));
  TEST_ASSERT_EQUAL_UINT16(0, m.reg(2));  // 越界
  TEST_ASSERT_EQUAL_HEX32(0x01310222u, m.u32(0));
  TEST_ASSERT_EQUAL_HEX32(0x02220131u, m.u32(0, true));
  TEST_ASSERT_EQUAL_HEX32(0, m.u32(1));  // 第二个字越界
  m.feed(0x55);                          // 结束后的字节不影响结果
  TEST_ASSERT_TRUE(m.ok());
  TEST_ASSERT_EQUAL_UINT16(305, m.reg(0));
}

void test_modbus_signed_and_float_values() {
  uint8_t buf[41];
  ModbusRtu m(buf, sizeof(buf));
  TEST_ASSERT_TRUE(m.readHolding(7, 0, 4));
  m.sent(0);
  // -2（0xFFFE）、0xFFFF，以及 230.5f = 0x43668000（高字在前）
  uint8_t reply[13] = {0x07, 0x03, 0x08, 0xFF, 0xFE, 0xFF, 0xFF, 0x43, 0x66, 0x80, 0x00};
  uint16_t c = crc16Modbus(reply, 11);
  reply[11] = static_cast<uint8_t>(c & 0xFF);
  reply[12] = static_cast<uint8_t>(c >> 8);
  feedAll(m, reply, sizeof(reply));
  TEST_ASSERT_TRUE(m.update(1));
  TEST_ASSERT_TRUE(m.ok());
  TEST_ASSERT_EQUAL_INT16(-2, m.i16(0));
  TEST_ASSERT_EQUAL_INT32(-65537, m.i32(0));    // 高字在前：0xFFFEFFFF
  TEST_ASSERT_EQUAL_INT32(-2, m.i32(0, true));  // 低字在前：0xFFFFFFFE
  TEST_ASSERT_EQUAL_FLOAT(230.5f, m.f32(2));
  TEST_ASSERT_FALSE(m.bitAt(0));  // 不是读线圈的请求
}

void test_modbus_read_coils_reply() {
  uint8_t buf[41];
  ModbusRtu m(buf, sizeof(buf));
  TEST_ASSERT_TRUE(m.readCoils(1, 20, 19));  // 规范里的例子：19 个线圈，3 字节
  m.sent(0);
  const uint8_t reply[] = {0x01, 0x01, 0x03, 0xCD, 0x6B, 0x05, 0x42, 0x82};
  feedAll(m, reply, sizeof(reply));
  TEST_ASSERT_TRUE(m.update(5));
  TEST_ASSERT_TRUE(m.ok());
  TEST_ASSERT_EQUAL_UINT16(19, m.count());
  const uint8_t expect[19] = {1, 0, 1, 1, 0, 0, 1, 1, 1, 1, 0, 1, 0, 1, 1, 0, 1, 0, 1};  // 0xCD 0x6B 0x05，低位在前
  for (uint16_t i = 0; i < 19; i++) TEST_ASSERT_EQUAL_MESSAGE(expect[i] != 0, m.bitAt(i), "coil");
  TEST_ASSERT_FALSE(m.bitAt(19));
  TEST_ASSERT_EQUAL_UINT16(0, m.reg(0));  // 不是读寄存器的请求
}

void test_modbus_write_echo_and_mismatch() {
  uint8_t buf[41];
  ModbusRtu m(buf, sizeof(buf));
  const uint8_t echo[] = {0x01, 0x06, 0x00, 0x01, 0x00, 0x03, 0x98, 0x0B};
  TEST_ASSERT_TRUE(m.writeRegister(1, 1, 3));
  m.sent(0);
  feedAll(m, echo, sizeof(echo));
  TEST_ASSERT_TRUE(m.update(1));
  TEST_ASSERT_TRUE(m.ok());
  TEST_ASSERT_EQUAL_UINT16(0, m.count());

  // CRC 对、但回显的数值不是请求的值
  TEST_ASSERT_TRUE(m.writeRegister(1, 1, 4));
  m.sent(0);
  feedAll(m, echo, sizeof(echo));
  TEST_ASSERT_TRUE(m.update(1));
  TEST_ASSERT_EQUAL(ModbusRtu::BadReply, m.status());

  const uint16_t values[] = {0x000A, 0x0102};
  const uint8_t ack[] = {0x01, 0x10, 0x00, 0x10, 0x00, 0x02, 0x40, 0x0D};
  TEST_ASSERT_TRUE(m.writeRegisters(1, 0x10, values, 2));
  m.sent(0);
  feedAll(m, ack, sizeof(ack));
  TEST_ASSERT_TRUE(m.update(1));
  TEST_ASSERT_TRUE(m.ok());
}

void test_modbus_exception_crc_and_bad_replies() {
  uint8_t buf[41];
  ModbusRtu m(buf, sizeof(buf));
  const uint8_t exc[] = {0x01, 0x83, 0x02, 0xC0, 0xF1};  // 非法地址
  TEST_ASSERT_TRUE(m.readHolding(1, 0x4000, 1));
  m.sent(0);
  feedAll(m, exc, sizeof(exc));
  TEST_ASSERT_TRUE(m.update(1));
  TEST_ASSERT_EQUAL(ModbusRtu::Exception, m.status());
  TEST_ASSERT_EQUAL_UINT8(ModbusRtu::kIllegalAddress, m.exceptionCode());
  TEST_ASSERT_EQUAL_UINT16(0, m.reg(0));
  TEST_ASSERT_EQUAL_STRING("exception", ModbusRtu::statusName(m.status()));

  // 数据位翻转：CRC 不对
  uint8_t reply[] = {0x01, 0x04, 0x04, 0x01, 0x31, 0x02, 0x22, 0x2A, 0xCE};
  reply[4] ^= 0x10;
  TEST_ASSERT_TRUE(m.readInput(1, 1, 2));
  m.sent(0);
  feedAll(m, reply, sizeof(reply));
  TEST_ASSERT_TRUE(m.update(1));
  TEST_ASSERT_EQUAL(ModbusRtu::CrcError, m.status());
  TEST_ASSERT_EQUAL_UINT8(0, m.exceptionCode());
  TEST_ASSERT_EQUAL_UINT16(0, m.reg(0));

  // 别的从站地址、别的功能码、字节数不对：收到那个字节就判错，不等超时
  const uint8_t wrongAddr[] = {0x02};
  const uint8_t wrongFn[] = {0x01, 0x03};
  const uint8_t wrongCount[] = {0x01, 0x04, 0x02};
  const uint8_t* bad[] = {wrongAddr, wrongFn, wrongCount};
  const size_t len[] = {1, 2, 3};
  for (int i = 0; i < 3; i++) {
    TEST_ASSERT_TRUE(m.readInput(1, 1, 2));
    m.sent(0);
    feedAll(m, bad[i], len[i]);
    TEST_ASSERT_TRUE(m.update(1));
    TEST_ASSERT_EQUAL(ModbusRtu::BadReply, m.status());
  }
}

void test_modbus_skips_leading_glitch_bytes() {
  uint8_t buf[41];
  ModbusRtu m(buf, sizeof(buf));
  TEST_ASSERT_TRUE(m.readInput(1, 1, 2));
  m.sent(0);
  const uint8_t reply[] = {0x00, 0xFF, 0x01, 0x04, 0x04, 0x01, 0x31, 0x02, 0x22, 0x2A, 0xCE};
  feedAll(m, reply, sizeof(reply));
  TEST_ASSERT_TRUE(m.update(1));
  TEST_ASSERT_TRUE(m.ok());
  TEST_ASSERT_EQUAL_UINT16(546, m.reg(1));
}

void test_modbus_timeout_and_wraparound() {
  uint8_t buf[41];
  ModbusRtu m(buf, sizeof(buf), 100);
  TEST_ASSERT_TRUE(m.readHolding(3, 0, 1));
  const uint32_t t0 = 0xFFFFFFC0u;  // millis() 快要回绕
  m.sent(t0, 20);                   // 还有 20 ms 没发完，一起算进超时
  m.feed(0x03);
  TEST_ASSERT_FALSE(m.update(t0 + 119));
  TEST_ASSERT_TRUE(m.update(t0 + 120));
  TEST_ASSERT_EQUAL(ModbusRtu::Timeout, m.status());
  m.feed(0x03);  // 超时后迟到的字节忽略
  TEST_ASSERT_EQUAL(ModbusRtu::Timeout, m.status());
  TEST_ASSERT_FALSE(m.update(t0 + 500));
  TEST_ASSERT_EQUAL_UINT16(100, m.timeoutMs());

  // 新请求清掉上一次的结果
  TEST_ASSERT_TRUE(m.readHolding(3, 0, 1));
  TEST_ASSERT_EQUAL(ModbusRtu::Pending, m.status());
  m.cancel();
  TEST_ASSERT_EQUAL(ModbusRtu::Idle, m.status());
  TEST_ASSERT_FALSE(m.update(t0 + 1000));
}

void test_modbus_broadcast_write_completes_on_send() {
  uint8_t buf[41];
  ModbusRtu m(buf, sizeof(buf));
  TEST_ASSERT_TRUE(m.writeRegister(ModbusRtu::kBroadcast, 2, 1));
  m.sent(10);
  TEST_ASSERT_TRUE(m.update(10));
  TEST_ASSERT_TRUE(m.ok());
  m.feed(0x00);  // 广播没有回复，收到什么都不管
  TEST_ASSERT_TRUE(m.ok());
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_modbus_request_frames);
  RUN_TEST(test_modbus_rejects_bad_requests);
  RUN_TEST(test_modbus_read_registers_reply);
  RUN_TEST(test_modbus_signed_and_float_values);
  RUN_TEST(test_modbus_read_coils_reply);
  RUN_TEST(test_modbus_write_echo_and_mismatch);
  RUN_TEST(test_modbus_exception_crc_and_bad_replies);
  RUN_TEST(test_modbus_skips_leading_glitch_bytes);
  RUN_TEST(test_modbus_timeout_and_wraparound);
  RUN_TEST(test_modbus_broadcast_write_completes_on_send);
  return UNITY_END();
}
