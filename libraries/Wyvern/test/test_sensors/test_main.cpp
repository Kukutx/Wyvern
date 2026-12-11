// I2C 传感器驱动（SHT4x、SHT3x、AHT20、BH1750、INA219）和气象换算。驱动是模板，这里接模拟的 Wire 和
// 按数据手册写的模拟设备：核对命令字节、等待时间、CRC 校验、换算结果，以及失败重试和掉线后重新初始化。
// 换算的参考值来自数据手册（Sensirion CRC 示例 0xBEEF → 0x92，INA219 配置默认值 0x399F、满量程寄存器值）
// 和另写的双精度参考实现；体感温度对照美国国家气象局的酷热指数表。
#include <math.h>
#include <string.h>
#include <unity.h>

#include <Wire.h>
#include <wyvern_bh1750.h>
#include <wyvern_crc.h>
#include <wyvern_humidity.h>
#include <wyvern_i2c.h>
#include <wyvern_ina219.h>
#include <wyvern_weather.h>

using namespace wyvern;

void setUp() {}
void tearDown() {}

namespace {

// 记下每次写入的字节，读的时候回预先放好的数据
struct ScriptedDevice : MockI2cDevice {
  uint8_t writes[16][4] = {};
  size_t writeLen[16] = {};
  int writeCount = 0;
  bool nackWrites = false;
  uint8_t reply[8] = {};
  size_t replyLen = 0;
  int readCount = 0;

  bool onWrite(const uint8_t* data, size_t len) override {
    if (nackWrites) return false;
    if (writeCount < 16) {
      memcpy(writes[writeCount], data, len < 4 ? len : 4);
      writeLen[writeCount] = len;
    }
    writeCount++;
    return true;
  }
  size_t onRead(uint8_t* out, size_t len) override {
    readCount++;
    size_t n = len < replyLen ? len : replyLen;
    memcpy(out, reply, n);
    return n;
  }
  void expectWrite(int i, const uint8_t* bytes, size_t len) {
    TEST_ASSERT_TRUE_MESSAGE(i < writeCount, "命令没发出去");
    TEST_ASSERT_EQUAL_UINT32(len, writeLen[i]);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(bytes, writes[i], len);
  }
};

void sensirionReply(ScriptedDevice& d, uint16_t first, uint16_t second) {
  d.reply[0] = static_cast<uint8_t>(first >> 8);
  d.reply[1] = static_cast<uint8_t>(first);
  d.reply[2] = crc8Sensirion(d.reply, 2);
  d.reply[3] = static_cast<uint8_t>(second >> 8);
  d.reply[4] = static_cast<uint8_t>(second);
  d.reply[5] = crc8Sensirion(d.reply + 3, 2);
  d.replyLen = 6;
}

void aht20Reply(ScriptedDevice& d, uint8_t status, uint32_t rawH, uint32_t rawT) {
  d.reply[0] = status;
  d.reply[1] = static_cast<uint8_t>(rawH >> 12);
  d.reply[2] = static_cast<uint8_t>(rawH >> 4);
  d.reply[3] = static_cast<uint8_t>(((rawH & 0x0F) << 4) | (rawT >> 16));
  d.reply[4] = static_cast<uint8_t>(rawT >> 8);
  d.reply[5] = static_cast<uint8_t>(rawT);
  d.reply[6] = crc8Sensirion(d.reply, 6);
  d.replyLen = 7;
}

// INA219：按寄存器指针读写
struct FakeIna219 : MockI2cDevice {
  uint16_t regs[6] = {0x399F, 0, 0, 0, 0, 0};
  uint8_t pointer = 0;
  bool ignoreConfig = false;  // 模拟地址上是别的芯片：写配置不生效

  bool onWrite(const uint8_t* data, size_t len) override {
    if (len == 0 || data[0] > 5) return false;
    pointer = data[0];
    if (len == 3 && !ignoreConfig) regs[pointer] = static_cast<uint16_t>((data[1] << 8) | data[2]);
    return true;
  }
  size_t onRead(uint8_t* out, size_t len) override {
    if (len != 2) return 0;
    out[0] = static_cast<uint8_t>(regs[pointer] >> 8);
    out[1] = static_cast<uint8_t>(regs[pointer]);
    return 2;
  }
};

struct Bus {
  TwoWire wire;
  explicit Bus(uint8_t address, MockI2cDevice* dev) { wire.devices[address] = dev; }
};

}  // namespace

