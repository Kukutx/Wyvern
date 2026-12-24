// I2C 传感器驱动（SHT4x、SHT3x、AHT20、BME280 / BMP280、BH1750、INA219、SCD4x、ADS1115）
// 和气象换算。驱动是模板，这里接模拟的 Wire 和按数据手册写的模拟设备：核对命令字节、等待时间、
// CRC 校验、换算结果，以及失败重试和掉线后重新初始化。
// 换算的参考值来自数据手册（Sensirion CRC 示例 0xBEEF → 0x92，INA219 配置默认值 0x399F、满量程寄存器值）
// 和另写的双精度参考实现；体感温度对照美国国家气象局的酷热指数表。BME280 的补偿用 BMP280 数据手册 3.12 的
// 计算示例（t_fine 128422、25.08 °C），并在本地和 Bosch 官方 BME280_SensorAPI 逐值对照过。SCD4x 的读数换算用
// 数据手册 read_measurement 的例子（0x6667 → 25 °C、0x5EB9 → 37 %RH）；模拟的 SCD4x 和 ADS1115 带时间，
// 命令间隔不够、在测量中发只能空闲时发的命令、转换没完就读，都记为违规。
#include <math.h>
#include <string.h>
#include <unity.h>

#include <Wire.h>
#include <wyvern_ads1115.h>
#include <wyvern_bh1750.h>
#include <wyvern_bme280.h>
#include <wyvern_crc.h>
#include <wyvern_humidity.h>
#include <wyvern_i2c.h>
#include <wyvern_ina219.h>
#include <wyvern_scd4x.h>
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

// BME280 / BMP280：256 个寄存器，写第一个字节设指针，读时指针自动递增
struct FakeBme280 : MockI2cDevice {
  uint8_t regs[256] = {};
  uint8_t pointer = 0;
  int dataReads = 0;

  explicit FakeBme280(uint8_t chipId) {
    regs[0xD0] = chipId;
    // BMP280 数据手册 3.12 的校准参数，湿度参数取自一颗实际的 BME280
    const uint16_t tp[12] = {27504, 26435, static_cast<uint16_t>(-1000), 36477, static_cast<uint16_t>(-10685), 3024,
                             2855,  140,   static_cast<uint16_t>(-7),    15500, static_cast<uint16_t>(-14600), 6000};
    for (int i = 0; i < 12; i++) {
      regs[0x88 + 2 * i] = static_cast<uint8_t>(tp[i]);
      regs[0x89 + 2 * i] = static_cast<uint8_t>(tp[i] >> 8);
    }
    regs[0xA1] = 75;          // h1
    regs[0xE1] = 362 & 0xFF;  // h2
    regs[0xE2] = 362 >> 8;
    regs[0xE3] = 0;                                                        // h3
    regs[0xE4] = 313 >> 4;                                                 // h4 = 313
    regs[0xE5] = static_cast<uint8_t>((313 & 0x0F) | ((50 & 0x0F) << 4));  // h5 = 50
    regs[0xE6] = 50 >> 4;
    regs[0xE7] = 30;  // h6
    setRaw(415148, 519888, 30000);
  }
  void setRaw(uint32_t p, uint32_t t, uint16_t h) {
    regs[0xF7] = static_cast<uint8_t>(p >> 12);
    regs[0xF8] = static_cast<uint8_t>(p >> 4);
    regs[0xF9] = static_cast<uint8_t>(p << 4);
    regs[0xFA] = static_cast<uint8_t>(t >> 12);
    regs[0xFB] = static_cast<uint8_t>(t >> 4);
    regs[0xFC] = static_cast<uint8_t>(t << 4);
    regs[0xFD] = static_cast<uint8_t>(h >> 8);
    regs[0xFE] = static_cast<uint8_t>(h);
  }
  bool onWrite(const uint8_t* data, size_t len) override {
    if (len == 0) return true;
    pointer = data[0];
    for (size_t i = 1; i < len; i++) regs[static_cast<uint8_t>(pointer + i - 1)] = data[i];
    return true;
  }
  size_t onRead(uint8_t* out, size_t len) override {
    if (pointer == 0xF7) dataReads++;
    for (size_t i = 0; i < len; i++) out[i] = regs[static_cast<uint8_t>(pointer + i)];
    return len;
  }
};

