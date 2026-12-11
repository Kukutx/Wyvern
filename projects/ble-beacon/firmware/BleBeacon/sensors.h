#pragma once
// 传感器：BME280（默认，强制模式，测完立即回到睡眠）或 DHT22。读不到时返回 NAN，由调用方处理。

#include <Arduino.h>
#include <math.h>

#include "bthome.h"
#include "config.h"

#if SENSOR_KIND == SENSOR_KIND_BME280
#include <Adafruit_BME280.h>
#include <Wire.h>
#elif SENSOR_KIND == SENSOR_KIND_DHT22
#include <DHT.h>
#else
#error "SENSOR_KIND 只能是 SENSOR_KIND_BME280 或 SENSOR_KIND_DHT22"
#endif

namespace sensors {

#if SENSOR_KIND == SENSOR_KIND_BME280

inline Adafruit_BME280& bme() {
  static Adafruit_BME280 b;
  return b;
}

inline const char* name() { return "BME280"; }

// 每次唤醒都要调用：深度睡眠后 I2C 外设需要重新初始化
inline bool begin(bool /*coldBoot*/) {
  Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL);
  if (!bme().begin(BME280_ADDR, &Wire)) return false;
  // 强制模式：只在调用 takeForcedMeasurement() 时测一次，其余时间睡眠；不测气压，省电省时间
  bme().setSampling(Adafruit_BME280::MODE_FORCED, Adafruit_BME280::SAMPLING_X1, Adafruit_BME280::SAMPLING_NONE,
                    Adafruit_BME280::SAMPLING_X1, Adafruit_BME280::FILTER_OFF);
  return true;
}

inline bthome::Reading read() {
  bthome::Reading r;
  if (!bme().takeForcedMeasurement()) return r;
  r.temperatureC = bme().readTemperature();
  r.humidityPct = bme().readHumidity();
  return r;
}

#else

inline DHT& dht() {
  static DHT d(PIN_DHT, DHT22);
  return d;
}

inline const char* name() { return "DHT22"; }

inline bool begin(bool coldBoot) {
  dht().begin();
  if (coldBoot) delay(2000);  // DHT22 上电后至少等 1~2 秒才能读
  return true;
}

inline bthome::Reading read() {
  bthome::Reading r;
  const float h = dht().readHumidity();
  const float t = dht().readTemperature();
  if (!isnan(h) && !isnan(t)) {
    r.temperatureC = t;
    r.humidityPct = h;
  }
  return r;
}

#endif

}  // namespace sensors