void test_i2c_helpers() {
  ScriptedDevice dev;
  Bus bus(0x50, &dev);
  const uint8_t data[2] = {0x12, 0x34};
  TEST_ASSERT_TRUE(i2cWrite(bus.wire, 0x50, data, 2));
  dev.expectWrite(0, data, 2);
  TEST_ASSERT_FALSE(i2cWrite(bus.wire, 0x51, data, 2));  // 没有设备的地址
  TEST_ASSERT_TRUE(i2cProbe(bus.wire, 0x50));
  TEST_ASSERT_FALSE(i2cProbe(bus.wire, 0x51));

  dev.reply[0] = 0xAB;
  dev.reply[1] = 0xCD;
  dev.replyLen = 2;
  uint8_t buf[4] = {};
  TEST_ASSERT_TRUE(i2cRead(bus.wire, 0x50, buf, 2));
  TEST_ASSERT_EQUAL_HEX8(0xAB, buf[0]);
  TEST_ASSERT_FALSE(i2cRead(bus.wire, 0x50, buf, 3));  // 设备只给了 2 个字节
  TEST_ASSERT_EQUAL(0, bus.wire.available());          // 读失败也不留残余字节

  uint16_t v = 0;
  TEST_ASSERT_TRUE(i2cReadReg16(bus.wire, 0x50, 0x02, v));
  TEST_ASSERT_EQUAL_HEX16(0xABCD, v);
  TEST_ASSERT_TRUE(i2cWriteReg16(bus.wire, 0x50, 0x05, 0x1234));
  const uint8_t reg[3] = {0x05, 0x12, 0x34};
  dev.expectWrite(dev.writeCount - 1, reg, 3);

  bus.wire.present[0x20] = true;
  uint8_t found[4];
  TEST_ASSERT_EQUAL_UINT8(2, i2cScan(bus.wire, found, 4));
  TEST_ASSERT_EQUAL_HEX8(0x20, found[0]);
  TEST_ASSERT_EQUAL_HEX8(0x50, found[1]);
}

void test_sensirion_crc_and_conversion() {
  const uint8_t example[2] = {0xBE, 0xEF};
  TEST_ASSERT_EQUAL_HEX8(0x92, crc8Sensirion(example, 2));  // 数据手册的例子

  uint8_t b[6] = {0x66, 0x66, 0, 0x80, 0x00, 0};
  b[2] = crc8Sensirion(b, 2);
  b[5] = crc8Sensirion(b + 3, 2);
  uint16_t t = 0, h = 0;
  TEST_ASSERT_TRUE(sensirionWords(b, t, h));
  TEST_ASSERT_EQUAL_HEX16(0x6666, t);
  TEST_ASSERT_EQUAL_HEX16(0x8000, h);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 25.0f, sensirionCelsius(t));
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 56.5f, sht4xHumidity(h));
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 50.0f, sht3xHumidity(h));
  TEST_ASSERT_FLOAT_WITHIN(0.001f, -45.0f, sensirionCelsius(0));
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 130.0f, sensirionCelsius(0xFFFF));
  TEST_ASSERT_EQUAL_FLOAT(0.0f, sht4xHumidity(0));         // -6 截到 0
  TEST_ASSERT_EQUAL_FLOAT(100.0f, sht4xHumidity(0xFFFF));  // 119 截到 100

  b[4] ^= 0x01;  // 湿度那一组坏了一位
  TEST_ASSERT_FALSE(sensirionWords(b, t, h));
}

void test_aht20_decode() {
  ScriptedDevice d;
  aht20Reply(d, 0x1C, 0x80000, 0x60000);
  float t = 0, h = 0;
  TEST_ASSERT_TRUE(aht20Decode(d.reply, t, h));
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 25.0f, t);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 50.0f, h);
  aht20Reply(d, 0x1C, 0xFFFFF, 0);
  TEST_ASSERT_TRUE(aht20Decode(d.reply, t, h));
  TEST_ASSERT_FLOAT_WITHIN(0.001f, -50.0f, t);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 100.0f, h);
  d.reply[3] ^= 0x10;
  TEST_ASSERT_FALSE(aht20Decode(d.reply, t, h));
}

