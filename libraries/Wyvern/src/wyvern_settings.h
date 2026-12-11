#pragma once
// 掉电保存的设置：把一个结构体（校准值、阈值、模式……）存进 EEPROM 或 Flash，带魔数、版本号、长度和
// CRC32 校验。第一次上电、改了结构体、写到一半断电时都读不出有效数据，这时用默认值，不会读出乱码。
//
//   struct Config { int16_t servoTrim; uint16_t obstacleCm; };
//   const Config kDefaults = {0, 25};
//   wyvern::Settings<Config> settings(1);  // 1 是 Config 的版本号：增删、改字段后加 1，旧数据就不会被误读
//   Config cfg;
//   void setup() { settings.begin(); settings.load(cfg, kDefaults); }
//   void onTrimChanged() { cfg.servoTrim = 5; settings.save(cfg); }  // 内容没变时不写，省 Flash 寿命
//
// 存储位置（编译时按平台选）：
//   - ESP32：Preferences（NVS），命名空间 "wyvern"，键名默认 "cfg"
//   - AVR、Arduino Uno R4（Renesas）：EEPROM 库，从 address 开始，只改写变化的字节（R4 上是 Flash 模拟的数据区）
//   - ESP8266、RP2040（Earle Philhower 核心）：EEPROM 库（Flash 模拟），save 时 commit
//   - STM32（STM32duino）：EEPROM 库的缓冲接口，整页读改写一次，而不是每个字节擦写一次
//   - 其他平台（Arduino mbed 等）：begin() 返回 false，load 一律给默认值
//
// 结构体只放定长的成员（整数、浮点、char 数组），不要放指针或 String。记录按本机内存布局原样保存，
// 只在同一块板子上读回。
//
// 记录格式：魔数 "WYVS"（4 字节）、版本号（2 字节，小端）、长度（2 字节，小端）、数据、CRC32（4 字节，小端，
// 覆盖前面全部字节）。纯逻辑部分（crc32、encodeSettings、decodeSettings）不依赖 Arduino，可在电脑上测试。

#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace wyvern {

// CRC-32（IEEE 802.3，和 zlib、以太网相同）。逐位计算，不占查表的 1KB；crc 传上一段的结果可以分段算
inline uint32_t crc32(const void* data, size_t len, uint32_t crc = 0) {
  const uint8_t* p = static_cast<const uint8_t*>(data);
  crc = ~crc;
  while (len--) {
    crc ^= *p++;
    for (uint8_t k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
  }
  return ~crc;
}

enum class SettingsStatus : uint8_t {
  Ok,
  Empty,       // 没有存过（全是 0xFF 或 0x00），第一次上电时正常
  BadMagic,    // 这块地方存的是别的东西
  BadVersion,  // 结构体版本号对不上（固件改了设置格式）
  BadSize,     // 长度对不上
  BadCrc,      // 数据损坏，比如写到一半断电
  NoStorage,   // 这个平台没有可用的存储，或 begin() 没成功
};

inline const char* settingsStatusName(SettingsStatus s) {
  switch (s) {
    case SettingsStatus::Ok:
      return "ok";
    case SettingsStatus::Empty:
      return "empty";
    case SettingsStatus::BadMagic:
      return "bad-magic";
    case SettingsStatus::BadVersion:
      return "bad-version";
    case SettingsStatus::BadSize:
      return "bad-size";
    case SettingsStatus::BadCrc:
      return "bad-crc";
    case SettingsStatus::NoStorage:
      return "no-storage";
  }
  return "?";
}

const size_t kSettingsOverhead = 12;  // 头 8 字节 + CRC 4 字节

// 一条记录占多少字节
constexpr size_t settingsRecordSize(size_t payloadSize) { return payloadSize + kSettingsOverhead; }

namespace detail {
inline void putLe(uint8_t* p, uint32_t v, uint8_t bytes) {
  for (uint8_t i = 0; i < bytes; i++) p[i] = static_cast<uint8_t>(v >> (8u * i));
}
inline uint32_t getLe(const uint8_t* p, uint8_t bytes) {
  uint32_t v = 0;
  for (uint8_t i = 0; i < bytes; i++) v |= static_cast<uint32_t>(p[i]) << (8u * i);
  return v;
}
const uint8_t kSettingsMagic[4] = {'W', 'Y', 'V', 'S'};
}  // namespace detail

// 把 payload 编成一条记录写进 out（至少 settingsRecordSize(size) 字节），返回记录长度
inline size_t encodeSettings(uint16_t version, const void* payload, uint16_t size, uint8_t* out) {
  memcpy(out, detail::kSettingsMagic, 4);
  detail::putLe(out + 4, version, 2);
  detail::putLe(out + 6, size, 2);
  memcpy(out + 8, payload, size);
  detail::putLe(out + 8 + size, crc32(out, 8u + size), 4);
  return settingsRecordSize(size);
}

// 校验一条记录；通过时把数据拷进 payload，否则 payload 不动
inline SettingsStatus decodeSettings(const uint8_t* rec, size_t recLen, uint16_t version, void* payload,
                                     uint16_t size) {
  if (recLen < kSettingsOverhead) return SettingsStatus::BadSize;
  bool allFF = true, all00 = true;
  for (uint8_t i = 0; i < 8; i++) {
    allFF = allFF && rec[i] == 0xFF;
    all00 = all00 && rec[i] == 0x00;
  }
  if (allFF || all00) return SettingsStatus::Empty;
  if (memcmp(rec, detail::kSettingsMagic, 4) != 0) return SettingsStatus::BadMagic;
  if (detail::getLe(rec + 4, 2) != version) return SettingsStatus::BadVersion;
  if (detail::getLe(rec + 6, 2) != size || recLen < settingsRecordSize(size)) return SettingsStatus::BadSize;
  if (detail::getLe(rec + 8 + size, 4) != crc32(rec, 8u + size)) return SettingsStatus::BadCrc;
  memcpy(payload, rec + 8, size);
  return SettingsStatus::Ok;
}

}  // namespace wyvern

