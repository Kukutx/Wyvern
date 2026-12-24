#pragma once
// Bosch BME280（温度、湿度、气压）和 BMP280（温度、气压）。不阻塞，掉线或断电重启后自己恢复。
//
//   wyvern::Bme280 env;                     // 默认地址 0x76，每秒测一次
//   void setup() { Wire.begin(); env.begin(Wire, millis()); }
//   void loop() {
//     if (env.update(Wire, millis())) {
//       Serial.print(env.celsius(), 2);
//       Serial.print(" °C  ");
//       Serial.print(env.humidity(), 1);    // BMP280 没有湿度，是 NaN
//       Serial.print(" %  ");
//       Serial.print(env.hpa(), 2);
//       Serial.println(" hPa");
//     }
//   }
//
// - 地址：SDO 脚接地 0x76（多数模块的默认），接高电平 0x77。开机读芯片 ID 自动区分 BME280 和 BMP280。
// - 用强制模式：每个周期发一次测量命令，测完芯片自己回到睡眠，自热最小。这是 Bosch 数据手册给气象监测
//   推荐的用法（过采样 ×1、不开滤波），过采样可在构造时调高，噪声更小、测量更久（×16 时约 113 ms）。
// - 补偿按数据手册的整数算法（气压用 64 位），和 Bosch 官方驱动对照过：温度最多差 0.02 °C、气压 0.1 Pa 以内
//   （官方驱动把移位改成了除法，负数时舍入方向不同）。另外做了范围检查：
//   读数是“跳过测量”的标记（传感器断电重启后配置丢了），或算出的温度超出 ±200 °C（数据坏了），
//   都按读失败处理，连续 3 次后重新初始化、重写配置。
// - 初始化要读 33 字节校准数据，那一步约 4 ms（100 kHz 总线），之后每步都在 1 ms 以内。
// - 流程、失败重试、ok() / errors() 见 wyvern_i2c.h 的 I2cSensor；海拔、海平面气压换算见 wyvern_weather.h。

#include <math.h>
#include <stdint.h>

#include "wyvern_i2c.h"

namespace wyvern {

// 出厂校准参数（每颗芯片不同，开机从芯片里读）
struct Bme280Calibration {
  uint16_t t1;
  int16_t t2, t3;
  uint16_t p1;
  int16_t p2, p3, p4, p5, p6, p7, p8, p9;
  uint8_t h1;
  int16_t h2;
  uint8_t h3;
  int16_t h4, h5;
  int8_t h6;

  // 寄存器 0x88 起的 26 字节：温度、气压的参数和 h1
  void parseTempPressure(const uint8_t* b) {
    t1 = static_cast<uint16_t>(b[0] | (b[1] << 8));
    t2 = static_cast<int16_t>(b[2] | (b[3] << 8));
    t3 = static_cast<int16_t>(b[4] | (b[5] << 8));
    p1 = static_cast<uint16_t>(b[6] | (b[7] << 8));
    int16_t* p[8] = {&p2, &p3, &p4, &p5, &p6, &p7, &p8, &p9};
    for (uint8_t i = 0; i < 8; i++) *p[i] = static_cast<int16_t>(b[8 + 2 * i] | (b[9 + 2 * i] << 8));
    h1 = b[25];
  }

