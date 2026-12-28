#pragma once
// 模拟 Wire（TwoWire）。present 标记哪些地址只应答地址（扫描用）；devices 挂上模拟设备后，
// 写入的字节交给设备的 onWrite，requestFrom 读到的字节由设备的 onRead 给出。
#include <stddef.h>
#include <stdint.h>
#include <string.h>

// 测试里继承它，按收到的命令决定回什么
struct MockI2cDevice {
  virtual ~MockI2cDevice() {}
  // 主机写完一次（endTransmission）。返回 false 表示不应答
  virtual bool onWrite(const uint8_t* data, size_t len) {
    (void)data;
    (void)len;
    return true;
  }
  // 主机要读 len 个字节：写进 out，返回实际给出的字节数（0 表示不应答）
  virtual size_t onRead(uint8_t* out, size_t len) {
    (void)out;
    (void)len;
    return 0;
  }
};

class TwoWire {
 public:
  bool present[128] = {};
  MockI2cDevice* devices[128] = {};
  uint8_t current = 0;
  int transmissions = 0;
  int requests = 0;

  void begin() {}
#if defined(MOCK_ESP32_CORE)
  // ESP32 核心可以指定引脚和频率（0 表示默认 100 kHz）
  bool begin(int sda, int scl, uint32_t frequency = 0) {
    (void)sda;
    (void)scl;
    (void)frequency;
    return true;
  }
#endif
  void end() {}
  void beginTransmission(uint8_t address) {
    current = address;
    txLen_ = 0;
  }
  size_t write(uint8_t b) {
    if (txLen_ < sizeof(tx_)) tx_[txLen_++] = b;
    return 1;
  }
  uint8_t endTransmission(bool stop = true) {
    (void)stop;
    transmissions++;
    if (current < 128 && devices[current]) return devices[current]->onWrite(tx_, txLen_) ? 0 : 2;
    return current < 128 && present[current] ? 0 : 2;  // 2 = 地址没有应答
  }
  uint8_t requestFrom(uint8_t address, uint8_t len) {
    requests++;
    rxLen_ = rxPos_ = 0;
    if (address < 128 && devices[address]) {
      rxLen_ = devices[address]->onRead(rx_, len < sizeof(rx_) ? len : sizeof(rx_));
      if (rxLen_ > sizeof(rx_)) rxLen_ = sizeof(rx_);
    }
    return static_cast<uint8_t>(rxLen_);
  }
  int available() { return static_cast<int>(rxLen_ - rxPos_); }
  int read() { return rxPos_ < rxLen_ ? rx_[rxPos_++] : -1; }

 private:
  uint8_t tx_[32] = {};
  size_t txLen_ = 0;
  uint8_t rx_[32] = {};
  size_t rxLen_ = 0;
  size_t rxPos_ = 0;
};

static TwoWire Wire;