#if defined(ARDUINO)
#include <Arduino.h>

#if defined(ARDUINO_ARCH_ESP32)
#include <Preferences.h>
#define WYVERN_SETTINGS_NVS 1
#elif defined(ARDUINO_ARCH_AVR) || defined(ARDUINO_ARCH_RENESAS)
#include <EEPROM.h>
#define WYVERN_SETTINGS_EEPROM_AVR 1  // 读、update、length 三个接口两边相同
#elif defined(ARDUINO_ARCH_ESP8266) || (defined(ARDUINO_ARCH_RP2040) && !defined(ARDUINO_ARCH_MBED))
#include <EEPROM.h>
#define WYVERN_SETTINGS_EEPROM_COMMIT 1
#elif defined(ARDUINO_ARCH_STM32)
#include <EEPROM.h>
#define WYVERN_SETTINGS_EEPROM_STM32 1
#endif

namespace wyvern {

template <class T>
class Settings {
  static_assert(sizeof(T) <= 1024, "设置结构体太大（上限 1024 字节）");

 public:
  static const size_t kRecordSize = settingsRecordSize(sizeof(T));

  // version：T 的版本号；address：EEPROM 平台上的起始地址（多份设置时错开）；key：ESP32 上 NVS 的键名
  explicit Settings(uint16_t version, uint16_t address = 0, const char* key = "cfg")
      : version_(version), address_(address), key_(key) {}

  // ESP8266、RP2040 要先申请模拟 EEPROM 的大小：多份设置时用 eepromSize 给出总字节数（默认刚好放下这一份）
  bool begin(size_t eepromSize = 0) {
#if defined(WYVERN_SETTINGS_NVS)
    (void)eepromSize;
    ok_ = prefs_.begin("wyvern", false);
#elif defined(WYVERN_SETTINGS_EEPROM_COMMIT)
    size_t need = address_ + kRecordSize;
    EEPROM.begin(eepromSize > need ? eepromSize : need);
    ok_ = true;
#elif defined(WYVERN_SETTINGS_EEPROM_AVR) || defined(WYVERN_SETTINGS_EEPROM_STM32)
    (void)eepromSize;
    ok_ = static_cast<size_t>(address_) + kRecordSize <= EEPROM.length();
#else
    (void)eepromSize;
    ok_ = false;
#endif
    return ok_;
  }

