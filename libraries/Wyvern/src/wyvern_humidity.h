#pragma once
// 温湿度传感器：Sensirion SHT4x（SHT40、SHT41、SHT43、SHT45）、SHT3x（SHT30、SHT31、SHT35），
// Aosong AHT20（含 AHT21、AHT25、DHT20）。不阻塞，读数带 CRC 校验，掉线后自己恢复。
//
//   wyvern::Sht4x sensor;          // 或 wyvern::Sht3x sensor; / wyvern::Aht20 sensor;
//   void setup() {
//     Wire.begin();
//     if (!sensor.begin(Wire, millis())) Serial.println("没找到温湿度传感器");
//   }
//   void loop() {
//     if (sensor.update(Wire, millis())) {
//       Serial.print(sensor.celsius(), 1);
//       Serial.print(" °C  ");
//       Serial.println(sensor.humidity(), 1);
//     }
//   }
//
// - 流程、失败重试、ok() / errors() 见 wyvern_i2c.h 的 I2cSensor。默认每秒测一次，构造时可改。
// - 地址：SHT4x 默认 0x44（型号带 B 的是 0x45）；SHT3x 0x44，ADDR 脚接高电平时 0x45；AHT20 固定 0x38。
// - 精度档：SHT4x 高 / 中 / 低档转换最长约 8.3 / 4.5 / 1.6 ms，SHT3x 约 15.5 / 6.5 / 4.5 ms，档位越低
//   噪声越大、功耗越小。AHT20 没有档位，一次约 80 ms。
// - 湿度限制在 0～100 %RH：SHT4x 按换算公式可能算出略超出的值，Sensirion 建议截到这个范围。
// - 露点、体感温度这些换算在 wyvern_weather.h。
// - sensirionWords() 和各型号的换算函数是纯逻辑，可以单独用来解码别的方式读来的数据。

#include <math.h>
#include <stdint.h>

#include "wyvern_crc.h"
#include "wyvern_i2c.h"

namespace wyvern {

// Sensirion 的 6 字节测量结果：两个 16 位数（高字节在前），各跟 1 字节 CRC-8。两个 CRC 都对才返回 true
inline bool sensirionWords(const uint8_t* b, uint16_t& first, uint16_t& second) {
  if (crc8Sensirion(b, 2) != b[2] || crc8Sensirion(b + 3, 2) != b[5]) return false;
  first = static_cast<uint16_t>((b[0] << 8) | b[1]);
  second = static_cast<uint16_t>((b[3] << 8) | b[4]);
  return true;
}

// SHT3x、SHT4x 温度原始值换算 °C
inline float sensirionCelsius(uint16_t raw) { return -45.0f + 175.0f * static_cast<float>(raw) / 65535.0f; }

// SHT4x 湿度原始值换算 %RH（截到 0～100）
inline float sht4xHumidity(uint16_t raw) {
  const float rh = -6.0f + 125.0f * static_cast<float>(raw) / 65535.0f;
  return rh < 0.0f ? 0.0f : (rh > 100.0f ? 100.0f : rh);
}

// SHT3x 湿度原始值换算 %RH
inline float sht3xHumidity(uint16_t raw) { return 100.0f * static_cast<float>(raw) / 65535.0f; }

// AHT20 的 7 字节结果（状态、湿度 20 位、温度 20 位、CRC）：CRC 对时换算并返回 true。不检查忙标志
inline bool aht20Decode(const uint8_t* b, float& celsius, float& humidity) {
  if (crc8Sensirion(b, 6) != b[6]) return false;
  const uint32_t rawH = (static_cast<uint32_t>(b[1]) << 12) | (static_cast<uint32_t>(b[2]) << 4) | (b[3] >> 4);
  const uint32_t rawT = (static_cast<uint32_t>(b[3] & 0x0F) << 16) | (static_cast<uint32_t>(b[4]) << 8) | b[5];
  humidity = static_cast<float>(rawH) * (100.0f / 1048576.0f);
  celsius = static_cast<float>(rawT) * (200.0f / 1048576.0f) - 50.0f;
  return true;
}

// 精度档（SHT4x、SHT3x 通用）
enum class HumidityPrecision : uint8_t { High, Medium, Low };

class Sht4x : public I2cSensor<Sht4x> {
 public:
  explicit Sht4x(uint8_t address = 0x44, HumidityPrecision precision = HumidityPrecision::High,
                 uint32_t periodMs = 1000)
      : I2cSensor<Sht4x>(address, periodMs), precision_(precision) {}

  // 最近一次读数；还没读到时是 NaN
  float celsius() const { return celsius_; }
  float humidity() const { return humidity_; }

 private:
  friend class I2cSensor<Sht4x>;