// SCD40 / SCD41：按数据手册的命令表和执行时间建模。时间由测试推进（now），传感器按自己的节拍出数据
struct FakeScd4x : MockI2cDevice {
  uint32_t now = 0;
  uint32_t interval = 5000;  // 周期测量的实际节拍，测时钟偏差时改
  bool scd41 = true;
  bool asleep = false;
  bool periodic = false;
  bool lowPower = false;
  bool hasData = false;
  uint32_t nextSample = 0;
  uint32_t busyUntil = 0;
  bool shotPending = false;
  uint32_t shotDoneAt = 0;
  uint16_t lastCmd = 0;
  uint16_t ppm = 500, rawT = 0x6667, rawH = 0x5EB9;
  uint16_t offsetRaw = 1498, altitude = 0, asc = 1, pressure = 1013;
  int violations = 0, samples = 0, dataReads = 0, stops = 0, starts = 0, shots = 0, pressureWrites = 0;

  void advance() {
    while (periodic && static_cast<int32_t>(now - nextSample) >= 0) {
      hasData = true;
      samples++;
      nextSample += lowPower ? interval * 6 : interval;
    }
    if (shotPending && static_cast<int32_t>(now - shotDoneAt) >= 0) {
      shotPending = false;
      hasData = true;
      samples++;
    }
  }
  bool idleOnly() {
    if (periodic) violations++;
    return !periodic;
  }
  bool onWrite(const uint8_t* d, size_t len) override {
    advance();
    if (len < 2) return false;
    const uint16_t cmd = static_cast<uint16_t>((d[0] << 8) | d[1]);
    if (asleep) {
      if (cmd == 0x36F6) asleep = false;
      return false;  // 睡眠时什么都不应答，唤醒命令本身也不应答
    }
    if (static_cast<int32_t>(now - busyUntil) < 0) {
      violations++;  // 上一条命令还没执行完
      return false;
    }
    uint16_t arg = 0;
    if (len == 5) {
      if (crc8Sensirion(d + 2, 2) != d[4]) return false;
      arg = static_cast<uint16_t>((d[2] << 8) | d[3]);
    } else if (len != 2) {
      return false;
    }
    lastCmd = cmd;
    busyUntil = now + 1;
    switch (cmd) {
      case 0x36F6:
        return false;  // 唤醒命令永远不应答
      case 0x3F86:
        periodic = lowPower = false;
        hasData = false;
        stops++;
        busyUntil = now + 500;
        return true;
      case 0x3646:
        busyUntil = now + 20;
        return idleOnly();
      case 0x3682:
        return idleOnly();
      case 0x241D:
        offsetRaw = arg;
        return idleOnly();
      case 0x2427:
        altitude = arg;
        return idleOnly();
      case 0x2416:
        asc = arg;
        return idleOnly();
      case 0xE000:
        pressure = arg;
        pressureWrites++;
        return true;
      case 0x21B1:
      case 0x21AC:
        if (!idleOnly()) return false;
        periodic = true;
        lowPower = cmd == 0x21AC;
        hasData = false;
        nextSample = now + (lowPower ? interval * 6 : interval);
        starts++;
        return true;
      case 0x219D:
        if (!scd41 || !idleOnly()) return false;
        shotPending = true;
        shotDoneAt = now + 5000;
        busyUntil = now + 5000;
        shots++;
        return true;
      case 0xE4B8:
      case 0xEC05:
        return true;
      default:
        return false;
    }
  }
  size_t onRead(uint8_t* out, size_t len) override {
    advance();
    const uint16_t cmd = lastCmd;
    lastCmd = 0;
    if (static_cast<int32_t>(now - busyUntil) < 0) {
      violations++;
      return 0;
    }
    uint16_t w[3] = {0, 0, 0};
    size_t n = 9;
    if (cmd == 0x3682) {
      w[0] = 0x1234;
      w[1] = 0x5678;
      w[2] = 0x9ABC;
    } else if (cmd == 0xE4B8) {
      w[0] = hasData ? 0x8006 : 0x8000;  // 只有低 11 位表示有没有数据
      n = 3;
    } else if (cmd == 0xEC05 && hasData) {
      w[0] = ppm;
      w[1] = rawT;
      w[2] = rawH;
      hasData = false;
      dataReads++;
    } else {
      return 0;  // 没有数据时读测量结果被 NACK
    }
    if (len != n) return 0;
    for (size_t i = 0; i < n / 3; i++) {
      out[3 * i] = static_cast<uint8_t>(w[i] >> 8);
      out[3 * i + 1] = static_cast<uint8_t>(w[i]);
      out[3 * i + 2] = crc8Sensirion(out + 3 * i, 2);
    }
    return n;
  }
};

