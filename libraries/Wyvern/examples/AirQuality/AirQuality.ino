// 空气质量：SCD40 / SCD41 测二氧化碳浓度、温度、湿度，每 5 秒左右输出一行 JSON；超过 1000 ppm 亮板载灯提示通风。
// 同一组 I2C 上接了 BME280（0x76）时，用它的气压给 SCD4x 做压力补偿，读数更准，JSON 里也多一个 hpa。
// 接线：SCD4x 模块的 SDA、SCL 接开发板的 I2C 引脚，VCC 接 3.3 V（多数模块也能接 5 V，看模块说明），GND 接地。
// 分级按德国联邦环境署的室内 CO2 指导值：1000 ppm 以下没问题，1000～2000 该通风，2000 以上必须通风。
// 刚上电的几分钟读数会偏高，正常；传感器出厂开着自动自校准，要定期接触室外空气，见 wyvern_scd4x.h 的说明。
// 驱动不阻塞，初始化的几步也由 update() 推进，loop() 里还可以跑别的任务。

#include <Wyvern.h>
#include <Wire.h>

#ifdef LED_BUILTIN
const uint8_t kLedPin = LED_BUILTIN;
#else
const uint8_t kLedPin = 2;
#endif

wyvern::Scd4x co2;  // 周期测量，约 5 秒一次
wyvern::Bme280 bme(0x76, 5000);
bool haveBme = false;

const char* level(uint16_t ppm) {
  if (ppm < 1000) return "good";
  if (ppm < 2000) return "ventilate";
  return "poor";
}

void setup() {
  Serial.begin(115200);
  pinMode(kLedPin, OUTPUT);
  Wire.begin();
  const uint32_t now = static_cast<uint32_t>(millis());
  haveBme = wyvern::i2cProbe(Wire, bme.address()) && bme.begin(Wire, now);
  if (!co2.begin(Wire, now)) Serial.println("[co2] 没找到 SCD4x（地址 0x62），会继续重试");
}

void loop() {
  const uint32_t now = static_cast<uint32_t>(millis());
  if (haveBme && bme.update(Wire, now) && bme.ok()) co2.setAmbientPressure(bme.hpa());
  if (!co2.update(Wire, now)) return;

  digitalWrite(kLedPin, co2.ppm() >= 1000 ? HIGH : LOW);
  wyvern::JsonBuffer<160> j;
  j.beginObject();
  j.field("co2", static_cast<uint32_t>(co2.ppm())).field("level", level(co2.ppm()));
  j.field("t", co2.celsius(), 1).field("rh", co2.humidity(), 1);
  if (haveBme) j.field("hpa", bme.ok() ? bme.hpa() : NAN, 1);
  j.field("errors", co2.errors());
  j.end();
  // {"co2":742,"level":"good","t":23.1,"rh":45.6,"hpa":1008.2,"errors":0}
  if (j.ok()) Serial.println(j.c_str());
}
