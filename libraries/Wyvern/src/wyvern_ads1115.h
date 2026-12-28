#pragma once
// TI ADS1115 16 位模数转换器（4 路单端或 2 路差分，内置可编程增益），I2C。不阻塞。
//
//   wyvern::Ads1115 adc(0x48, wyvern::Ads1115::Range::V4_096);
//   void setup() {
//     Wire.begin();
//     adc.useInput(wyvern::Ads1115::Input::Ain0);
//     adc.useInput(wyvern::Ads1115::Input::Ain1);
//     adc.begin(Wire, millis());
//   }
//   void loop() {
//     if (adc.update(Wire, millis())) Serial.println(adc.volts(wyvern::Ads1115::Input::Ain0), 4);
//   }
//
// - 每个周期把 useInput() 选中的输入按顺序各转换一次（单次转换模式，转换完自动掉电），全部转完的那一轮
//   update() 返回 true。默认只用 Ain0。
// - 地址由 ADDR 脚决定：接 GND 0x48、VDD 0x49、SDA 0x4A、SCL 0x4B，一条总线最多 4 片。
// - 量程（Range）是正负满量程电压，默认 ±2.048 V，数值越小分辨率越高（±0.256 V 档每个数 7.8 µV）。
//   不管量程多大，输入引脚的电压都不能超出 GND - 0.3 V～VDD + 0.3 V：3.3 V 供电时选 ±4.096 V 档量
//   0～3.3 V，读数不会到满量程。单端输入只有正半边，可用 15 位。
// - 采样率（Rate）越低噪声越小，默认 128 次每秒（一次约 8 ms）；内部振荡器有 ±10% 误差，等待时间按慢的算。
// - 转换时间、量程都按 ADS1115。12 位的 ADS1015 寄存器相同但数据左对齐、采样率不同，这个驱动不支持。

#include <math.h>
#include <stdint.h>

#include "wyvern_i2c.h"

namespace wyvern {

// ADS1115，用法见文件开头
class Ads1115 : public I2cSensor<Ads1115> {
 public:
  // 输入（多路选择器）：单端 AinN 对 GND，DiffXY 是 AINX - AINY
  enum class Input : uint8_t { Diff01 = 0, Diff03, Diff13, Diff23, Ain0, Ain1, Ain2, Ain3 };
  // 正负满量程电压
  enum class Range : uint8_t { V6_144 = 0, V4_096, V2_048, V1_024, V0_512, V0_256 };
  // 每秒转换次数
  enum class Rate : uint8_t { Sps8 = 0, Sps16, Sps32, Sps64, Sps128, Sps250, Sps475, Sps860 };

  explicit Ads1115(uint8_t address = 0x48, Range range = Range::V2_048, Rate rate = Rate::Sps128,
                   uint32_t periodMs = 100)
      : I2cSensor<Ads1115>(address, periodMs), range_(range), rate_(rate), activeRange_(range), activeRate_(rate) {
    setBusyRetry(conversionMs(), kBusyLimit);
  }

  // 把一个输入加进每个周期的转换列表（最多 8 种，按 Input 的顺序转换）
  void useInput(Input in) { inputs_ = static_cast<uint8_t>(inputs_ | (1u << static_cast<uint8_t>(in))); }
  void clearInputs() { inputs_ = 0; }

  // 最近一次的原始读数（-32768～32767），没用的输入是 0
  int16_t raw(Input in) const { return raw_[static_cast<uint8_t>(in)]; }
  // 换算成伏特（按转换这个读数时的量程）
  float volts(Input in) const {
    const uint8_t i = static_cast<uint8_t>(in);
    return toVolts(raw_[i], static_cast<Range>(rangeOf_[i]));
  }

  Range range() const { return range_; }
  Rate rate() const { return rate_; }
  // 改量程或采样率：这个周期照旧转换完，之后重新初始化，下个周期起生效
  void setRange(Range r) {
    range_ = r;
    requestInit();
  }
  void setRate(Rate r) {
    rate_ = r;
    requestInit();
  }

  static float toVolts(int16_t raw, Range range) {
    return static_cast<float>(raw) * static_cast<float>(fullScaleMv(range)) / 32768000.0f;
  }

  static uint16_t fullScaleMv(Range range) {
    static const uint16_t kMv[] = {6144, 4096, 2048, 1024, 512, 256};
    const uint8_t i = static_cast<uint8_t>(range);
    return i < 6 ? kMv[i] : 2048;
  }

  static uint16_t samplesPerSecond(Rate rate) {
    static const uint16_t kSps[] = {8, 16, 32, 64, 128, 250, 475, 860};
    return kSps[static_cast<uint8_t>(rate) & 7];
  }

