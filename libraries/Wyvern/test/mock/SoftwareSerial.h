#pragma once
// AVR、ESP8266 核心自带的软件串口（示例编译用，不收不发）
#include "Arduino.h"

class SoftwareSerial : public Stream {
 public:
  SoftwareSerial(int rx, int tx) {
    (void)rx;
    (void)tx;
  }
  void begin(long) {}
  int available() override { return 0; }
  int read() override { return -1; }
  using Stream::write;
  size_t write(uint8_t) override { return 1; }
};