  // 读出设置；读不到有效记录时 out = defaults。返回值说明原因（Ok 以外都已经用了默认值）
  SettingsStatus load(T& out, const T& defaults) {
    uint8_t rec[kRecordSize];
    status_ = readRecord(rec);
    if (status_ == SettingsStatus::Ok) status_ = decodeSettings(rec, kRecordSize, version_, &out, sizeof(T));
    if (status_ != SettingsStatus::Ok) out = defaults;
    return status_;
  }

  // 保存；和已存的内容完全相同时不写。成功（含无需写入）返回 true
  bool save(const T& value) {
    if (!ok_) return false;
    uint8_t rec[kRecordSize];
    encodeSettings(version_, &value, sizeof(T), rec);
    uint8_t old[kRecordSize];
    if (readRecord(old) == SettingsStatus::Ok && memcmp(rec, old, kRecordSize) == 0) return true;
    return writeRecord(rec);
  }

  // 清掉已存的记录，下次 load 得到默认值
  bool erase() {
    if (!ok_) return false;
#if defined(WYVERN_SETTINGS_NVS)
    return prefs_.remove(key_);
#else
    uint8_t blank[kRecordSize];
    memset(blank, 0xFF, sizeof(blank));
    return writeRecord(blank);
#endif
  }

  // 最近一次 load 的结果
  SettingsStatus status() const { return status_; }

 private:
  // 把存储里的原始字节读进 rec；Ok 表示读到了（是否有效由 decodeSettings 判断）
  SettingsStatus readRecord(uint8_t* rec) {
    if (!ok_) return SettingsStatus::NoStorage;
#if defined(WYVERN_SETTINGS_NVS)
    size_t n = prefs_.getBytesLength(key_);
    if (n == 0) return SettingsStatus::Empty;
    if (n != kRecordSize) return SettingsStatus::BadSize;
    return prefs_.getBytes(key_, rec, kRecordSize) == kRecordSize ? SettingsStatus::Ok : SettingsStatus::BadSize;
#elif defined(WYVERN_SETTINGS_EEPROM_AVR) || defined(WYVERN_SETTINGS_EEPROM_COMMIT) || \
    defined(WYVERN_SETTINGS_EEPROM_STM32)
    for (size_t i = 0; i < kRecordSize; i++) rec[i] = EEPROM.read(static_cast<int>(address_ + i));
    return SettingsStatus::Ok;
#else
    (void)rec;
    return SettingsStatus::NoStorage;
#endif
  }

  bool writeRecord(const uint8_t* rec) {
#if defined(WYVERN_SETTINGS_NVS)
    return prefs_.putBytes(key_, rec, kRecordSize) == kRecordSize;
#elif defined(WYVERN_SETTINGS_EEPROM_AVR)
    for (size_t i = 0; i < kRecordSize; i++) EEPROM.update(static_cast<int>(address_ + i), rec[i]);
    return true;
#elif defined(WYVERN_SETTINGS_EEPROM_COMMIT)
    for (size_t i = 0; i < kRecordSize; i++) EEPROM.write(static_cast<int>(address_ + i), rec[i]);
    return EEPROM.commit();
#elif defined(WYVERN_SETTINGS_EEPROM_STM32)
    eeprom_buffer_fill();
    for (size_t i = 0; i < kRecordSize; i++) eeprom_buffered_write_byte(static_cast<uint32_t>(address_ + i), rec[i]);
    eeprom_buffer_flush();
    return true;
#else
    (void)rec;
    return false;
#endif
  }

  uint16_t version_;
  uint16_t address_;
  const char* key_;
  bool ok_ = false;
  SettingsStatus status_ = SettingsStatus::NoStorage;
#if defined(WYVERN_SETTINGS_NVS)
  Preferences prefs_;
#endif
};

}  // namespace wyvern
#endif