// ADS1115：配置寄存器写最高位开始一次转换，转换期间读配置最高位为 0。输入电压按量程换算成读数
struct FakeAds1115 : MockI2cDevice {
  uint32_t now = 0;
  float slow = 1.0f;  // 振荡器偏慢的倍数
  float inputs[8] = {};
  uint16_t config = 0x8583;  // 上电默认值
  int16_t result = 0;
  uint8_t pointer = 0;
  bool converting = false;
  uint32_t doneAt = 0;
  bool ignoreConfig = false;
  int violations = 0, conversions = 0;

  void advance() {
    if (converting && static_cast<int32_t>(now - doneAt) >= 0) {
      converting = false;
      static const float kFs[8] = {6.144f, 4.096f, 2.048f, 1.024f, 0.512f, 0.256f, 0.256f, 0.256f};
      const float v = inputs[(config >> 12) & 7] / kFs[(config >> 9) & 7] * 32768.0f;
      result = static_cast<int16_t>(v > 32767.0f ? 32767 : v < -32768.0f ? -32768 : lroundf(v));
    }
  }
  bool onWrite(const uint8_t* d, size_t len) override {
    advance();
    if (len == 0 || d[0] > 3) return false;
    pointer = d[0];
    if (len == 3 && pointer == 1 && !ignoreConfig) {
      if (converting) violations++;  // 上一次还没转换完就开始下一次
      config = static_cast<uint16_t>(((d[1] << 8) | d[2]) & 0x7FFF);
      if (d[1] & 0x80) {
        static const uint16_t kSps[8] = {8, 16, 32, 64, 128, 250, 475, 860};
        converting = true;
        conversions++;
        doneAt = now + static_cast<uint32_t>(ceilf(1000.0f * slow / kSps[(config >> 5) & 7]));
      }
    }
    return len == 1 || len == 3;
  }
  size_t onRead(uint8_t* out, size_t len) override {
    advance();
    if (len != 2) return 0;
    uint16_t v = 0;
    if (pointer == 1) {
      v = static_cast<uint16_t>(config | (converting ? 0 : 0x8000));
    } else if (pointer == 0) {
      if (converting) violations++;  // 没转换完就读结果
      v = static_cast<uint16_t>(result);
    }
    out[0] = static_cast<uint8_t>(v >> 8);
    out[1] = static_cast<uint8_t>(v);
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
  uint32_t t = 10 + 1000;  // 周期从上一次发命令（10）算起，等忙的时间不往后推
  aht.update(bus.wire, t);
  t += 80;
  for (int i = 0; i <= 10; i++) {
    TEST_ASSERT_FALSE(aht.update(bus.wire, t));
    t += 5;
  }
  TEST_ASSERT_EQUAL_UINT32(1, aht.errors());
}

void test_bme280_compensation() {
  Bme280Calibration c = {27504, 26435,  -1000, 36477, -10685, 3024, 2855, 140, -7,
                         15500, -14600, 6000,  75,    362,    0,    313,  50,  30};
  int32_t centi = 0, fine = 0;
  uint32_t pq8 = 0;
  TEST_ASSERT_TRUE(bme280Temperature(c, 519888, centi, fine));
  TEST_ASSERT_EQUAL_INT32(128422, fine);  // 数据手册的示例
  TEST_ASSERT_EQUAL_INT32(2508, centi);
  TEST_ASSERT_TRUE(bme280Pressure(c, 415148, fine, pq8));
  TEST_ASSERT_EQUAL_UINT32(25767233, pq8);  // 100653.25 Pa（数据手册浮点版算出 100653.27）
  TEST_ASSERT_EQUAL_UINT32(56317, bme280Humidity(c, 30000, fine));  // 55.0 %，浮点版 55.0007
  TEST_ASSERT_EQUAL_UINT32(0, bme280Humidity(c, 0, fine));
  TEST_ASSERT_EQUAL_UINT32(102400, bme280Humidity(c, 65535, fine));  // 截到 100 %

  Bme280Calibration bad = c;
  bad.t2 = 32767;  // 坏的校准数据：算出的温度不可能
  bad.t1 = 0;
  TEST_ASSERT_FALSE(bme280Temperature(bad, 1048575, centi, fine));
  Bme280Calibration zero = c;
  zero.p1 = 0;  // 除数为 0
  TEST_ASSERT_TRUE(bme280Temperature(zero, 519888, centi, fine));
  TEST_ASSERT_FALSE(bme280Pressure(zero, 415148, fine, pq8));

  uint8_t h[7] = {0x6A, 0x01, 0x00, 0x13, 0x29, 0x03, 0x1E};
  Bme280Calibration parsed = {};
  parsed.parseHumidity(h);
  TEST_ASSERT_EQUAL_INT16(362, parsed.h2);
  TEST_ASSERT_EQUAL_INT16(313, parsed.h4);
  TEST_ASSERT_EQUAL_INT16(50, parsed.h5);
  TEST_ASSERT_EQUAL_INT8(30, parsed.h6);
  const uint8_t negative[7] = {0, 0, 0, 0xFF, 0x0F, 0xFF, 0x80};  // h4、h5 的高字节带符号
  parsed.parseHumidity(negative);
  TEST_ASSERT_EQUAL_INT16(-1, parsed.h4);
  TEST_ASSERT_EQUAL_INT16(-16, parsed.h5);
  TEST_ASSERT_EQUAL_INT8(-128, parsed.h6);
}

void test_bme280_driver() {
  FakeBme280 chip(0x60);
  Bus bus(0x76, &chip);
  Bme280 env;
  TEST_ASSERT_FALSE(env.hasHumidity());
  TEST_ASSERT_TRUE(env.begin(bus.wire, 0));
  TEST_ASSERT_TRUE(env.hasHumidity());
  TEST_ASSERT_EQUAL_UINT16(27504, env.calibration().t1);
  TEST_ASSERT_EQUAL_INT16(-14600, env.calibration().p8);
  TEST_ASSERT_EQUAL_HEX8(0x01, chip.regs[0xF2]);  // 湿度过采样 ×1
  TEST_ASSERT_EQUAL_HEX8(0x00, chip.regs[0xF5]);

  env.update(bus.wire, 0);
  TEST_ASSERT_EQUAL_HEX8(0x25, chip.regs[0xF4]);  // 温度、气压 ×1，强制模式
  TEST_ASSERT_FALSE(env.update(bus.wire, 9));     // 最长 9.3 ms
  TEST_ASSERT_EQUAL(0, chip.dataReads);
  chip.regs[0xF3] = 0x08;  // 还在测
  TEST_ASSERT_FALSE(env.update(bus.wire, 10));
  TEST_ASSERT_EQUAL(0, chip.dataReads);
  chip.regs[0xF3] = 0x00;
  TEST_ASSERT_TRUE(env.update(bus.wire, 15));
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 25.08f, env.celsius());
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 1006.5325f, env.hpa());
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 54.997f, env.humidity());

  // 传感器断电重启：湿度过采样回到“跳过”，读数是 0x8000。连续 3 次后重新初始化，重写配置
  chip.regs[0xF2] = 0;
  chip.setRaw(415148, 519888, 0x8000);
  uint32_t t = 1000;
  for (int i = 0; i < 3; i++) {
    env.update(bus.wire, t);
    env.update(bus.wire, t + 10);
    t += 10 + 1000;
  }
  TEST_ASSERT_FALSE(env.ok());
  env.update(bus.wire, t);
  TEST_ASSERT_EQUAL_HEX8(0x01, chip.regs[0xF2]);
  chip.setRaw(415148, 519888, 30000);
  env.update(bus.wire, t);
  TEST_ASSERT_TRUE(env.update(bus.wire, t + 10));
  TEST_ASSERT_TRUE(env.ok());

  Bme280 slow(0x77, 2000, Bme280::Oversampling::X16);
  FakeBme280 chip2(0x60);
  Bus bus2(0x77, &chip2);
  slow.begin(bus2.wire, 0);
  slow.update(bus2.wire, 0);
  TEST_ASSERT_EQUAL_HEX8(0xB5, chip2.regs[0xF4]);  // 101 101 01
  TEST_ASSERT_EQUAL_HEX8(0x05, chip2.regs[0xF2]);
  TEST_ASSERT_FALSE(slow.update(bus2.wire, 112));  // 112.8 ms
  TEST_ASSERT_TRUE(slow.update(bus2.wire, 113));
}