void test_sht4x_measures_on_schedule() {
  ScriptedDevice dev;
  Bus bus(0x44, &dev);
  Sht4x sht;
  TEST_ASSERT_TRUE(isnan(sht.celsius()));
  TEST_ASSERT_TRUE(sht.begin(bus.wire, 100));
  const uint8_t reset[1] = {0x94};
  dev.expectWrite(0, reset, 1);

  TEST_ASSERT_FALSE(sht.update(bus.wire, 101));  // 复位后等 2 ms
  TEST_ASSERT_EQUAL(1, dev.writeCount);
  TEST_ASSERT_FALSE(sht.update(bus.wire, 102));
  const uint8_t measure[1] = {0xFD};
  dev.expectWrite(1, measure, 1);

  sensirionReply(dev, 0x6666, 0x8000);
  TEST_ASSERT_FALSE(sht.update(bus.wire, 111));  // 高精度最长 8.3 ms，按 10 ms 等
  TEST_ASSERT_EQUAL(0, dev.readCount);
  TEST_ASSERT_TRUE(sht.update(bus.wire, 112));
  TEST_ASSERT_TRUE(sht.ok());
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 25.0f, sht.celsius());
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 56.5f, sht.humidity());

  // 周期从发命令的时刻（102）算起
  TEST_ASSERT_FALSE(sht.update(bus.wire, 1101));
  TEST_ASSERT_EQUAL(2, dev.writeCount);
  TEST_ASSERT_FALSE(sht.update(bus.wire, 1102));
  TEST_ASSERT_EQUAL(3, dev.writeCount);

  Sht4x low(0x44, HumidityPrecision::Low);
  ScriptedDevice dev2;
  Bus bus2(0x44, &dev2);
  low.begin(bus2.wire, 0);
  low.update(bus2.wire, 2);
  const uint8_t lowCmd[1] = {0xE0};
  dev2.expectWrite(1, lowCmd, 1);
}

void test_sensor_retries_and_reinitializes() {
  ScriptedDevice dev;
  TwoWire wire;  // 先不挂设备
  Sht4x sht(0x44, HumidityPrecision::High, 1000);
  TEST_ASSERT_FALSE(sht.begin(wire, 0));
  TEST_ASSERT_FALSE(sht.ok());
  TEST_ASSERT_EQUAL_UINT32(1, sht.errors());
  TEST_ASSERT_FALSE(sht.update(wire, 999));  // 一个周期内不重试
  TEST_ASSERT_EQUAL(1, wire.transmissions);

  wire.devices[0x44] = &dev;  // 接上了
  sensirionReply(dev, 0x6666, 0x8000);
  sht.update(wire, 1000);  // 初始化
  sht.update(wire, 1002);  // 发命令
  TEST_ASSERT_TRUE(sht.update(wire, 1012));
  TEST_ASSERT_TRUE(sht.ok());
  TEST_ASSERT_EQUAL_UINT8(0, sht.consecutiveErrors());

  // 连续 3 次 CRC 错：第 3 次后 ok() 变 false，再下一次先重新复位
  dev.reply[1] ^= 0xFF;
  uint32_t t = 2002;
  for (int i = 0; i < 3; i++) {
    TEST_ASSERT_TRUE(sht.ok());
    sht.update(wire, t);       // 发命令
    sht.update(wire, t + 10);  // 读，校验失败
    t += 10 + 1000;
  }
  TEST_ASSERT_FALSE(sht.ok());
  TEST_ASSERT_EQUAL_UINT8(3, sht.consecutiveErrors());
  TEST_ASSERT_EQUAL_UINT32(4, sht.errors());
  int before = dev.writeCount;
  sht.update(wire, t);
  const uint8_t reset[1] = {0x94};
  dev.expectWrite(before, reset, 1);

  sensirionReply(dev, 0x6666, 0x8000);  // 恢复正常
  sht.update(wire, t + 2);
  TEST_ASSERT_TRUE(sht.update(wire, t + 12));
  TEST_ASSERT_TRUE(sht.ok());
}

