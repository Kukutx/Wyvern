#pragma once
// 模拟 EEPROM 库：AVR 的 read/write/update/length、ESP8266 / RP2040 的 begin/commit、STM32duino 的缓冲接口。
#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace mock {
struct EepromState {
  uint8_t data[4096];
  size_t length;   // AVR / STM32：芯片容量；ESP8266：begin() 申请的大小
  int byteWrites;  // 实际改写的字节数（看有没有多余的擦写）
  int commits;     // commit() / eeprom_buffer_flush() 次数
  bool buffering;  // STM32 缓冲区已装载
  uint8_t buffer[4096];
};
inline EepromState& eeprom() {
  static EepromState s;
  return s;
}
inline void resetEeprom(size_t length = 1024) {
  EepromState& e = eeprom();
  memset(&e, 0, sizeof(e));
  memset(e.data, 0xFF, sizeof(e.data));  // 新芯片 / 擦除后的 Flash 是 0xFF
  e.length = length;
}
}  // namespace mock

struct EEPROMClass {
  uint8_t read(int i) { return mock::eeprom().data[i]; }
  void write(int i, uint8_t v) {
    mock::EepromState& e = mock::eeprom();
    if (e.data[i] != v) e.byteWrites++;
    e.data[i] = v;
  }
  void update(int i, uint8_t v) {
    if (read(i) != v) write(i, v);
  }
  uint16_t length() { return static_cast<uint16_t>(mock::eeprom().length); }
  void begin(size_t size) { mock::eeprom().length = size; }
  bool commit() {
    mock::eeprom().commits++;
    return true;
  }
};
static EEPROMClass EEPROM __attribute__((unused));

// STM32duino 的缓冲接口：整页装入 RAM，改完一次写回
inline void eeprom_buffer_fill() {
  mock::EepromState& e = mock::eeprom();
  memcpy(e.buffer, e.data, sizeof(e.buffer));
  e.buffering = true;
}
inline void eeprom_buffered_write_byte(uint32_t pos, uint8_t v) { mock::eeprom().buffer[pos] = v; }
inline void eeprom_buffer_flush() {
  mock::EepromState& e = mock::eeprom();
  for (size_t i = 0; i < sizeof(e.data); i++) {
    if (e.data[i] != e.buffer[i]) e.byteWrites++;
  }
  memcpy(e.data, e.buffer, sizeof(e.data));
  e.buffering = false;
  e.commits++;
}