// 不测气压：气压过采样写 0，转换时间按两路算；芯片在气压寄存器给“跳过”标记也照常读。startNow 不等周期
void test_bme280_without_pressure_and_start_now() {
  FakeBme280 chip(0x60);
  Bus bus(0x76, &chip);
  Bme280 env(0x76, 60000);
  env.setPressureEnabled(false);
  TEST_ASSERT_TRUE(env.begin(bus.wire, 0));
  env.startNow();  // 初始化后的稳定时间里不提前
  env.update(bus.wire, 0);
  TEST_ASSERT_EQUAL_HEX8(0x21, chip.regs[0xF4]);  // 温度 ×1，气压跳过，强制模式
  chip.setRaw(0x80000, 519888, 30000);
  TEST_ASSERT_FALSE(env.update(bus.wire, 6));  // 最长 6.4 ms
  TEST_ASSERT_TRUE(env.update(bus.wire, 7));
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 25.08f, env.celsius());
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 54.997f, env.humidity());
  TEST_ASSERT_TRUE(isnan(env.hpa()));

  TEST_ASSERT_FALSE(env.update(bus.wire, 1000));  // 周期 60 秒，还没到
  TEST_ASSERT_EQUAL_HEX8(0x21, chip.regs[0xF4]);
  chip.regs[0xF4] = 0;
  env.setPressureEnabled(true);
  env.startNow();
  env.update(bus.wire, 1001);
  TEST_ASSERT_EQUAL_HEX8(0x25, chip.regs[0xF4]);
  env.startNow();  // 测量中不影响
  chip.setRaw(415148, 519888, 30000);
  TEST_ASSERT_FALSE(env.update(bus.wire, 1010));
  TEST_ASSERT_TRUE(env.update(bus.wire, 1011));
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 1006.5325f, env.hpa());
  TEST_ASSERT_FALSE(env.update(bus.wire, 1013));
}