  template <class TwoWireT>
  bool init(TwoWireT& wire, uint16_t& settleMs) {
    const uint8_t reset = 0x94;  // 软复位，最长 1 ms
    settleMs = 2;
    return i2cWrite(wire, address(), &reset, 1);
  }

  template <class TwoWireT>
  bool start(TwoWireT& wire) {
    const uint8_t cmd =
        precision_ == HumidityPrecision::High ? 0xFD : (precision_ == HumidityPrecision::Medium ? 0xF6 : 0xE0);
    return i2cWrite(wire, address(), &cmd, 1);
  }

  uint16_t conversionMs() const {
    return precision_ == HumidityPrecision::High ? 10 : (precision_ == HumidityPrecision::Medium ? 5 : 2);
  }

  template <class TwoWireT>
  SensorRead read(TwoWireT& wire) {
    uint8_t b[6];
    uint16_t t, h;
    if (!i2cRead(wire, address(), b, 6) || !sensirionWords(b, t, h)) return SensorRead::Failed;
    celsius_ = sensirionCelsius(t);
    humidity_ = sht4xHumidity(h);
    return SensorRead::Done;
  }

  HumidityPrecision precision_;
  float celsius_ = NAN;
  float humidity_ = NAN;
};

class Sht3x : public I2cSensor<Sht3x> {
 public:
  explicit Sht3x(uint8_t address = 0x44, HumidityPrecision precision = HumidityPrecision::High,
                 uint32_t periodMs = 1000)
      : I2cSensor<Sht3x>(address, periodMs), precision_(precision) {}

  float celsius() const { return celsius_; }
  float humidity() const { return humidity_; }

 private:
  friend class I2cSensor<Sht3x>;

  template <class TwoWireT>
  bool init(TwoWireT& wire, uint16_t& settleMs) {
    const uint8_t reset[2] = {0x30, 0xA2};  // 软复位，最长 1.5 ms
    settleMs = 2;
    return i2cWrite(wire, address(), reset, 2);
  }

  // 单次测量、不拉长时钟：转换完成前读会被拒绝（不应答），所以要等够 conversionMs()
  template <class TwoWireT>
  bool start(TwoWireT& wire) {
    const uint8_t low =
        precision_ == HumidityPrecision::High ? 0x00 : (precision_ == HumidityPrecision::Medium ? 0x0B : 0x16);
    const uint8_t cmd[2] = {0x24, low};
    return i2cWrite(wire, address(), cmd, 2);
  }

  uint16_t conversionMs() const {
    return precision_ == HumidityPrecision::High ? 16 : (precision_ == HumidityPrecision::Medium ? 7 : 5);
  }

  template <class TwoWireT>
  SensorRead read(TwoWireT& wire) {
    uint8_t b[6];
    uint16_t t, h;
    if (!i2cRead(wire, address(), b, 6) || !sensirionWords(b, t, h)) return SensorRead::Failed;
    celsius_ = sensirionCelsius(t);
    humidity_ = sht3xHumidity(h);
    return SensorRead::Done;
  }

  HumidityPrecision precision_;
  float celsius_ = NAN;
  float humidity_ = NAN;
};

class Aht20 : public I2cSensor<Aht20> {
 public:
  explicit Aht20(uint8_t address = 0x38, uint32_t periodMs = 1000) : I2cSensor<Aht20>(address, periodMs) {}

  float celsius() const { return celsius_; }
  float humidity() const { return humidity_; }

 private:
  friend class I2cSensor<Aht20>;

  // 上电后约 40 ms 才应答（太早时这里失败，一个周期后重试）。状态字的校准位没置位时发初始化命令，等 10 ms
  template <class TwoWireT>
  bool init(TwoWireT& wire, uint16_t& settleMs) {
    uint8_t status;
    if (!i2cRead(wire, address(), &status, 1)) return false;
    settleMs = 0;
    if (status & 0x08) return true;
    const uint8_t calibrate[3] = {0xBE, 0x08, 0x00};
    settleMs = 10;
    return i2cWrite(wire, address(), calibrate, 3);
  }

  template <class TwoWireT>
  bool start(TwoWireT& wire) {
    const uint8_t trigger[3] = {0xAC, 0x33, 0x00};
    return i2cWrite(wire, address(), trigger, 3);
  }

  uint16_t conversionMs() const { return 80; }

  template <class TwoWireT>
  SensorRead read(TwoWireT& wire) {
    uint8_t b[7];
    if (!i2cRead(wire, address(), b, 7)) return SensorRead::Failed;
    if (b[0] & 0x80) return SensorRead::Busy;
    float t, h;
    if (!aht20Decode(b, t, h)) return SensorRead::Failed;
    celsius_ = t;
    humidity_ = h;
    return SensorRead::Done;
  }

  float celsius_ = NAN;
  float humidity_ = NAN;
};

}  // namespace wyvern
