#pragma once
// 模拟 Wire（TwoWire）：只实现扫描用到的接口，present 标记哪些地址会应答
#include <stdint.h>
#include <string.h>

class TwoWire {
 public:
  bool present[128] = {};
  uint8_t current = 0;
  int transmissions = 0;
  void begin() {}
  void end() {}
  void beginTransmission(uint8_t address) { current = address; }
  uint8_t endTransmission(bool stop = true) {
    (void)stop;
    transmissions++;
    return current < 128 && present[current] ? 0 : 2;  // 2 = 地址没有应答
  }
};

static TwoWire Wire;