void test_bmp280_and_wrong_chip() {
  FakeBme280 chip(0x58);
  Bus bus(0x76, &chip);
  Bme280 baro;
  TEST_ASSERT_TRUE(baro.begin(bus.wire, 0));
  TEST_ASSERT_FALSE(baro.hasHumidity());
  TEST_ASSERT_EQUAL_HEX8(0x00, chip.regs[0xF2]);  // BMP280 没有湿度寄存器，不写
  baro.update(bus.wire, 0);
  TEST_ASSERT_FALSE(baro.update(bus.wire, 6));  // 不测湿度：最长 6.4 ms
  TEST_ASSERT_TRUE(baro.update(bus.wire, 7));
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 25.08f, baro.celsius());
  TEST_ASSERT_TRUE(isnan(baro.humidity()));

  FakeBme280 other(0x55);  // 别的芯片
  Bus bus2(0x76, &other);
  Bme280 env;
  TEST_ASSERT_FALSE(env.begin(bus2.wire, 0));

  FakeBme280 loading(0x60);
  loading.regs[0xF3] = 0x01;  // 刚上电，还在载入校准数据
  Bus bus3(0x76, &loading);
  TEST_ASSERT_FALSE(env.begin(bus3.wire, 0));
  loading.regs[0xF3] = 0x00;
  env.update(bus3.wire, 999);
  TEST_ASSERT_FALSE(env.hasHumidity() && env.ok());
  env.update(bus3.wire, 1000);  // 一个周期后重试成功
  TEST_ASSERT_TRUE(env.hasHumidity());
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

  // 测量中改测量时间：这次照旧按 254 等够、换算，测完再重新初始化
  light.update(bus.wire, 1181);  // 发测量命令
  TEST_ASSERT_TRUE(light.setMeasurementTime(69));
  before = dev.writeCount;
  TEST_ASSERT_FALSE(light.update(bus.wire, 1181 + 662));
  TEST_ASSERT_EQUAL(before, dev.writeCount);  // 没有打断这次测量
  TEST_ASSERT_TRUE(light.update(bus.wire, 1181 + 663));
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 57.95f, light.lux());
  light.update(bus.wire, 1181 + 664);
  dev.expectWrite(before + 1, mtHigh, 1);
  dev.expectWrite(before + 2, mtLow, 1);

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

