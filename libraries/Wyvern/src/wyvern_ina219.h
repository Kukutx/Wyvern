#pragma once
// INA219 电流 / 电压 / 功率监测（常见的 GY-219 模块，板载 0.1 Ω 采样电阻）。不阻塞，掉线后自己恢复。
//
//   wyvern::Ina219 power;                      // 默认地址 0x40、0.1 Ω、±320 mV 量程，每 100 ms 读一次
//   void setup() { Wire.begin(); power.begin(Wire, millis()); }
//   void loop() {
//     if (power.update(Wire, millis())) {
//       Serial.print(power.busVolts(), 2);
//       Serial.print(" V  ");
//       Serial.print(power.milliamps(), 1);
//       Serial.println(" mA");
//     }
//   }
//
// - 地址 0x40～0x4F，由 A0、A1 两个脚决定（都接地是 0x40）。
// - 芯片连续转换，驱动只读采样电阻电压和总线电压两个寄存器，电流、功率按采样电阻阻值自己算，
//   不用芯片的校准寄存器；换采样电阻时改构造参数即可。
// - 量程是采样电阻上的最大电压：±40、80、160、320 mV。0.1 Ω 时依次对应 0.4、0.8、1.6、3.2 A。
//   超出量程时读数停在满量程，saturated() 为 true。电流有正负，方向按 VIN+ → VIN- 为正。
// - samples 是每次转换平均的次数（1～128，向下取到 2 的幂），越大越平滑；每路转换约 0.53 ms × samples。
// - 总线电压是 VIN- 对地的电压（负载两端），量程 0～26 V（芯片上限，寄存器可读到 32 V）。
// - 流程、失败重试、ok() / errors() 见 wyvern_i2c.h 的 I2cSensor。

#include <math.h>
#include <stdint.h>

#include "wyvern_i2c.h"

namespace wyvern {

class Ina219 : public I2cSensor<Ina219> {
 public:
  enum class Range : uint8_t { Shunt40mV, Shunt80mV, Shunt160mV, Shunt320mV };

  explicit Ina219(uint8_t address = 0x40, float shuntOhms = 0.1f, Range range = Range::Shunt320mV, uint8_t samples = 1,
                  uint32_t periodMs = 100)
      : I2cSensor<Ina219>(address, periodMs), shuntOhms_(shuntOhms), range_(range), adc_(adcBits(samples)) {}

  // 总线电压（V）、采样电阻电压（mV）、电流（mA）、功率（mW）；还没读到时是 NaN
  float busVolts() const { return busVolts_; }
  float shuntMillivolts() const { return shuntMv_; }
  float milliamps() const { return shuntMv_ / shuntOhms_; }
  float milliwatts() const { return busVolts_ * milliamps(); }
  // 最近一次读数达到量程上限（实际电流可能更大）
  bool saturated() const { return saturated_; }

  // 写进配置寄存器的值：32 V 总线量程、所选的采样电阻量程、两路平均次数、连续转换
  uint16_t configValue() const {
    return static_cast<uint16_t>(0x2000 | (static_cast<uint16_t>(range_) << 11) | (adc_ << 7) | (adc_ << 3) | 0x07);
  }

  // 寄存器换算：采样电阻电压寄存器（有符号，LSB 10 µV）→ mV；总线电压寄存器（高 13 位，LSB 4 mV）→ V
  static float shuntRegToMillivolts(uint16_t reg) { return static_cast<float>(static_cast<int16_t>(reg)) * 0.01f; }
  static float busRegToVolts(uint16_t reg) { return static_cast<float>(reg >> 3) * 0.004f; }

 private:
  friend class I2cSensor<Ina219>;

  // 平均次数 → ADC 设置位：1 次 12 位是 0b0011，2～128 次是 0b1000 | log2(次数)
  static uint8_t adcBits(uint8_t samples) {
    uint8_t k = 0;
    while (k < 7 && (2u << k) <= samples) k++;
    return k == 0 ? 0x03 : static_cast<uint8_t>(0x08 | k);
  }

  uint8_t samples() const {
    if (adc_ == 0x03) return 1;
    return static_cast<uint8_t>(1u << (adc_ & 0x07));
  }

  // 写配置再读回来比对：地址上是别的芯片时读回的值对不上
  template <class TwoWireT>
  bool init(TwoWireT& wire, uint16_t& settleMs) {
    const uint16_t config = configValue();
    uint16_t back;
    if (!i2cWriteReg16(wire, address(), 0x00, config) || !i2cReadReg16(wire, address(), 0x00, back)) return false;
    settleMs = static_cast<uint16_t>((2u * 532u * samples() + 999u) / 1000u + 1u);  // 两路各转换一次
    return back == config;
  }

  template <class TwoWireT>
  bool start(TwoWireT&) {
    return true;  // 连续转换，没有测量命令
  }

  uint16_t conversionMs() const { return 0; }

  template <class TwoWireT>
  SensorRead read(TwoWireT& wire) {
    uint16_t shunt, bus;
    if (!i2cReadReg16(wire, address(), 0x01, shunt) || !i2cReadReg16(wire, address(), 0x02, bus)) {
      return SensorRead::Failed;
    }
    const int16_t s = static_cast<int16_t>(shunt);
    const int16_t full = static_cast<int16_t>(4000 << static_cast<uint8_t>(range_));
    saturated_ = s >= full || s <= -full;
    shuntMv_ = shuntRegToMillivolts(shunt);
    busVolts_ = busRegToVolts(bus);
    return SensorRead::Done;
  }

  float shuntOhms_;
  Range range_;
  uint8_t adc_;
  bool saturated_ = false;
  float shuntMv_ = NAN;
  float busVolts_ = NAN;
};

}  // namespace wyvern
