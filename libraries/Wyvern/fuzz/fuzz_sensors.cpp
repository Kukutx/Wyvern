// I2C 传感器驱动的模糊测试（libFuzzer）：总线上每次传输应答与否、回几个字节、回什么，以及调用的时间间隔、
// 中途改周期、重新 begin()、改 BH1750 测量时间，都由模糊器决定。检查：
// - update() 返回 true 的那一轮一定读过数据，驱动给出的数值和这里另写的双精度参考解码一致、在物理范围内，
//   CRC 不对的数据（按另写的逐位 CRC 判断）永远不会被接受；BME280 的整数补偿和数据手册的浮点版公式对照
//   （校准参数取真实芯片附近的值；校准数据乱的时候只要求不溢出、结果有限）；
// - 发测量命令后要等够数据手册的转换时间才读，初始化后要等够稳定时间才发第一个命令；
// - 一次 update() 最多 4 次总线传输（BME280 初始化读校准数据那一步 10 次）；成功后 ok() 为
// true、连续失败数清零；累计失败数不减少；
// - 时间从任意起点开始、跨大步前进，覆盖 millis() 回绕。
//
// 运行：python tools/native_fuzz.py libraries/Wyvern -k sensors --time 60

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "wyvern_bh1750.h"
#include "wyvern_bme280.h"
#include "wyvern_humidity.h"
#include "wyvern_ina219.h"