// 按 1 ms 步进推进时间，返回 update() 读到新数据的次数
template <class Sensor, class Fake>
int runFor(Sensor& sensor, Fake& dev, TwoWire& wire, uint32_t& t, uint32_t ms) {
  int got = 0;
  for (uint32_t end = t + ms; t != end; t++) {
    dev.now = t;
    if (sensor.update(wire, t)) got++;
  }
  return got;
}

void test_scd4x_decode() {
  // 数据手册 read_measurement 的例子：500 ppm、25 °C、37 %RH
  uint8_t b[9] = {0x01, 0xF4, 0, 0x66, 0x67, 0xA2, 0x5E, 0xB9, 0x3C};
  b[2] = crc8Sensirion(b, 2);
  uint16_t ppm = 0;
  float t = 0, h = 0;
  TEST_ASSERT_TRUE(scd4xDecode(b, ppm, t, h));
  TEST_ASSERT_EQUAL_UINT16(500, ppm);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 25.0f, t);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 37.0f, h);
  b[8] ^= 1;
  TEST_ASSERT_FALSE(scd4xDecode(b, ppm, t, h));
}

void test_scd4x_periodic_follows_sensor_clock() {
  const uint32_t intervals[3] = {5000, 4850, 5150};  // 传感器时钟偏差 ±3%
  for (uint32_t interval : intervals) {
    FakeScd4x dev;
    dev.interval = interval;
    Bus bus(0x62, &dev);
    Scd4x co2;
    uint32_t t = 0;
    dev.now = t;
    TEST_ASSERT_TRUE(co2.begin(bus.wire, t));
    TEST_ASSERT_EQUAL(1, dev.stops);
    const int got = runFor(co2, dev, bus.wire, t, 600000);  // 10 分钟
    TEST_ASSERT_EQUAL(0, dev.violations);
    TEST_ASSERT_EQUAL(1, dev.starts);
    TEST_ASSERT_EQUAL_UINT32(0, co2.errors());
    TEST_ASSERT_TRUE(co2.ok());
    TEST_ASSERT_EQUAL(dev.dataReads, got);
    TEST_ASSERT_TRUE(dev.samples - dev.dataReads <= 1);  // 一个都没漏（最后一个可能还没来得及读）
    TEST_ASSERT_EQUAL_UINT16(500, co2.ppm());
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 25.0f, co2.celsius());
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 37.0f, co2.humidity());
    TEST_ASSERT_TRUE(co2.serialNumber() == 0x123456789ABCULL);
  }
}

void test_scd4x_settings_and_pressure() {
  FakeScd4x dev;
  Bus bus(0x62, &dev);
  Scd4x co2;
  co2.setTemperatureOffset(2.5f);
  co2.setTemperatureOffset(NAN);  // 忽略
  co2.setAmbientPressure(950.4f);
  co2.setAmbientPressure(500.0f);  // 超出范围，忽略
  uint32_t t = 0;
  dev.now = t;
  co2.begin(bus.wire, t);
  TEST_ASSERT_EQUAL(1, runFor(co2, dev, bus.wire, t, 6000));
  TEST_ASSERT_EQUAL_UINT16(936, dev.offsetRaw);  // round(2.5 × 65535 / 175)
  TEST_ASSERT_EQUAL_UINT16(950, dev.pressure);   // 读完第一个数据后写入
  TEST_ASSERT_EQUAL(1, dev.pressureWrites);
  TEST_ASSERT_EQUAL_UINT16(0, dev.altitude);  // 没设过的不写
  TEST_ASSERT_EQUAL_UINT16(1, dev.asc);

  // 测量中改海拔和 ASC：先停止测量，空闲时写，再重新开始
  co2.setAltitude(5000);  // 夹到 3000
  co2.setAutoCalibration(false);
  runFor(co2, dev, bus.wire, t, 12000);
  TEST_ASSERT_EQUAL(0, dev.violations);
  TEST_ASSERT_EQUAL_UINT16(3000, dev.altitude);
  TEST_ASSERT_EQUAL_UINT16(0, dev.asc);
  TEST_ASSERT_EQUAL_UINT16(936, dev.offsetRaw);
  TEST_ASSERT_EQUAL(2, dev.starts);
  TEST_ASSERT_TRUE(dev.dataReads >= 2);
  TEST_ASSERT_EQUAL_UINT32(0, co2.errors());
}

