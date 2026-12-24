#pragma once
// BH1750 环境光传感器（GY-30、GY-302 模块），单位勒克斯。不阻塞，掉线后自己恢复。
//
//   wyvern::Bh1750 light;                      // 默认地址 0x23，1 lx 分辨率，每秒测一次
//   void setup() { Wire.begin(); light.begin(Wire, millis()); }
//   void loop() {
//     if (light.update(Wire, millis())) Serial.println(light.lux());
//   }
//
// - 地址：ADDR 脚接地或悬空 0x23，接高电平 0x5C。
// - 每次测量用单次模式：测完传感器自己进入掉电状态（约 1 µA），下一个周期再唤醒测一次。
// - 分辨率：High 1 lx、High2 0.5 lx（最长约 180 ms），Low 4 lx（最长约 24 ms）。
// - setMeasurementTime() 改测量时间寄存器（31～254，默认 69）：调大在暗处更灵敏，测量时间和上限照比例变化
//   （254 时最长约 660 ms、上限约 1.5 万 lx）；调小可测到约 12 万 lx 的直射阳光。换算已经按它修正。
// - 流程、失败重试、ok() / errors() 见 wyvern_i2c.h 的 I2cSensor。

#include <math.h>
#include <stdint.h>

#include "wyvern_i2c.h"

namespace wyvern {

class Bh1750 : public I2cSensor<Bh1750> {
 public:
  enum class Resolution : uint8_t { High, High2, Low };

  explicit Bh1750(uint8_t address = 0x23, Resolution resolution = Resolution::High, uint32_t periodMs = 1000)
      : I2cSensor<Bh1750>(address, periodMs), resolution_(resolution) {}

  // 31～254，超出范围返回 false、不改。正在进行的测量照旧按原来的值换算，之后重新初始化写进传感器
  bool setMeasurementTime(uint8_t mtreg) {
    if (mtreg < 31 || mtreg > 254) return false;
    mtreg_ = mtreg;
    requestInit();
    return true;
  }
  uint8_t measurementTime() const { return mtreg_; }

  // 最近一次读数（lx）；还没读到时是 NaN
  float lux() const { return lux_; }

  // 原始读数换算 lx：raw / 1.2 × 69 / mtreg，High2 再除以 2
  static float toLux(uint16_t raw, uint8_t mtreg, Resolution resolution) {
    const float lx = static_cast<float>(raw) * (69.0f / 1.2f) / static_cast<float>(mtreg);
    return resolution == Resolution::High2 ? lx * 0.5f : lx;
  }

 private:
  friend class I2cSensor<Bh1750>;

  // 上电，再写测量时间寄存器（高 3 位、低 5 位分两条命令）
  template <class TwoWireT>
  bool init(TwoWireT& wire, uint16_t& settleMs) {
    const uint8_t cmds[3] = {0x01, static_cast<uint8_t>(0x40 | (mtreg_ >> 5)),
                             static_cast<uint8_t>(0x60 | (mtreg_ & 0x1F))};
    settleMs = 0;
    activeMt_ = mtreg_;
    for (uint8_t i = 0; i < 3; i++) {
      if (!i2cWrite(wire, address(), &cmds[i], 1)) return false;
    }
    return true;
  }

  // 单次测量完成后传感器回到掉电状态，所以每次先上电再发测量命令
  template <class TwoWireT>
  bool start(TwoWireT& wire) {
    const uint8_t powerOn = 0x01;
    const uint8_t mode = resolution_ == Resolution::High ? 0x20 : (resolution_ == Resolution::High2 ? 0x21 : 0x23);
    return i2cWrite(wire, address(), &powerOn, 1) && i2cWrite(wire, address(), &mode, 1);
  }

  // 数据手册的最长测量时间，按测量时间寄存器同比例放大，向上取整
  uint16_t conversionMs() const {
    const uint32_t base = resolution_ == Resolution::Low ? 24 : 180;
    return static_cast<uint16_t>((base * activeMt_ + 68) / 69);
  }

  template <class TwoWireT>
  SensorRead read(TwoWireT& wire) {
    uint8_t b[2];
    if (!i2cRead(wire, address(), b, 2)) return SensorRead::Failed;
    lux_ = toLux(static_cast<uint16_t>((b[0] << 8) | b[1]), activeMt_, resolution_);
    return SensorRead::Done;
  }

  Resolution resolution_;
  uint8_t mtreg_ = 69;
  uint8_t activeMt_ = 69;  // 已写进传感器的值，换算用它
  float lux_ = NAN;
};

}  // namespace wyvern