#define CHECK(cond)                                                            \
  do {                                                                         \
    if (!(cond)) {                                                             \
      fprintf(stderr, "%s:%d: 不变量不成立：%s\n", __FILE__, __LINE__, #cond); \
      abort();                                                                 \
    }                                                                          \
  } while (0)

using namespace wyvern;

namespace {

class Input {
 public:
  Input(const uint8_t* data, size_t size) : data_(data), size_(size) {}
  bool empty() const { return size_ == 0; }
  uint8_t u8() {
    if (size_ == 0) return 0;
    size_--;
    return *data_++;
  }
  uint16_t u16() { return static_cast<uint16_t>((u8() << 8) | u8()); }
  uint32_t u32() { return (static_cast<uint32_t>(u16()) << 16) | u16(); }

 private:
  const uint8_t* data_;
  size_t size_;
};

// 参考 CRC-8（多项式 0x31、初值 0xFF），按定义逐位算
uint8_t refCrc(const uint8_t* b, size_t n) {
  unsigned crc = 0xFF;
  for (size_t i = 0; i < n; i++) {
    crc ^= b[i];
    for (int k = 0; k < 8; k++) crc = (crc & 0x80) ? ((crc << 1) ^ 0x31) & 0xFF : (crc << 1) & 0xFF;
  }
  return static_cast<uint8_t>(crc);
}

enum class Kind : uint8_t { Sht4x, Sht3x, Aht20, Bh1750, Ina219, Bme280 };

// 模拟总线：应答和回复都从模糊输入里取。“正确”的回复按设备协议生成（CRC 对、INA219 读回写入的配置），
// 其余情况回随机字节、少回或不应答
class FuzzBus {
 public:
  FuzzBus(Input& in, Kind kind) : in_(in), kind_(kind) {}

  uint32_t now = 0;
  int transfers = 0;
  // 最近一次数据读取
  uint8_t last[8] = {};
  size_t lastLen = 0;
  uint32_t lastReadAt = 0;
  // INA219 最近读到的两个寄存器
  uint16_t inaShunt = 0, inaBus = 0;
  bool inaShuntRead = false, inaBusRead = false;
  // 最近一次测量命令和初始化
  bool measuring = false;
  uint32_t measureAt = 0;
  uint8_t measureCmd = 0;
  uint32_t initAt = 0;
  bool initDone = false;
  bool firstSinceInit = false;
  uint32_t settleMs = 0;  // 初始化后到第一次测量命令（INA219 是第一次读数据）至少要等多久
  uint16_t inaConfig = 0x399F;
  bool calibRealistic = true;  // BME280 最近读到的校准数据是按真实芯片生成的
  int genTp[12] = {};          // 生成的校准参数，用来核对驱动的解析
  int genH[6] = {};            // h1～h6

  void beginTransmission(uint8_t) { txLen_ = 0; }
  size_t write(uint8_t b) {
    if (txLen_ < sizeof(tx_)) tx_[txLen_++] = b;
    return 1;
  }
  uint8_t endTransmission(bool = true) {
    transfers++;
    if (in_.u8() % 8 == 0) return 2;  // 不应答
    noteWrite();
    return 0;
  }
  uint8_t requestFrom(uint8_t, uint8_t len) {
    transfers++;
    rxLen_ = rxPos_ = 0;
    if (len > sizeof(rx_)) abort();
    const uint8_t mode = in_.u8() % 8;
    if (mode == 0) return 0;  // 不应答
    if (mode == 1) {          // 少回
      rxLen_ = in_.u8() % len;
    } else if (mode == 2) {  // 随机字节
      rxLen_ = len;
      for (uint8_t i = 0; i < len; i++) rx_[i] = in_.u8();
      if (kind_ == Kind::Bme280 && (pointer_ == 0x88 || pointer_ == 0xE1)) calibRealistic = false;
    } else {  // 按协议回正确的数据（数值随机）
      rxLen_ = len;
      correctReply(len);
    }
    noteRead(len);
    return static_cast<uint8_t>(rxLen_);
  }
  int available() { return static_cast<int>(rxLen_ - rxPos_); }
  int read() { return rxPos_ < rxLen_ ? rx_[rxPos_++] : -1; }

 private:
  void noteWrite() {
    if (txLen_ == 0) return;
    const uint8_t c = tx_[0];
    switch (kind_) {
      case Kind::Sht4x:
        if (c == 0x94) markInit();
        if (c == 0xFD || c == 0xF6 || c == 0xE0) markMeasure(c);
        break;
      case Kind::Sht3x:
        if (txLen_ == 2 && c == 0x30 && tx_[1] == 0xA2) markInit();
        if (txLen_ == 2 && c == 0x24) markMeasure(tx_[1]);
        break;
      case Kind::Aht20:
        if (txLen_ == 3 && c == 0xBE) markInit();
        if (txLen_ == 3 && c == 0xAC) markMeasure(c);
        break;
      case Kind::Bh1750:
        if ((c & 0xE0) == 0x60) markInit();  // 测量时间低 5 位是初始化的最后一条
        if (c == 0x20 || c == 0x21 || c == 0x23) markMeasure(c);
        break;
      case Kind::Bme280:
        pointer_ = c;
        if (txLen_ == 2 && c == 0xF5) markInit();  // 初始化的最后一步
        if (txLen_ == 2 && c == 0xF4) markMeasure(tx_[1]);
        break;
      case Kind::Ina219:
        pointer_ = c;
        if (txLen_ == 3 && c == 0x00) {
          inaConfig = static_cast<uint16_t>((tx_[1] << 8) | tx_[2]);
          markInit();
        }
        break;
    }
  }

  void markInit() {
    initAt = now;
    initDone = true;
    firstSinceInit = true;
    measuring = false;
  }
  void checkSettled() {
    if (!firstSinceInit) return;
    CHECK(now - initAt >= settleMs);
    firstSinceInit = false;
  }
  void markMeasure(uint8_t cmd) {
    checkSettled();
    measuring = true;
    measureAt = now;
    measureCmd = cmd;
  }

  void correctReply(uint8_t len) {
    for (uint8_t i = 0; i < len; i++) rx_[i] = in_.u8();
    if (kind_ == Kind::Sht4x || kind_ == Kind::Sht3x) {
      if (len == 6) {
        rx_[2] = refCrc(rx_, 2);
        rx_[5] = refCrc(rx_ + 3, 2);
      }
    } else if (kind_ == Kind::Aht20) {
      if (len == 7) rx_[6] = refCrc(rx_, 6);
    } else if (kind_ == Kind::Bme280) {
      bmeReply(len);
    } else if (kind_ == Kind::Ina219 && pointer_ == 0x00 && len == 2) {
      rx_[0] = static_cast<uint8_t>(inaConfig >> 8);
      rx_[1] = static_cast<uint8_t>(inaConfig);
    }
  }

  // BME280 的寄存器：芯片 ID、状态、校准数据（真实芯片附近的值）、测量数据（任意）
  void bmeReply(uint8_t len) {
    static const int kTp[12] = {27504, 26435, -1000, 36477, -10685, 3024, 2855, 140, -7, 15500, -14600, 6000};
    if (pointer_ == 0xD0 && len == 1) {
      rx_[0] = (in_.u8() & 1) ? 0x60 : 0x58;
    } else if (pointer_ == 0xF3 && len == 1) {
      const uint8_t r = in_.u8();
      rx_[0] = r < 200 ? 0x00 : static_cast<uint8_t>(r & 0x09);
    } else if (pointer_ == 0x88 && len == 26) {
      for (int i = 0; i < 12; i++) {
        const int v = kTp[i] + kTp[i] * static_cast<int8_t>(in_.u8()) / 2560;  // ±5 %
        genTp[i] = v;
        rx_[2 * i] = static_cast<uint8_t>(v);
        rx_[2 * i + 1] = static_cast<uint8_t>(v >> 8);
      }
      rx_[24] = 0;
      rx_[25] = static_cast<uint8_t>(75 + static_cast<int8_t>(in_.u8()) / 8);
      genH[0] = rx_[25];
      calibRealistic = true;
    } else if (pointer_ == 0xE1 && len == 7) {
      const int h2 = 362 + static_cast<int8_t>(in_.u8()) / 2, h4 = 313 + static_cast<int8_t>(in_.u8()) / 2;
      const int h5 = 50 + static_cast<int8_t>(in_.u8()) / 8;
      rx_[0] = static_cast<uint8_t>(h2);
      rx_[1] = static_cast<uint8_t>(h2 >> 8);
      rx_[2] = static_cast<uint8_t>(in_.u8() % 4);
      rx_[3] = static_cast<uint8_t>(h4 >> 4);
      rx_[4] = static_cast<uint8_t>((h4 & 0x0F) | ((h5 & 0x0F) << 4));
      rx_[5] = static_cast<uint8_t>(h5 >> 4);
      rx_[6] = static_cast<uint8_t>(30 + static_cast<int8_t>(in_.u8()) / 16);
      genH[1] = h2;
      genH[2] = rx_[2];
      genH[3] = h4;
      genH[4] = h5;
      genH[5] = static_cast<int8_t>(rx_[6]);
    }
  }

  void noteRead(uint8_t len) {
    if (kind_ == Kind::Ina219) {
      if (pointer_ == 0x01) checkSettled();
      if (rxLen_ == 2 && (pointer_ == 0x01 || pointer_ == 0x02)) {
        const uint16_t v = static_cast<uint16_t>((rx_[0] << 8) | rx_[1]);
        if (pointer_ == 0x01) {
          inaShunt = v;
          inaShuntRead = true;
        } else {
          inaBus = v;
          inaBusRead = true;
        }
      }
      return;
    }
    size_t dataLen = kind_ == Kind::Aht20 ? 7 : (kind_ == Kind::Bh1750 ? 2 : 6);
    if (kind_ == Kind::Bme280) {
      if (pointer_ != 0xF7) return;
      dataLen = len;
    }
    if (len != dataLen) return;  // AHT20 初始化时读的 1 字节状态
    memcpy(last, rx_, rxLen_);
    lastLen = rxLen_;
    lastReadAt = now;
  }

  Input& in_;
  Kind kind_;
  uint8_t tx_[8] = {};
  size_t txLen_ = 0;
  uint8_t rx_[32] = {};
  size_t rxLen_ = 0;
  size_t rxPos_ = 0;
  uint8_t pointer_ = 0;
};

bool near(float got, double want, double tol) { return fabs(static_cast<double>(got) - want) <= tol; }

// 各驱动：转换时间、稳定时间、成功时的数值核对
struct Sht4xCase {
  Sht4x dev;
  HumidityPrecision p;
  Sht4xCase(HumidityPrecision prec, uint32_t period) : dev(0x44, prec, period), p(prec) {}
  uint32_t conversion(const FuzzBus&) const {
    return p == HumidityPrecision::High ? 9 : (p == HumidityPrecision::Medium ? 5 : 2);  // 数据手册最长值
  }
  uint32_t settle() const { return 1; }
  static bool needsCommand() { return true; }
  static int maxTransfers() { return 4; }
  void checkReading(const FuzzBus& bus) {
    CHECK(bus.lastLen == 6);
    CHECK(refCrc(bus.last, 2) == bus.last[2] && refCrc(bus.last + 3, 2) == bus.last[5]);
    const double t = -45.0 + 175.0 * ((bus.last[0] << 8) | bus.last[1]) / 65535.0;
    double h = -6.0 + 125.0 * ((bus.last[3] << 8) | bus.last[4]) / 65535.0;
    h = h < 0 ? 0 : (h > 100 ? 100 : h);
    CHECK(near(dev.celsius(), t, 0.01) && near(dev.humidity(), h, 0.01));
  }
};

struct Sht3xCase {
  Sht3x dev;
  HumidityPrecision p;
  Sht3xCase(HumidityPrecision prec, uint32_t period) : dev(0x44, prec, period), p(prec) {}
  uint32_t conversion(const FuzzBus&) const {
    return p == HumidityPrecision::High ? 16 : (p == HumidityPrecision::Medium ? 7 : 5);
  }
  uint32_t settle() const { return 2; }
  static bool needsCommand() { return true; }
  static int maxTransfers() { return 4; }
  void checkReading(const FuzzBus& bus) {
    CHECK(bus.lastLen == 6);
    CHECK(refCrc(bus.last, 2) == bus.last[2] && refCrc(bus.last + 3, 2) == bus.last[5]);
    const double t = -45.0 + 175.0 * ((bus.last[0] << 8) | bus.last[1]) / 65535.0;
    const double h = 100.0 * ((bus.last[3] << 8) | bus.last[4]) / 65535.0;
    CHECK(near(dev.celsius(), t, 0.01) && near(dev.humidity(), h, 0.01));
  }
};

struct Aht20Case {
  Aht20 dev;
  Aht20Case(HumidityPrecision, uint32_t period) : dev(0x38, period) {}
  uint32_t conversion(const FuzzBus&) const { return 80; }
  uint32_t settle() const { return 10; }
  static bool needsCommand() { return true; }
  static int maxTransfers() { return 4; }
  void checkReading(const FuzzBus& bus) {
    CHECK(bus.lastLen == 7 && (bus.last[0] & 0x80) == 0);
    CHECK(refCrc(bus.last, 6) == bus.last[6]);
    const uint32_t rh = (static_cast<uint32_t>(bus.last[1]) << 12) | (bus.last[2] << 4) | (bus.last[3] >> 4);
    const uint32_t rt = (static_cast<uint32_t>(bus.last[3] & 0x0F) << 16) | (bus.last[4] << 8) | bus.last[5];
    CHECK(near(dev.humidity(), rh * 100.0 / 1048576.0, 0.001));
    CHECK(near(dev.celsius(), rt * 200.0 / 1048576.0 - 50.0, 0.001));
    CHECK(dev.humidity() >= 0.0f && dev.humidity() <= 100.0f);
  }
};

struct Bh1750Case {
  Bh1750 dev;
  Bh1750::Resolution r;
  Bh1750Case(HumidityPrecision prec, uint32_t period)
      : dev(0x23, static_cast<Bh1750::Resolution>(static_cast<uint8_t>(prec)), period),
        r(static_cast<Bh1750::Resolution>(static_cast<uint8_t>(prec))) {}
  uint32_t conversion(const FuzzBus&) const {
    const double base = r == Bh1750::Resolution::Low ? 24.0 : 180.0;
    return static_cast<uint32_t>(base * dev.measurementTime() / 69.0);  // 不小于这个值（向下取整）
  }
  uint32_t settle() const { return 0; }
  static bool needsCommand() { return true; }
  static int maxTransfers() { return 4; }
  void checkReading(const FuzzBus& bus) {
    CHECK(bus.lastLen == 2);
    const double raw = (bus.last[0] << 8) | bus.last[1];
    double lux = raw / 1.2 * 69.0 / dev.measurementTime();
    if (r == Bh1750::Resolution::High2) lux /= 2;
    CHECK(near(dev.lux(), lux, lux * 1e-5 + 1e-3));
    CHECK(dev.lux() >= 0.0f && dev.lux() < 130000.0f);
  }
};

struct Ina219Case {
  Ina219 dev;
  uint8_t samples;
  float ohms;
  Ina219::Range range;
  Ina219Case(Ina219::Range r, uint32_t period, uint8_t n, float shunt)
      : dev(0x40, shunt, r, n, period), samples(n), ohms(shunt), range(r) {}
  uint32_t conversion(const FuzzBus&) const { return 0; }
  uint32_t settle() const {
    unsigned n = 1;
    while (n * 2 <= samples && n < 128) n *= 2;
    return static_cast<uint32_t>(2 * 0.532 * n);  // 两路各转换一次（下限）
  }
  static bool needsCommand() { return false; }
  static int maxTransfers() { return 4; }
  void checkReading(const FuzzBus& bus) {
    CHECK(bus.inaShuntRead && bus.inaBusRead);
    const double mv = static_cast<int16_t>(bus.inaShunt) * 0.01;
    const double v = (bus.inaBus >> 3) * 0.004;
    CHECK(near(dev.shuntMillivolts(), mv, 1e-4) && near(dev.busVolts(), v, 1e-5));
    const double ma = mv / static_cast<double>(ohms);
    CHECK(near(dev.milliamps(), ma, fabs(ma) * 1e-5 + 1e-4));
    const int full = 4000 << static_cast<uint8_t>(range);
    const int s = static_cast<int16_t>(bus.inaShunt);
    CHECK(dev.saturated() == (s >= full || s <= -full));
    CHECK(dev.busVolts() >= 0.0f && dev.busVolts() < 32.8f);
  }
};

struct Bme280Case {
  Bme280 dev;
  unsigned os;  // 过采样倍数
  Bme280Case(HumidityPrecision prec, uint32_t period)
      : dev(0x76, period, static_cast<Bme280::Oversampling>(1 + static_cast<uint8_t>(prec) * 2)),
        os(1u << (static_cast<uint8_t>(prec) * 2)) {}
  // 数据手册的最长测量时间（向下取整作为下限）
  uint32_t conversion(const FuzzBus&) const {
    double ms = 1.25 + 2.3 * os + 2.3 * os + 0.575;
    if (dev.hasHumidity()) ms += 2.3 * os + 0.575;
    return static_cast<uint32_t>(ms);
  }
  uint32_t settle() const { return 0; }
  static bool needsCommand() { return true; }
  static int maxTransfers() { return 10; }
  void checkReading(const FuzzBus& bus) {
    const size_t len = dev.hasHumidity() ? 8 : 6;
    CHECK(bus.lastLen == len);
    const uint8_t* b = bus.last;
    const double adcP = (b[0] << 12) | (b[1] << 4) | (b[2] >> 4);
    const double adcT = (b[3] << 12) | (b[4] << 4) | (b[5] >> 4);
    CHECK(adcT != 0x80000 && adcP != 0x80000);
    CHECK(dev.celsius() > -205.0f && dev.celsius() < 205.0f && dev.hpa() >= 0.0f);
    if (!dev.hasHumidity()) CHECK(isnan(dev.humidity()));
    if (dev.hasHumidity()) CHECK(dev.humidity() >= 0.0f && dev.humidity() <= 100.0f);
    if (!bus.calibRealistic) return;
    // 校准参数的解析：和生成的值逐个对照（h4、h5 共用一个字节，最容易拆错）
    const Bme280Calibration& c = dev.calibration();
    const int tp[12] = {c.t1, c.t2, c.t3, c.p1, c.p2, c.p3, c.p4, c.p5, c.p6, c.p7, c.p8, c.p9};
    for (int i = 0; i < 12; i++) CHECK(static_cast<uint16_t>(tp[i]) == static_cast<uint16_t>(bus.genTp[i]));
    CHECK(c.h1 == bus.genH[0]);
    if (dev.hasHumidity()) {
      CHECK(c.h2 == bus.genH[1] && c.h3 == bus.genH[2] && c.h4 == bus.genH[3] && c.h5 == bus.genH[4]);
      CHECK(c.h6 == bus.genH[5]);
    }
    // 数据手册 8.1 的浮点版公式
    double v1 = (adcT / 16384.0 - c.t1 / 1024.0) * c.t2;
    double v2 = (adcT / 131072.0 - c.t1 / 8192.0) * (adcT / 131072.0 - c.t1 / 8192.0) * c.t3;
    const double tFine = v1 + v2;
    CHECK(near(dev.celsius(), tFine / 5120.0, 0.02));
    v1 = tFine / 2.0 - 64000.0;
    v2 = v1 * v1 * c.p6 / 32768.0;
    v2 = v2 + v1 * c.p5 * 2.0;
    v2 = v2 / 4.0 + c.p4 * 65536.0;
    v1 = (c.p3 * v1 * v1 / 524288.0 + c.p2 * v1) / 524288.0;
    v1 = (1.0 + v1 / 32768.0) * c.p1;
    double p = 1048576.0 - adcP;
    p = (p - v2 / 4096.0) * 6250.0 / v1;
    v1 = c.p9 * p * p / 2147483648.0;
    v2 = p * c.p8 / 32768.0;
    p = p + (v1 + v2 + c.p7) / 16.0;
    if (p > 1000.0 && p < 200000.0) CHECK(near(dev.hpa(), p / 100.0, 0.03));
    if (dev.hasHumidity()) {
      const double adcH = (b[6] << 8) | b[7];
      double h = tFine - 76800.0;
      h = (adcH - (c.h4 * 64.0 + c.h5 / 16384.0 * h)) *
          (c.h2 / 65536.0 * (1.0 + c.h6 / 67108864.0 * h * (1.0 + c.h3 / 67108864.0 * h)));
      h = h * (1.0 - c.h1 * h / 524288.0);
      h = h < 0 ? 0 : (h > 100 ? 100 : h);
      CHECK(near(dev.humidity(), h, 0.2));
    }
  }
};

void setMeasurementTime(Bh1750& dev, uint8_t mt) { dev.setMeasurementTime(mt); }
template <class T>
void setMeasurementTime(T&, uint8_t) {}

template <class Case>
void run(Input& in, FuzzBus& bus, Case& c) {
  bus.settleMs = c.settle();
  uint32_t lastErrors = 0;
  for (int step = 0; step < 400 && !in.empty(); step++) {
    const uint8_t op = in.u8();
    const uint8_t d = in.u8();
    bus.now += d < 200 ? d : static_cast<uint32_t>(d - 200) * 997u;
    if (op == 0xF0) {
      // 重新 begin() 时稳定时间只对这一次真正发出的初始化命令算：AHT20 状态字显示已校准时不再发命令，
      // 可以马上测量
      bus.firstSinceInit = false;
      c.dev.begin(bus, bus.now);
    } else if (op == 0xF1) {
      c.dev.setPeriod(1u + in.u16());
    } else if (op == 0xF2) {
      setMeasurementTime(c.dev, in.u8());
    } else {
      const int before = bus.transfers;
      const bool measuringBefore = bus.measuring;
      const uint32_t measureAt = bus.measureAt;
      bus.inaShuntRead = bus.inaBusRead = false;
      const bool fresh = c.dev.update(bus, bus.now);
      CHECK(bus.transfers - before <= Case::maxTransfers());
      if (fresh) {
        CHECK(c.dev.ok() && c.dev.consecutiveErrors() == 0);
        c.checkReading(bus);
        if (Case::needsCommand()) CHECK(measuringBefore && bus.now - measureAt >= c.conversion(bus));
      }
    }
    CHECK(c.dev.errors() >= lastErrors);
    lastErrors = c.dev.errors();
    CHECK(!(c.dev.consecutiveErrors() >= 3 && c.dev.ok()));
  }
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  Input in(data, size);
  const Kind kind = static_cast<Kind>(in.u8() % 6);
  const HumidityPrecision prec = static_cast<HumidityPrecision>(in.u8() % 3);
  const uint32_t period = 1u + in.u16();
  FuzzBus bus(in, kind);
  bus.now = in.u32();
  switch (kind) {
    case Kind::Sht4x: {
      Sht4xCase c(prec, period);
      run(in, bus, c);
      break;
    }
    case Kind::Sht3x: {
      Sht3xCase c(prec, period);
      run(in, bus, c);
      break;
    }
    case Kind::Aht20: {
      Aht20Case c(prec, period);
      run(in, bus, c);
      break;
    }
    case Kind::Bh1750: {
      Bh1750Case c(prec, period);
      run(in, bus, c);
      break;
    }
    case Kind::Bme280: {
      Bme280Case c(prec, period);
      run(in, bus, c);
      break;
    }
    case Kind::Ina219: {
      const uint8_t n = in.u8();
      const float ohms = 0.001f + static_cast<float>(in.u16()) / 1000.0f;
      Ina219Case c(static_cast<Ina219::Range>(in.u8() % 4), period, n, ohms);
      run(in, bus, c);
      break;
    }
  }
  return 0;
}
