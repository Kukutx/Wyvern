#pragma once
// I2C 工具：总线卡死时恢复，扫描总线上有哪些设备。
//
//   void setup() {
//     if (!wyvern::i2cRecoverBus(SDA, SCL)) Serial.println("[i2c] 总线恢复失败，检查接线和上拉");
//     Wire.begin();
//     uint8_t found[8];
//     uint8_t n = wyvern::i2cScan(Wire, found, sizeof(found));
//   }
//
// - 卡死的原因：主控在一次读的中途复位（重新上电、看门狗、烧录），从机还在等时钟，一直把 SDA 拉低。
//   这时 Wire 的所有操作都会失败或超时，从机本身不复位就不会好。
// - i2cRecoverBus() 按 I2C 规范的做法：在 SCL 上最多打 9 个时钟让从机把剩下的位送完，SDA 释放后
//   再发一个 STOP。要在 Wire.begin() 之前调用（或先 Wire.end()），因为它直接操作这两个引脚。
// - 引脚按开漏方式驱动：拉低时输出低电平，释放时切回带上拉的输入，不会把总线推高。
// - i2cScan() 是模板，传 Wire、Wire1 或任何有 beginTransmission / endTransmission 的对象都行；
//   本头文件不包含 Wire.h，不用 I2C 的草图不会因此多编译 Wire 库。

#include <stdint.h>

#if defined(ARDUINO)
#include <Arduino.h>

namespace wyvern {
namespace detail {

inline void i2cDriveLow(uint8_t pin) {
  digitalWrite(pin, LOW);  // 先写低再切输出：AVR 上同时关掉上拉，切换时不会先输出一下高电平
  pinMode(pin, OUTPUT);
}

inline void i2cRelease(uint8_t pin) { pinMode(pin, INPUT_PULLUP); }

// 等引脚变高（从机可以拉住 SCL 延长时钟），超时返回 false
inline bool i2cWaitHigh(uint8_t pin, uint32_t timeoutUs) {
  uint32_t start = static_cast<uint32_t>(micros());
  while (digitalRead(pin) == LOW) {
    if (static_cast<uint32_t>(micros()) - start >= timeoutUs) return false;
    delayMicroseconds(1);
  }
  return true;
}

}  // namespace detail

// 让卡住的 I2C 总线恢复空闲。返回 true 表示 SDA、SCL 都已是高电平。
// halfPeriodUs 是时钟半周期，默认 5 µs（约 100 kHz）。SCL 一直被拉低（短路、从机死锁）时返回 false
inline bool i2cRecoverBus(uint8_t sda, uint8_t scl, uint8_t halfPeriodUs = 5) {
  const uint32_t kStretchUs = 2000;  // 允许从机拉住时钟的最长时间
  detail::i2cRelease(sda);
  detail::i2cRelease(scl);
  delayMicroseconds(halfPeriodUs);
  if (!detail::i2cWaitHigh(scl, kStretchUs)) return false;
  if (digitalRead(sda) == HIGH) return true;  // 总线本来就空闲

  for (uint8_t i = 0; i < 9 && digitalRead(sda) == LOW; i++) {
    detail::i2cDriveLow(scl);
    delayMicroseconds(halfPeriodUs);
    detail::i2cRelease(scl);
    delayMicroseconds(halfPeriodUs);
    if (!detail::i2cWaitHigh(scl, kStretchUs)) return false;
  }

  // STOP：SCL 为高时 SDA 由低变高，让所有从机回到空闲状态
  detail::i2cDriveLow(scl);
  delayMicroseconds(halfPeriodUs);
  detail::i2cDriveLow(sda);
  delayMicroseconds(halfPeriodUs);
  detail::i2cRelease(scl);
  delayMicroseconds(halfPeriodUs);
  detail::i2cWaitHigh(scl, kStretchUs);
  detail::i2cRelease(sda);
  delayMicroseconds(halfPeriodUs);
  return digitalRead(sda) == HIGH && digitalRead(scl) == HIGH;
}

// 扫描 7 位地址 0x08~0x77（0x00~0x07、0x78~0x7F 是保留地址），应答的地址按从小到大写进 found，
// 最多写 capacity 个；返回应答的设备总数（可能比 capacity 多）
template <class TwoWireT>
uint8_t i2cScan(TwoWireT& wire, uint8_t* found = nullptr, uint8_t capacity = 0) {
  uint8_t count = 0;
  for (uint8_t address = 0x08; address <= 0x77; address++) {
    wire.beginTransmission(address);
    if (wire.endTransmission() == 0) {
      if (found && count < capacity) found[count] = address;
      count++;
    }
  }
  return count;
}

}  // namespace wyvern

#endif  // ARDUINO
