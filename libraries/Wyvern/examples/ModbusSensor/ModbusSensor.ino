// RS485 温湿度变送器（XY-MD02 这一类，Modbus RTU，9600 8N1，从站地址 1）：每 2 秒读一次温度和湿度。
//
// 接线：串口 TX → RS485 模块的 DI，RX ← RO；DE 和 RE 短接后接 kDePin（自动切换收发的模块不接，kDePin 改成 -1）。
// 模块的 A、B 接变送器的 A、B，变送器另接 5～30 V 电源，地线和开发板共地。
// 寄存器：输入寄存器（功能码 04）1 号是温度 × 10（有符号），2 号是湿度 × 10。
// 别的设备按手册改 kSlave、kFirstReg 和下面的换算；多个从站时轮流请求，每次等 poll() 返回 true 再发下一个。
#include <Wyvern.h>

const uint8_t kSlave = 1;
const uint16_t kFirstReg = 1;
const uint32_t kBaud = 9600;

#if defined(ARDUINO_ARCH_AVR) || defined(ARDUINO_ARCH_ESP8266)
// Uno 唯一的硬件串口接着电脑，ESP8266 的 Serial1 只能发不能收：用软件串口，9600 波特没问题
#include <SoftwareSerial.h>
#if defined(ARDUINO_ARCH_ESP8266)
SoftwareSerial rs485(14, 12);  // RX = D5，TX = D6
const int kDePin = 5;          // D1
#else
SoftwareSerial rs485(8, 9);  // RX、TX
const int kDePin = 7;
#endif
#elif defined(ARDUINO_ARCH_ESP32)
// UART1 各型号都有（C3、S2 没有 Serial2），引脚在 setup() 里指定
HardwareSerial& rs485 = Serial1;
#if defined(CONFIG_IDF_TARGET_ESP32)
const int kRxPin = 16, kTxPin = 17, kDePin = 4;
#else
const int kRxPin = 6, kTxPin = 7, kDePin = 10;  // C3、S3 等：16、17 可能接着闪存
#endif
#elif defined(ARDUINO_ARCH_STM32)
// USART2：RX = PA3，TX = PA2。STM32duino 3.x 起硬件串口类叫 Uart，2.x 叫 HardwareSerial
#if STM32_CORE_VERSION_MAJOR >= 3
Uart rs485(PA3, PA2);
#else
HardwareSerial rs485(PA3, PA2);
#endif
const int kDePin = PB12;
#else
// Uno R4、Pico 等：Serial 是 USB，Serial1 是引脚上的串口（Uno R4 的 0、1 号脚，Pico 的 GP1、GP0）
auto& rs485 = Serial1;
const int kDePin = 2;
#endif

wyvern::ModbusMaster<4> bus(rs485, kBaud, kDePin);
wyvern::Every every(2000);
uint16_t failures = 0;

void setup() {
  Serial.begin(115200);
#if defined(ARDUINO_ARCH_ESP32)
  rs485.begin(kBaud, SERIAL_8N1, kRxPin, kTxPin);
#else
  rs485.begin(kBaud);
#endif
  bus.begin();
  Serial.println(F("[modbus] 每 2 秒读一次 RS485 温湿度变送器"));
}

void loop() {
  if (every.due(millis()) && !bus.busy()) bus.readInput(kSlave, kFirstReg, 2);

  if (bus.poll()) {
    if (bus.ok()) {
      char t[12], h[12];
      wyvern::formatFixed(t, sizeof(t), bus.i16(0) / 10.0, 1);
      wyvern::formatFixed(h, sizeof(h), bus.reg(1) / 10.0, 1);
      Serial.print(F("[modbus] 温度 "));
      Serial.print(t);
      Serial.print(F(" ℃，湿度 "));
      Serial.print(h);
      Serial.println(F(" %"));
    } else {
      failures++;
      Serial.print(F("[modbus] 读取失败（"));
      Serial.print(wyvern::ModbusRtu::statusName(bus.status()));
      if (bus.status() == wyvern::ModbusRtu::Exception) {
        Serial.print(F("，异常码 "));
        Serial.print(bus.exceptionCode());
      }
      Serial.print(F("），累计 "));
      Serial.println(failures);
    }
  }
}