  // 寄存器 0xE1 起的 7 字节：湿度参数（只有 BME280 有）。h4、h5 是 12 位有符号数，共用中间那个字节
  void parseHumidity(const uint8_t* b) {
    h2 = static_cast<int16_t>(b[0] | (b[1] << 8));
    h3 = b[2];
    h4 = static_cast<int16_t>(static_cast<int8_t>(b[3]) * 16 + (b[4] & 0x0F));
    h5 = static_cast<int16_t>(static_cast<int8_t>(b[5]) * 16 + (b[4] >> 4));
    h6 = static_cast<int8_t>(b[6]);
  }
};

namespace detail {
// 有符号数右移（向下取整）。负数右移在 C++20 之前由编译器决定，这样写在任何编译器上结果都和数据手册一致，
// GCC、Clang 会把它编译成一条算术右移指令
inline int64_t asr(int64_t v, unsigned n) { return v >= 0 ? (v >> n) : ~(~v >> n); }
}  // namespace detail

// 温度补偿：centiCelsius 是 0.01 °C，tFine 供气压、湿度补偿用。温度超出 ±200 °C（数据坏了）返回 false
inline bool bme280Temperature(const Bme280Calibration& c, int32_t adcT, int32_t& centiCelsius, int32_t& tFine) {
  using detail::asr;
  const int64_t d = static_cast<int64_t>(adcT >> 4) - c.t1;
  const int64_t var1 = asr((static_cast<int64_t>(adcT >> 3) - 2 * static_cast<int64_t>(c.t1)) * c.t2, 11);
  const int64_t var2 = asr(((d * d) >> 12) * c.t3, 14);
  const int64_t fine = var1 + var2;
  if (fine > (1L << 20) || fine < -(1L << 20)) return false;
  tFine = static_cast<int32_t>(fine);
  centiCelsius = static_cast<int32_t>(asr(fine * 5 + 128, 8));
  return true;
}

// 气压补偿：pascalQ8 是 Pa × 256。中间值超出真实芯片可能的范围（校准数据坏了）返回 false
inline bool bme280Pressure(const Bme280Calibration& c, int32_t adcP, int32_t tFine, uint32_t& pascalQ8) {
  using detail::asr;
  const int64_t k47 = static_cast<int64_t>(1) << 47;
  int64_t var1 = static_cast<int64_t>(tFine) - 128000;
  int64_t var2 = var1 * var1 * c.p6;
  var2 += var1 * c.p5 * 131072;                            // << 17
  var2 += static_cast<int64_t>(c.p4) * 34359738368LL;      // << 35
  var1 = asr(var1 * var1 * c.p3, 8) + var1 * c.p2 * 4096;  // << 12
  if (var1 < -k47 || var1 >= k47) return false;            // 下一步的乘积放不进 64 位
  var1 = static_cast<int64_t>((static_cast<uint64_t>(k47 + var1) * c.p1) >> 33);
  if (var1 == 0 || var2 > (k47 << 2) || var2 < -(k47 << 2)) return false;  // 再大下一步会溢出
  int64_t p = 1048576 - static_cast<int64_t>(adcP);
  p = ((p * 2147483648LL - var2) * 3125) / var1;  // << 31
  if (p < 0 || p > (static_cast<int64_t>(1) << 35)) return false;
  var1 = asr(static_cast<int64_t>(c.p9) * (p >> 13) * (p >> 13), 25);
  var2 = asr(static_cast<int64_t>(c.p8) * p, 19);
  p = asr(p + var1 + var2, 8) + static_cast<int64_t>(c.p7) * 16;  // << 4
  if (p < 0) return false;
  pascalQ8 = static_cast<uint32_t>(p);
  return true;
}

// 湿度补偿：返回 %RH × 1024（0～100 %）
inline uint32_t bme280Humidity(const Bme280Calibration& c, int32_t adcH, int32_t tFine) {
  using detail::asr;
  int64_t v = static_cast<int64_t>(tFine) - 76800;
  const int64_t a =
      asr(static_cast<int64_t>(adcH) * 16384 - static_cast<int64_t>(c.h4) * 1048576 - c.h5 * v + 16384, 15);
  const int64_t b = asr((asr(asr(v * c.h6, 10) * (asr(v * c.h3, 11) + 32768), 10) + 2097152) * c.h2 + 8192, 14);
  v = a * b;
  v -= asr(asr(asr(v, 15) * asr(v, 15), 7) * c.h1, 4);
  if (v < 0) v = 0;
  if (v > 419430400) v = 419430400;
  return static_cast<uint32_t>(v >> 12);
}

class Bme280 : public I2cSensor<Bme280> {
 public:
  // 过采样倍数（温度、气压、湿度用同一档）
  enum class Oversampling : uint8_t { X1 = 1, X2, X4, X8, X16 };

  explicit Bme280(uint8_t address = 0x76, uint32_t periodMs = 1000, Oversampling oversampling = Oversampling::X1)
      : I2cSensor<Bme280>(address, periodMs), os_(oversampling) {}

  // 最近一次读数；还没读到、或 BMP280 的湿度是 NaN
  float celsius() const { return celsius_; }
  float humidity() const { return humidity_; }
  float hpa() const { return hpa_; }
  // 不测气压：省一路转换（单倍过采样时一次测量从约 9.3 ms 缩到 6.4 ms），hpa() 为 NaN。下一次测量起生效
  void setPressureEnabled(bool on) { pressure_ = on; }

