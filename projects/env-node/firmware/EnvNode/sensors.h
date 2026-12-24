#pragma once
// 传感器驱动的薄封装：初始化、读一次、名字。读数的检查和校准在 env_math.h。

#include <Arduino.h>

#include "config.h"
#include "env_math.h"

#if SENSOR_KIND == SENSOR_KIND_BME280
#include <Wire.h>
#include <wyvern_bme280.h>
#else
#include <DHT.h>
#endif

namespace sensors {

#if SENSOR_KIND == SENSOR_KIND_BME280

// 共享库的驱动：强制模式（只在读的时候测一次，其余时间休眠，自热最小，Bosch 推荐的气象站设置），
// 温度、湿度、气压都是单倍过采样、不开滤波
inline wyvern::Bme280& device() {
  static wyvern::Bme280 dev;
  return dev;
}

inline const char* name() { return "bme280"; }
inline bool hasPressure() { return true; }

// 先试 0x76（多数模块的默认地址），再试 0x77
inline bool begin() {
  static bool wireStarted = false;
  if (!wireStarted) {
    Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL);
    wireStarted = true;
  }
  const uint8_t addrs[] = {0x76, 0x77};
  for (uint8_t i = 0; i < sizeof(addrs); ++i) {
    device() = wyvern::Bme280(addrs[i], SAMPLE_PERIOD_MS);
    // BMP280 芯片 ID 也认，但它没有湿度，这里当作没找到
    if (device().begin(Wire, millis()) && device().hasHumidity()) return true;
  }
  return false;
}

// 立即测一次，等转换完（约 10 ms）
inline env::Sample read() {
  env::Sample s = env::emptySample();
  if (!wyvern::measureNow(device(), Wire, 100)) return s;
  s.t = device().celsius();
  s.h = device().humidity();
  s.p = device().hpa();
  return s;
}

#else  // DHT22

inline DHT& device() {
  static DHT dev(PIN_DHT, DHT22);
  return dev;
}

inline const char* name() { return "dht22"; }
inline bool hasPressure() { return false; }

inline bool begin() {
  device().begin();
  return true;  // DHT22 没有握手，第一次读的结果才能说明接线是否正确
}

inline env::Sample read() {
  env::Sample s = env::emptySample();
  // force=true：调用方已经保证间隔 ≥2 秒，跳过库里的缓存
  if (!device().read(true)) return s;
  s.t = device().readTemperature();
  s.h = device().readHumidity();
  return s;
}

#endif

}  // namespace sensors
