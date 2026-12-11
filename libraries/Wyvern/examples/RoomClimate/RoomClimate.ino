// 室内环境监测：温湿度（BME280、SHT4x、SHT3x 或 AHT20）加光照（BH1750），每 2 秒输出一行 JSON：
// 温度、湿度、气压（BME280 才有）、露点、绝对湿度、体感温度、照度，以及两个传感器是否正常。
// 接线：模块的 SDA、SCL 接开发板的 I2C 引脚，VCC 接 3.3 V，GND 接地；两个模块并在同一组 I2C 上。
// 开机按地址识别温湿度传感器：0x76 是 BME280（SDO 接高电平的模块在 0x77，改 bme 的地址），0x38 是 AHT20，
// 0x44 按 SHT4x 处理（SHT3x 也在 0x44、分辨不出，用它时把 kSensirionIsSht3x 改成 true）。
// 读不到的值输出 null，传感器拔掉再插上会自己恢复。
// 驱动都不阻塞：发出测量命令后 loop 照常运行，转换完成才去读，所以别的任务不会被拖慢。

#include <Wyvern.h>
#include <Wire.h>

const bool kSensirionIsSht3x = false;
const uint32_t kPeriodMs = 2000;

wyvern::Bme280 bme(0x76, kPeriodMs);
wyvern::Sht4x sht4x(0x44, wyvern::HumidityPrecision::High, kPeriodMs);
wyvern::Sht3x sht3x(0x44, wyvern::HumidityPrecision::High, kPeriodMs);
wyvern::Aht20 aht20(0x38, kPeriodMs);
wyvern::Bh1750 light(0x23, wyvern::Bh1750::Resolution::High, kPeriodMs);
wyvern::Every report(kPeriodMs);

enum class Climate : uint8_t { Sht4x, Sht3x, Aht20, Bme280 };
Climate climate = Climate::Sht4x;

struct Reading {
  float celsius;
  float humidity;
  float hpa;
  bool ok;
};

Reading updateClimate(uint32_t now) {
  switch (climate) {
    case Climate::Aht20:
      aht20.update(Wire, now);
      return Reading{aht20.celsius(), aht20.humidity(), NAN, aht20.ok()};
    case Climate::Sht3x:
      sht3x.update(Wire, now);
      return Reading{sht3x.celsius(), sht3x.humidity(), NAN, sht3x.ok()};
    case Climate::Bme280:
      bme.update(Wire, now);
      return Reading{bme.celsius(), bme.humidity(), bme.hpa(), bme.ok()};
    case Climate::Sht4x:
      break;
  }
  sht4x.update(Wire, now);
  return Reading{sht4x.celsius(), sht4x.humidity(), NAN, sht4x.ok()};
}

void setup() {
  Serial.begin(115200);
  Wire.begin();
  delay(50);  // AHT20 上电后约 40 ms 才应答
  const uint32_t now = static_cast<uint32_t>(millis());
  if (wyvern::i2cProbe(Wire, bme.address()) && bme.begin(Wire, now)) {
    climate = Climate::Bme280;
  } else if (wyvern::i2cProbe(Wire, 0x38)) {
    climate = Climate::Aht20;
    aht20.begin(Wire, now);
  } else if (kSensirionIsSht3x) {
    climate = Climate::Sht3x;
    sht3x.begin(Wire, now);
  } else {
    climate = Climate::Sht4x;
    sht4x.begin(Wire, now);
  }
  light.begin(Wire, now);
}

void loop() {
  const uint32_t now = static_cast<uint32_t>(millis());
  const Reading r = updateClimate(now);
  light.update(Wire, now);
  if (!report.due(now)) return;

  // 传感器故障时写 null，免得下游把旧值当成新值
  const float t = r.ok ? r.celsius : NAN;
  const float h = r.ok ? r.humidity : NAN;
  wyvern::JsonBuffer<192> j;
  j.beginObject();
  j.field("t", t, 1).field("rh", h, 1).field("hpa", r.ok ? r.hpa : NAN, 1);
  j.field("dew", wyvern::dewPointC(t, h), 1);
  j.field("ah", wyvern::absoluteHumidity(t, h), 1);
  j.field("feels", wyvern::heatIndexC(t, h), 1);
  j.field("lux", light.ok() ? light.lux() : NAN, 0);
  j.field("climate_ok", r.ok).field("light_ok", light.ok());
  j.end();
  // {"t":23.4,"rh":48.2,"hpa":1012.6,"dew":11.9,"ah":10.1,"feels":23.0,"lux":312,"climate_ok":true,"light_ok":true}
  if (j.ok()) Serial.println(j.c_str());
}
