// 功率计：INA219 每 100 ms 读一次电压和电流，累计用电量（mWh）和电荷量（mAh），每秒输出一行 JSON。
// 用来测电池续航、电机堵转电流、待机功耗。
// 接线：INA219 模块串在电源正极和负载之间（电源正极 → VIN+，VIN- → 负载正极），模块 GND 和电源负极、
// 开发板 GND 接在一起；SDA、SCL 接开发板的 I2C 引脚，VCC 接 3.3 V。
// 常见模块的采样电阻是 0.1 Ω（R100），量程 ±320 mV 时最大 3.2 A；换了电阻就改 kShuntOhms。
// 发串口命令 reset 把累计值清零。

#include <Wyvern.h>
#include <Wire.h>

const float kShuntOhms = 0.1f;

wyvern::Ina219 meter(0x40, kShuntOhms, wyvern::Ina219::Range::Shunt320mV, 4, 100);  // 每次转换平均 4 次
wyvern::Every report(1000);
wyvern::RunningStats current;  // 最近一秒的电流
wyvern::LineReader<16> line;

float energyMilliwattHours = 0;
float chargeMilliampHours = 0;
uint32_t lastSampleMs = 0;
bool haveSample = false;

void setup() {
  Serial.begin(115200);
  Wire.begin();
  if (!meter.begin(Wire, static_cast<uint32_t>(millis()))) Serial.println("[power] 没找到 INA219（地址 0x40）");
}

void loop() {
  const uint32_t now = static_cast<uint32_t>(millis());
  while (Serial.available() > 0) {
    if (line.feed(static_cast<char>(Serial.read())) && strcmp(line.line(), "reset") == 0) {
      energyMilliwattHours = chargeMilliampHours = 0;
      Serial.println("[power] 累计值已清零");
    }
  }

  if (meter.update(Wire, now)) {
    // 按两次读数之间的时间积分（矩形法）；中间断过就从这次重新开始
    if (haveSample && meter.ok()) {
      const float hours = static_cast<float>(now - lastSampleMs) / 3600000.0f;
      energyMilliwattHours += meter.milliwatts() * hours;
      chargeMilliampHours += meter.milliamps() * hours;
    }
    lastSampleMs = now;
    haveSample = true;
    current.add(meter.milliamps());
  }
  if (!report.due(now)) return;

  wyvern::JsonBuffer<192> j;
  j.beginObject();
  j.field("v", meter.ok() ? meter.busVolts() : NAN, 3);
  j.field("ma", current.count() > 0 ? current.mean() : NAN, 1);
  j.field("ma_max", current.count() > 0 ? current.highest() : NAN, 1);
  j.field("mw", meter.ok() ? meter.milliwatts() : NAN, 0);
  j.field("mwh", energyMilliwattHours, 2).field("mah", chargeMilliampHours, 2);
  j.field("over", meter.saturated()).field("ok", meter.ok());
  j.end();
  // {"v":4.987,"ma":182.4,"ma_max":240.1,"mw":910,"mwh":12.31,"mah":2.47,"over":false,"ok":true}
  if (j.ok()) Serial.println(j.c_str());
  current.reset();
}