  // 配置寄存器的值：开始一次单次转换、选输入、量程、采样率（已生效的），比较器关闭
  uint16_t configValue(Input in) const {
    return static_cast<uint16_t>(0x8000u | (static_cast<uint16_t>(in) & 7u) << 12 |
                                 (static_cast<uint16_t>(activeRange_) & 7u) << 9 | 0x0100u |
                                 (static_cast<uint16_t>(activeRate_) & 7u) << 5 | 0x0003u);
  }

 private:
  friend class I2cSensor<Ads1115>;

  enum : uint8_t { kConversion = 0x00, kConfig = 0x01 };
  enum : uint8_t { kBusyLimit = 24 };  // 8 种输入各一次转换、各重读一次还有富余

  // 写配置（不开始转换）再读回比对：地址上是别的芯片时失败
  template <class TwoWireT>
  bool init(TwoWireT& wire, uint16_t& settleMs) {
    activeRange_ = range_;
    activeRate_ = rate_;
    setBusyRetry(conversionMs(), kBusyLimit);  // 转换中读到“忙”就再等一次转换的时间
    const uint16_t cfg = static_cast<uint16_t>(configValue(Input::Ain0) & 0x7FFF);
    uint16_t back = 0;
    if (!i2cWriteReg16(wire, address(), kConfig, cfg) || !i2cReadReg16(wire, address(), kConfig, back)) {
      return false;
    }
    settleMs = 1;
    return (back & 0x7FFF) == cfg;  // 最高位读出来是“没在转换”
  }

  // 先确认芯片空闲：读失败或改设置后重新初始化时，上一次转换可能还没完，这时写“开始转换”会被忽略，
  // 读到的会是上一次的结果
  template <class TwoWireT>
  bool start(TwoWireT& wire) {
    if (inputs_ == 0) return false;
    current_ = next(0);
    uint16_t cfg = 0;
    if (!i2cReadReg16(wire, address(), kConfig, cfg)) return false;
    starting_ = (cfg & 0x8000) == 0;
    return starting_ || i2cWriteReg16(wire, address(), kConfig, configValue(static_cast<Input>(current_)));
  }

  uint16_t conversionMs() const {
    const uint16_t sps = samplesPerSecond(activeRate_);
    return static_cast<uint16_t>((1100u + sps - 1u) / sps + 1u);  // 振荡器慢 10% 时的一次转换，再加 1 ms
  }

  template <class TwoWireT>
  SensorRead read(TwoWireT& wire) {
    uint16_t cfg = 0;
    if (!i2cReadReg16(wire, address(), kConfig, cfg)) return SensorRead::Failed;
    if ((cfg & 0x8000) == 0) return SensorRead::Busy;  // 还在转换
    if (starting_) {  // 上一次的转换完了，现在开始这个周期的第一路
      starting_ = false;
      if (!i2cWriteReg16(wire, address(), kConfig, configValue(static_cast<Input>(current_)))) {
        return SensorRead::Failed;
      }
      return SensorRead::Busy;
    }
    uint16_t value = 0;
    if (!i2cReadReg16(wire, address(), kConversion, value)) return SensorRead::Failed;
    raw_[current_] = static_cast<int16_t>(value);
    rangeOf_[current_] = static_cast<uint8_t>(activeRange_);
    const uint8_t following = next(static_cast<uint8_t>(current_ + 1));
    if (following >= 8) return SensorRead::Done;
    current_ = following;
    if (!i2cWriteReg16(wire, address(), kConfig, configValue(static_cast<Input>(current_)))) {
      return SensorRead::Failed;
    }
    return SensorRead::Busy;  // 下一个输入开始转换
  }

  // 从 from 起第一个选中的输入，没有时返回 8
  uint8_t next(uint8_t from) const {
    for (uint8_t i = from; i < 8; i++) {
      if (inputs_ & (1u << i)) return i;
    }
    return 8;
  }

  Range range_;
  Rate rate_;
  Range activeRange_;  // 已写进芯片的
  Rate activeRate_;
  uint8_t inputs_ = 1u << static_cast<uint8_t>(Input::Ain0);
  uint8_t current_ = 0;
  bool starting_ = false;  // 等上一次转换完再开始
  int16_t raw_[8] = {0, 0, 0, 0, 0, 0, 0, 0};
  uint8_t rangeOf_[8] = {2, 2, 2, 2, 2, 2, 2, 2};  // 各读数转换时的量程
};

}  // namespace wyvern