void test_sht3x_commands() {
  ScriptedDevice dev;
  Bus bus(0x45, &dev);
  Sht3x sht(0x45, HumidityPrecision::Medium);
  TEST_ASSERT_TRUE(sht.begin(bus.wire, 0));
  const uint8_t reset[2] = {0x30, 0xA2};
  dev.expectWrite(0, reset, 2);
  sht.update(bus.wire, 2);
  const uint8_t measure[2] = {0x24, 0x0B};
  dev.expectWrite(1, measure, 2);
  sensirionReply(dev, 0x6666, 0x8000);
  TEST_ASSERT_FALSE(sht.update(bus.wire, 8));  // 中档按 7 ms 等
  TEST_ASSERT_TRUE(sht.update(bus.wire, 9));
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 50.0f, sht.humidity());

  // 数据没准备好时 SHT3x 不应答读：算一次失败，过一个周期再测
  dev.replyLen = 0;
  sht.update(bus.wire, 1002);
  TEST_ASSERT_FALSE(sht.update(bus.wire, 1009));
  TEST_ASSERT_EQUAL_UINT32(1, sht.errors());
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 50.0f, sht.humidity());  // 保持上一次的读数
}

void test_aht20_calibrates_and_waits_while_busy() {
  ScriptedDevice dev;
  Bus bus(0x38, &dev);
  Aht20 aht;
  dev.reply[0] = 0x10;  // 校准位没置位
  dev.replyLen = 1;
  TEST_ASSERT_TRUE(aht.begin(bus.wire, 0));
  const uint8_t calibrate[3] = {0xBE, 0x08, 0x00};
  dev.expectWrite(0, calibrate, 3);
  TEST_ASSERT_FALSE(aht.update(bus.wire, 9));  // 初始化后等 10 ms
  TEST_ASSERT_EQUAL(1, dev.writeCount);
  aht.update(bus.wire, 10);
  const uint8_t trigger[3] = {0xAC, 0x33, 0x00};
  dev.expectWrite(1, trigger, 3);

  aht20Reply(dev, 0x98, 0x80000, 0x60000);  // 忙
  TEST_ASSERT_FALSE(aht.update(bus.wire, 89));
  TEST_ASSERT_FALSE(aht.update(bus.wire, 90));  // 80 ms 后读，还在忙
  TEST_ASSERT_FALSE(aht.update(bus.wire, 94));  // 隔 5 ms 才再读
  TEST_ASSERT_FALSE(aht.update(bus.wire, 95));
  TEST_ASSERT_EQUAL(2, dev.readCount - 1);  // 减去初始化时读的状态字
  aht20Reply(dev, 0x18, 0x80000, 0x60000);
  TEST_ASSERT_TRUE(aht.update(bus.wire, 100));
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 25.0f, aht.celsius());
  TEST_ASSERT_EQUAL_UINT32(0, aht.errors());

  // 已校准时不再发初始化命令
  ScriptedDevice ready;
  Bus bus2(0x38, &ready);
  Aht20 aht2;
  ready.reply[0] = 0x18;
  ready.replyLen = 1;
  TEST_ASSERT_TRUE(aht2.begin(bus2.wire, 0));
  TEST_ASSERT_EQUAL(0, ready.writeCount);

  // 一直忙：重读 10 次后算失败
  aht20Reply(dev, 0x98, 0x80000, 0x60000);
  uint32_t t = 10 + 1000;  // 周期从上一次发命令（10）算起
  aht.update(bus.wire, t);
  t += 80;
  for (int i = 0; i <= 10; i++) {
    TEST_ASSERT_FALSE(aht.update(bus.wire, t));
    t += 5;
  }
  TEST_ASSERT_EQUAL_UINT32(1, aht.errors());
}