void test_scd4x_low_power_and_single_shot() {
  FakeScd4x dev;
  Bus bus(0x62, &dev);
  Scd4x slow(Scd4x::Mode::LowPower);
  uint32_t t = 0;
  dev.now = t;
  slow.begin(bus.wire, t);
  const int got = runFor(slow, dev, bus.wire, t, 600000);
  TEST_ASSERT_EQUAL(0, dev.violations);
  TEST_ASSERT_EQUAL(19, got);  // 每 30 秒一个，第一个在开始测量 30 秒后
  TEST_ASSERT_EQUAL(dev.samples, got);
  TEST_ASSERT_EQUAL_UINT32(0, slow.errors());

  FakeScd4x dev41;
  Bus bus41(0x62, &dev41);
  Scd4x shot(Scd4x::Mode::SingleShot, 1000);  // 周期最短 5 秒
  TEST_ASSERT_EQUAL_UINT32(5000, shot.period());
  shot.setPeriod(100);
  TEST_ASSERT_EQUAL_UINT32(5000, shot.period());
  slow.setPeriod(1000);  // 比传感器的节拍短：按 28.5 秒
  TEST_ASSERT_EQUAL_UINT32(28500, slow.period());
  shot.setPeriod(60000);
  t = 0;
  dev41.now = t;
  shot.begin(bus41.wire, t);
  TEST_ASSERT_EQUAL(5, runFor(shot, dev41, bus41.wire, t, 300000));
  TEST_ASSERT_EQUAL(0, dev41.violations);
  TEST_ASSERT_EQUAL(0, dev41.starts);  // 单次测量不进周期模式
  TEST_ASSERT_EQUAL(5, dev41.shots);
  TEST_ASSERT_EQUAL_UINT32(0, shot.errors());

  // SCD40 不支持单次测量：发命令失败，记为错误
  FakeScd4x dev40;
  dev40.scd41 = false;
  Bus bus40(0x62, &dev40);
  Scd4x wrong(Scd4x::Mode::SingleShot, 5000);
  t = 0;
  dev40.now = t;
  wrong.begin(bus40.wire, t);
  TEST_ASSERT_EQUAL(0, runFor(wrong, dev40, bus40.wire, t, 30000));
  TEST_ASSERT_TRUE(wrong.errors() > 0);
  TEST_ASSERT_FALSE(wrong.ok());
}

void test_scd4x_wakes_and_recovers() {
  FakeScd4x dev;
  dev.asleep = true;  // 别的程序让 SCD41 睡了
  Bus bus(0x62, &dev);
  Scd4x co2;
  uint32_t t = 0;
  dev.now = t;
  TEST_ASSERT_FALSE(co2.begin(bus.wire, t));
  TEST_ASSERT_FALSE(dev.asleep);  // 发过唤醒命令
  TEST_ASSERT_TRUE(runFor(co2, dev, bus.wire, t, 15000) >= 1);
  TEST_ASSERT_EQUAL_UINT32(1, co2.errors());

  // 拔掉：连续失败 3 次后 ok() 变 false；插回（传感器重新上电，回到空闲）后重新初始化并恢复
  bus.wire.devices[0x62] = nullptr;
  runFor(co2, dev, bus.wire, t, 30000);
  TEST_ASSERT_FALSE(co2.ok());
  FakeScd4x fresh;
  fresh.ppm = 800;
  bus.wire.devices[0x62] = &fresh;
  int got = 0;
  for (uint32_t end = t + 20000; t != end; t++) {
    fresh.now = t;
    if (co2.update(bus.wire, t)) got++;
  }
  TEST_ASSERT_TRUE(got >= 1);
  TEST_ASSERT_TRUE(co2.ok());
  TEST_ASSERT_EQUAL_UINT16(800, co2.ppm());
  TEST_ASSERT_EQUAL(0, fresh.violations);
}

