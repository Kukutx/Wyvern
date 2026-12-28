#pragma once
// 节点的传感器：BME280（温度、湿度、气压），强制模式，测完立即回到睡眠。
// SENSOR_ENABLED 为 0 或读不到时，字段保持 NAN，报文里就不带这些字段。

#include <Arduino.h>

#include "config.h"
#include "packet.h"

#if SENSOR_ENABLED
#include <Wire.h>
#include <wyvern_bme280.h>
#endif

namespace sensors {

#if SENSOR_ENABLED

// 共享库的驱动，单倍过采样、不开滤波
inline wyvern::Bme280& bme() {
  static wyvern::Bme280 b(BME280_ADDR);
  return b;
}

inline bool begin() {
  Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL);
  return bme().begin(Wire, millis());
}

// 立即测一次，等转换完（约 10 ms）。ok 为 false 时 r 不变
inline void read(packet::Reading& r, bool& ok) {
  ok = wyvern::measureNow(bme(), Wire, 100);
  if (!ok) return;
  r.temperatureC = bme().celsius();
  r.humidityPct = bme().humidity();  // BMP280 是 NAN，报文里不带
  r.pressureHpa = bme().hpa();
}

#else

inline bool begin() { return false; }
inline void read(packet::Reading& /*r*/, bool& ok) { ok = false; }

#endif

}  // namespace sensors