void test_bh1750() {
  ScriptedDevice dev;
  Bus bus(0x23, &dev);
  Bh1750 light;
  TEST_ASSERT_TRUE(light.begin(bus.wire, 0));
  const uint8_t on[1] = {0x01}, mtHigh[1] = {0x42}, mtLow[1] = {0x65};  // 69 = 0b010'00101
  dev.expectWrite(0, on, 1);
  dev.expectWrite(1, mtHigh, 1);
  dev.expectWrite(2, mtLow, 1);
  light.update(bus.wire, 0);
  const uint8_t once[1] = {0x20};
  dev.expectWrite(3, on, 1);
  dev.expectWrite(4, once, 1);
  dev.reply[0] = 0x01;
  dev.reply[1] = 0x00;
  dev.replyLen = 2;
  TEST_ASSERT_FALSE(light.update(bus.wire, 179));  // 最长 180 ms
  TEST_ASSERT_TRUE(light.update(bus.wire, 180));
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 213.33f, light.lux());  // 256 / 1.2

  TEST_ASSERT_FALSE(light.setMeasurementTime(30));
  TEST_ASSERT_TRUE(light.setMeasurementTime(254));
  int before = dev.writeCount;
  light.update(bus.wire, 181);  // 马上重新初始化，不等周期
  const uint8_t mt254High[1] = {0x47}, mt254Low[1] = {0x7E};
  dev.expectWrite(before + 1, mt254High, 1);
  dev.expectWrite(before + 2, mt254Low, 1);
  light.update(bus.wire, 181);
  TEST_ASSERT_FALSE(light.update(bus.wire, 181 + 662));  // 180 × 254 / 69 = 662.6，向上取整
  TEST_ASSERT_TRUE(light.update(bus.wire, 181 + 663));
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 57.95f, light.lux());  // 256 × 57.5 / 254

  TEST_ASSERT_FLOAT_WITHIN(0.01f, 500.0f, Bh1750::toLux(1200, 69, Bh1750::Resolution::High2));
  Bh1750 coarse(0x5C, Bh1750::Resolution::Low);
  ScriptedDevice dev2;
  Bus bus2(0x5C, &dev2);
  coarse.begin(bus2.wire, 0);
  coarse.update(bus2.wire, 0);
  const uint8_t lowMode[1] = {0x23};
  dev2.expectWrite(4, lowMode, 1);
  dev2.replyLen = 2;
  TEST_ASSERT_FALSE(coarse.update(bus2.wire, 23));
  TEST_ASSERT_TRUE(coarse.update(bus2.wire, 24));
}

void test_ina219() {
  FakeIna219 chip;
  Bus bus(0x40, &chip);
  Ina219 meter;                                          // 0.1 Ω，±320 mV，1 次采样
  TEST_ASSERT_EQUAL_HEX16(0x399F, meter.configValue());  // 与芯片上电默认值相同
  chip.regs[0] = 0;
  TEST_ASSERT_TRUE(meter.begin(bus.wire, 0));
  TEST_ASSERT_EQUAL_HEX16(0x399F, chip.regs[0]);

  chip.regs[1] = 0x03E8;                         // 1000 × 10 µV = 10 mV
  chip.regs[2] = (3000u << 3) | 0x02;            // 12 V，带转换完成位
  TEST_ASSERT_FALSE(meter.update(bus.wire, 2));  // 两路各约 0.53 ms，等 3 ms
  TEST_ASSERT_FALSE(meter.update(bus.wire, 3));  // 连续转换，这一步不用发命令
  TEST_ASSERT_TRUE(meter.update(bus.wire, 3));
  TEST_ASSERT_FLOAT_WITHIN(0.0001f, 12.0f, meter.busVolts());
  TEST_ASSERT_FLOAT_WITHIN(0.0001f, 10.0f, meter.shuntMillivolts());
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 100.0f, meter.milliamps());
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 1200.0f, meter.milliwatts());
  TEST_ASSERT_FALSE(meter.saturated());

  chip.regs[1] = 0xFC18;  // -1000：电流反向
  meter.update(bus.wire, 103);
  TEST_ASSERT_TRUE(meter.update(bus.wire, 103));
  TEST_ASSERT_FLOAT_WITHIN(0.001f, -100.0f, meter.milliamps());

  chip.regs[1] = 0x7D00;  // +320 mV 满量程
  meter.update(bus.wire, 203);
  TEST_ASSERT_TRUE(meter.update(bus.wire, 203));
  TEST_ASSERT_TRUE(meter.saturated());
  chip.regs[1] = 0x8300;  // -320 mV
  meter.update(bus.wire, 303);
  TEST_ASSERT_TRUE(meter.update(bus.wire, 303));
  TEST_ASSERT_TRUE(meter.saturated());

  Ina219 fine(0x41, 0.01f, Ina219::Range::Shunt40mV, 128);
  TEST_ASSERT_EQUAL_HEX16(0x27FF, fine.configValue());  // 0x2000 | PG=00 | BADC=SADC=1111 | 111
  FakeIna219 chip2;
  Bus bus2(0x41, &chip2);
  TEST_ASSERT_TRUE(fine.begin(bus2.wire, 0));
  chip2.regs[1] = 4000;                            // 40 mV 满量程
  TEST_ASSERT_FALSE(fine.update(bus2.wire, 137));  // 128 次平均：两路约 136.2 ms，等 138 ms
  fine.update(bus2.wire, 138);
  TEST_ASSERT_TRUE(fine.update(bus2.wire, 138));
  TEST_ASSERT_TRUE(fine.saturated());
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 4000.0f, fine.milliamps());  // 40 mV / 0.01 Ω

  FakeIna219 other;  // 地址上是别的芯片：读回的配置对不上
  other.ignoreConfig = true;
  other.regs[0] = 0x1234;
  Bus bus3(0x40, &other);
  Ina219 wrong;
  TEST_ASSERT_FALSE(wrong.begin(bus3.wire, 0));
}