  // 芯片是 BME280（有湿度）；初始化之前和 BMP280 都是 false
  bool hasHumidity() const { return chip_ == 0x60; }
  const Bme280Calibration& calibration() const { return cal_; }

 private:
  friend class I2cSensor<Bme280>;

  template <class TwoWireT>
  bool init(TwoWireT& wire, uint16_t& settleMs) {
    uint8_t id, status;
    if (!i2cReadRegs(wire, address(), 0xD0, &id, 1)) return false;
    if (id != 0x60 && id != 0x56 && id != 0x57 && id != 0x58) return false;  // BME280 / BMP280 的芯片 ID
    chip_ = id;
    if (!i2cReadRegs(wire, address(), 0xF3, &status, 1) || (status & 0x01)) return false;  // 还在载入校准数据
    uint8_t b[26];
    if (!i2cReadRegs(wire, address(), 0x88, b, 26)) return false;
    cal_.parseTempPressure(b);
    if (hasHumidity()) {
      if (!i2cReadRegs(wire, address(), 0xE1, b, 7)) return false;
      cal_.parseHumidity(b);
      if (!i2cWriteReg8(wire, address(), 0xF2, static_cast<uint8_t>(os_))) return false;  // 湿度过采样
    }
    settleMs = 0;
    return i2cWriteReg8(wire, address(), 0xF5, 0x00);  // 不开滤波
  }

  // 写 ctrl_meas：温度、气压过采样 + 强制模式（湿度的设置也在这一步生效）
  template <class TwoWireT>
  bool start(TwoWireT& wire) {
    const uint8_t os = static_cast<uint8_t>(os_);
    measuringPressure_ = pressure_;  // 这次测量按发命令时的设置读和换算
    const uint8_t osP = measuringPressure_ ? os : 0;
    return i2cWriteReg8(wire, address(), 0xF4, static_cast<uint8_t>((os << 5) | (osP << 2) | 0x01));
  }

  // 数据手册的最长测量时间：1.25 ms + 每路 2.3 ms × 倍数，气压、湿度各加 0.575 ms
  uint16_t conversionMs() const {
    const uint32_t n = 1u << (static_cast<uint8_t>(os_) - 1);
    uint32_t us = 1250 + 2300 * n;
    if (measuringPressure_) us += 2300 * n + 575;
    if (hasHumidity()) us += 2300 * n + 575;
    return static_cast<uint16_t>((us + 999) / 1000);
  }

  template <class TwoWireT>
  SensorRead read(TwoWireT& wire) {
    uint8_t status;
    if (!i2cReadRegs(wire, address(), 0xF3, &status, 1)) return SensorRead::Failed;
    if (status & 0x08) return SensorRead::Busy;
    uint8_t b[8];
    const uint8_t len = hasHumidity() ? 8 : 6;
    if (!i2cReadRegs(wire, address(), 0xF7, b, len)) return SensorRead::Failed;
    const int32_t adcP = (static_cast<int32_t>(b[0]) << 12) | (b[1] << 4) | (b[2] >> 4);
    const int32_t adcT = (static_cast<int32_t>(b[3]) << 12) | (b[4] << 4) | (b[5] >> 4);
    if (adcT == 0x80000 || (measuringPressure_ && adcP == 0x80000)) return SensorRead::Failed;  // 跳过测量的标记
    int32_t centi, fine;
    uint32_t pq8 = 0;
    if (!bme280Temperature(cal_, adcT, centi, fine)) return SensorRead::Failed;
    if (measuringPressure_ && !bme280Pressure(cal_, adcP, fine, pq8)) return SensorRead::Failed;
    float rh = NAN;
    if (hasHumidity()) {
      const int32_t adcH = (b[6] << 8) | b[7];
      if (adcH == 0x8000) return SensorRead::Failed;
      rh = static_cast<float>(bme280Humidity(cal_, adcH, fine)) / 1024.0f;
    }
    celsius_ = static_cast<float>(centi) / 100.0f;
    hpa_ = measuringPressure_ ? static_cast<float>(pq8) / 25600.0f : NAN;
    humidity_ = rh;
    return SensorRead::Done;
  }

  Oversampling os_;
  bool pressure_ = true;
  bool measuringPressure_ = true;
  uint8_t chip_ = 0;
  Bme280Calibration cal_ = {};
  float celsius_ = NAN;
  float humidity_ = NAN;
  float hpa_ = NAN;
};

}  // namespace wyvern