void test_ads1115() {
  FakeAds1115 dev;
  dev.inputs[4] = 1.0f;   // Ain0
  dev.inputs[5] = 3.3f;   // Ain1
  dev.inputs[3] = -0.5f;  // Ain2 - Ain3
  dev.inputs[7] = 5.0f;   // Ain3：超过 ±4.096 V 量程，读数饱和
  Bus bus(0x48, &dev);
  Ads1115 adc(0x48, Ads1115::Range::V4_096, Ads1115::Rate::Sps128, 100);
  TEST_ASSERT_EQUAL_HEX16(0xC383, adc.configValue(Ads1115::Input::Ain0));  // 和 Adafruit_ADS1X15 相同
  adc.useInput(Ads1115::Input::Ain1);
  adc.useInput(Ads1115::Input::Diff23);
  adc.useInput(Ads1115::Input::Ain3);
  uint32_t t = 0;
  dev.now = t;
  TEST_ASSERT_TRUE(adc.begin(bus.wire, t));
  TEST_ASSERT_EQUAL(0, dev.conversions);  // 初始化只写配置，不开始转换
  TEST_ASSERT_EQUAL(10, runFor(adc, dev, bus.wire, t, 1000));
  TEST_ASSERT_EQUAL(40, dev.conversions);  // 每个周期 4 路各一次
  TEST_ASSERT_EQUAL(0, dev.violations);
  TEST_ASSERT_EQUAL_INT16(8000, adc.raw(Ads1115::Input::Ain0));
  TEST_ASSERT_FLOAT_WITHIN(0.0002f, 1.0f, adc.volts(Ads1115::Input::Ain0));
  TEST_ASSERT_FLOAT_WITHIN(0.0002f, 3.3f, adc.volts(Ads1115::Input::Ain1));
  TEST_ASSERT_FLOAT_WITHIN(0.0002f, -0.5f, adc.volts(Ads1115::Input::Diff23));
  TEST_ASSERT_EQUAL_INT16(32767, adc.raw(Ads1115::Input::Ain3));
  TEST_ASSERT_EQUAL_INT16(0, adc.raw(Ads1115::Input::Ain2));  // 没选的输入
  TEST_ASSERT_EQUAL_UINT32(0, adc.errors());

  // 振荡器慢 30%：多等一轮再读，不算失败
  dev.slow = 1.3f;
  TEST_ASSERT_EQUAL(10, runFor(adc, dev, bus.wire, t, 1000));
  TEST_ASSERT_EQUAL(0, dev.violations);
  TEST_ASSERT_EQUAL_UINT32(0, adc.errors());

  // 改量程：这个周期照旧转换完（读数按原量程换算），之后重新初始化，按新量程转换和换算
  adc.setRange(Ads1115::Range::V2_048);
  TEST_ASSERT_FLOAT_WITHIN(0.0002f, 1.0f, adc.volts(Ads1115::Input::Ain0));
  runFor(adc, dev, bus.wire, t, 300);
  TEST_ASSERT_EQUAL_INT16(16000, adc.raw(Ads1115::Input::Ain0));
  TEST_ASSERT_FLOAT_WITHIN(0.0002f, 1.0f, adc.volts(Ads1115::Input::Ain0));
  TEST_ASSERT_EQUAL_UINT16(475, Ads1115::samplesPerSecond(Ads1115::Rate::Sps475));
  TEST_ASSERT_FLOAT_WITHIN(0.0001f, 0.256f * 32767.0f / 32768.0f, Ads1115::toVolts(32767, Ads1115::Range::V0_256));

  // 地址上是别的芯片：写配置读回来对不上
  FakeAds1115 other;
  other.ignoreConfig = true;
  Bus bus2(0x48, &other);
  Ads1115 adc2;
  TEST_ASSERT_FALSE(adc2.begin(bus2.wire, 0));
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
  RUN_TEST(test_bme280_compensation);
  RUN_TEST(test_bme280_driver);
  RUN_TEST(test_bme280_without_pressure_and_start_now);
  RUN_TEST(test_bmp280_and_wrong_chip);
  RUN_TEST(test_bh1750);
  RUN_TEST(test_ina219);
  RUN_TEST(test_weather);
  RUN_TEST(test_scd4x_decode);
  RUN_TEST(test_scd4x_periodic_follows_sensor_clock);
  RUN_TEST(test_scd4x_settings_and_pressure);
  RUN_TEST(test_scd4x_low_power_and_single_shot);
  RUN_TEST(test_scd4x_wakes_and_recovers);
  RUN_TEST(test_ads1115);
  return UNITY_END();
}