void test_weather() {
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 16.69f, dewPointC(25.0f, 60.0f));
  TEST_ASSERT_FLOAT_WITHIN(0.01f, -1.45f, dewPointC(0.0f, 90.0f));
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 25.0f, dewPointC(25.0f, 100.0f));
  TEST_ASSERT_TRUE(isnan(dewPointC(25.0f, 0.0f)));
  TEST_ASSERT_TRUE(isnan(dewPointC(NAN, 50.0f)));

  TEST_ASSERT_FLOAT_WITHIN(0.02f, 13.78f, absoluteHumidity(25.0f, 60.0f));
  TEST_ASSERT_FLOAT_WITHIN(0.02f, 22.97f, absoluteHumidity(25.0f, 100.0f));
  TEST_ASSERT_TRUE(isnan(absoluteHumidity(25.0f, NAN)));

  // 酷热指数表：90 °F、70 % → 106 °F（41.1 °C）；85 °F、90 % → 约 102 °F
  TEST_ASSERT_FLOAT_WITHIN(0.05f, 41.07f, heatIndexC(32.2222f, 70.0f));
  TEST_ASSERT_FLOAT_WITHIN(0.05f, 38.77f, heatIndexC(29.4444f, 90.0f));  // 高湿修正
  TEST_ASSERT_FLOAT_WITHIN(0.05f, 34.51f, heatIndexC(37.7778f, 10.0f));  // 低湿修正
  TEST_ASSERT_FLOAT_WITHIN(0.05f, 19.36f, heatIndexC(20.0f, 50.0f));     // 不热时用简式
  TEST_ASSERT_TRUE(isnan(heatIndexC(NAN, 50.0f)));

  TEST_ASSERT_FLOAT_WITHIN(0.5f, 1000.0f, altitudeM(898.76f));
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, altitudeM(1013.25f));
  TEST_ASSERT_FLOAT_WITHIN(0.05f, 1013.25f, seaLevelHpa(898.76f, 1000.0f));
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 1000.0f, seaLevelHpa(1000.0f, 0.0f));
  TEST_ASSERT_TRUE(isnan(altitudeM(0.0f)));
  TEST_ASSERT_TRUE(isnan(seaLevelHpa(NAN, 100.0f)));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_i2c_helpers);
  RUN_TEST(test_sensirion_crc_and_conversion);
  RUN_TEST(test_aht20_decode);
  RUN_TEST(test_sht4x_measures_on_schedule);
  RUN_TEST(test_sensor_retries_and_reinitializes);
  RUN_TEST(test_sht3x_commands);
  RUN_TEST(test_aht20_calibrates_and_waits_while_busy);
  RUN_TEST(test_bh1750);
  RUN_TEST(test_ina219);
  RUN_TEST(test_weather);
  return UNITY_END();
}
