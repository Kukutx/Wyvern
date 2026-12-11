// I2C 扫描：开机先恢复可能卡住的总线，再每 5 秒列出总线上应答的设备地址。
// 接上传感器后看不到地址时，先查接线、供电和上拉电阻（多数模块板上自带 4.7k~10k）。
// 常见地址：0x27 / 0x3F LCD1602 转接板，0x3C OLED，0x44 SHT3x，0x68 MPU6050 / DS3231，0x76 / 0x77 BME280。

#include <Wyvern.h>
#include <Wire.h>

#if defined(PIN_WIRE_SDA)
const uint8_t kSdaPin = PIN_WIRE_SDA, kSclPin = PIN_WIRE_SCL;
#else
const uint8_t kSdaPin = SDA, kSclPin = SCL;
#endif

wyvern::Every scan(5000);

void setup() {
  Serial.begin(115200);
  if (!wyvern::i2cRecoverBus(kSdaPin, kSclPin)) {
    Serial.println("[i2c] 总线恢复失败：SCL 或 SDA 一直是低电平，检查接线和上拉");
  }
  Wire.begin();
}

void loop() {
  if (!scan.due(millis())) return;
  uint8_t found[16];
  uint8_t n = wyvern::i2cScan(Wire, found, sizeof(found));
  Serial.print("[i2c] 找到 ");
  Serial.print(n);
  Serial.print(" 个设备");
  for (uint8_t i = 0; i < n && i < sizeof(found); i++) {
    Serial.print(i == 0 ? "：0x" : ", 0x");
    if (found[i] < 0x10) Serial.print('0');
    Serial.print(found[i], HEX);
  }
  Serial.println();
}
