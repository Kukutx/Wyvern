// 精密电压表：ADS1115 四路单端输入，每 0.5 秒输出一行 JSON（单位伏），再附上 Ain0 这段时间的平均值和噪声（标准差）。
// 比开发板自带的 ADC 准得多：16 位、内部基准，不受供电电压波动影响，适合量电池电压、桥式传感器、电位器。
// 接线：模块的 SDA、SCL 接开发板的 I2C 引脚，VDD 接 3.3 V，GND 接地，ADDR 接 GND（地址 0x48）；被测电压接 A0～A3。
// 量程选 ±4.096 V：3.3 V 供电时输入不能超过 3.6 V（VDD + 0.3 V）。要量更高的电压，先用电阻分压，再把读数乘回去。

#include <Wyvern.h>
#include <Wire.h>

using Adc = wyvern::Ads1115;

Adc adc(0x48, Adc::Range::V4_096, Adc::Rate::Sps128, 100);  // 每 100 ms 把四路各转换一次
wyvern::Every report(500);
wyvern::RunningStats ain0;

const Adc::Input kInputs[] = {Adc::Input::Ain0, Adc::Input::Ain1, Adc::Input::Ain2, Adc::Input::Ain3};
const char* const kNames[] = {"a0", "a1", "a2", "a3"};

void setup() {
  Serial.begin(115200);
  Wire.begin();
  adc.clearInputs();
  for (Adc::Input in : kInputs) adc.useInput(in);
  if (!adc.begin(Wire, static_cast<uint32_t>(millis()))) Serial.println("[adc] 没找到 ADS1115（地址 0x48）");
}

void loop() {
  const uint32_t now = static_cast<uint32_t>(millis());
  if (adc.update(Wire, now)) ain0.add(adc.volts(Adc::Input::Ain0));
  if (!report.due(now)) return;

  wyvern::JsonBuffer<192> j;
  j.beginObject();
  for (uint8_t i = 0; i < 4; i++) j.field(kNames[i], adc.ok() ? adc.volts(kInputs[i]) : NAN, 4);
  j.field("a0_mean", ain0.count() > 0 ? ain0.mean() : NAN, 5);
  j.field("a0_noise_mv", ain0.count() > 1 ? ain0.stddev() * 1000.0f : NAN, 3);
  j.end();
  // {"a0":1.2346,"a1":0.0003,"a2":3.2991,"a3":0.5012,"a0_mean":1.23458,"a0_noise_mv":0.081}
  if (j.ok()) Serial.println(j.c_str());
  ain0.reset();
}
