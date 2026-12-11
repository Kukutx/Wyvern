#pragma once
// 节点的传感器：BME280（温度、湿度、气压），强制模式，测完立即回到睡眠。
// SENSOR_ENABLED 为 0 或读不到时，字段保持 NAN，报文里就不带这些字段。

#include <Arduino.h>

#include "config.h"
#include "packet.h"

#if SENSOR_ENABLED
#include <Adafruit_BME280.h>
#include <Wire.h>
#endif

namespace sensors {

#if SENSOR_ENABLED

inline Adafruit_BME280& bme() {
  static Adafruit_BME280 b;
  return b;
}

inline bool begin() {
  Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL);
  if (!bme().begin(BME280_ADDR, &Wire)) return false;
  bme().setSampling(Adafruit_BME280::MODE_FORCED, Adafruit_BME280::SAMPLING_X1, Adafruit_BME280::SAMPLING_X1,
                    Adafruit_BME280::SAMPLING_X1, Adafruit_BME280::FILTER_OFF);
  return true;
}

// ok 为 false 时 r 不变
inline void read(packet::Reading& r, bool& ok) {
  ok = bme().takeForcedMeasurement();
  if (!ok) return;
  r.temperatureC = bme().readTemperature();
  r.humidityPct = bme().readHumidity();
  r.pressureHpa = bme().readPressure() / 100.0f;
}

#else

inline bool begin() { return false; }
inline void read(packet::Reading& /*r*/, bool& ok) { ok = false; }

#endif

}  // namespace sensors
