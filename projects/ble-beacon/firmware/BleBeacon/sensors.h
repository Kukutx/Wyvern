#pragma once
// 传感器：BME280（默认，强制模式，测完立即回到睡眠）或 DHT22。读不到时返回 NAN，由调用方处理。

#include <Arduino.h>
#include <math.h>

#include "bthome.h"
#include "config.h"

#if SENSOR_KIND == SENSOR_KIND_BME280
#include <Wire.h>
#include <wyvern_bme280.h>
#elif SENSOR_KIND == SENSOR_KIND_DHT22
#include <DHT.h>
#else
#error "SENSOR_KIND 只能是 SENSOR_KIND_BME280 或 SENSOR_KIND_DHT22"
#endif

namespace sensors {

#if SENSOR_KIND == SENSOR_KIND_BME280

// 共享库的驱动，单倍过采样、不开滤波
inline wyvern::Bme280& bme() {
  static wyvern::Bme280 b(BME280_ADDR);
  return b;
}

inline const char* name() { return "BME280"; }

// 每次唤醒都要调用：深度睡眠后 I2C 外设需要重新初始化
inline bool begin(bool /*coldBoot*/) {
  Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL);
  // 强制模式：只在 read() 时测一次，其余时间睡眠；不测气压，省电省时间（一次约 6.4 ms）
  bme().setPressureEnabled(false);
  return bme().begin(Wire, millis());
}

inline bthome::Reading read() {
  bthome::Reading r;
  if (!wyvern::measureNow(bme(), Wire, 100)) return r;
  r.temperatureC = bme().celsius();
  r.humidityPct = bme().humidity();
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
