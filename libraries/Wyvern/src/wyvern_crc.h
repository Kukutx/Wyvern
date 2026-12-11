#pragma once
// 常用 CRC 校验：传感器、总线协议、存储记录各用各的参数，这里按用途给出名字，免得每个项目抄一份再抄错参数。
// 逐位计算，不用查表（省 Flash 和 RAM，AVR 上每字节几十微秒，传感器和串口协议的数据量足够快）。
// 最后一个参数传上一段的结果可以分段计算；不传时是各算法的初始值。纯逻辑，可在电脑上测试。
//
//   uint8_t raw[3];  // SHT3x / SHT4x 读回的温度：两字节数据 + 一字节 CRC
//   bool ok = wyvern::crc8Sensirion(raw, 2) == raw[2];
//   uint16_t c = wyvern::crc16Modbus(frame, len);  // Modbus RTU：低字节先发
//
// 校验值（输入 "123456789"）：crc8Smbus 0xF4，crc8Maxim 0xA1，crc8Sensirion 0xF7，crc16Modbus 0x4B37，
// crc16Ccitt 0x29B1，crc16Xmodem 0x31C3，crc32 0xCBF43926。

#include <stddef.h>
#include <stdint.h>

namespace wyvern {
namespace detail {

// 高位先移（不反射）：多项式按常规写法，如 0x31、0x1021
template <class T>
T crcMsbFirst(const void* data, size_t len, T crc, T poly) {
  const uint8_t* p = static_cast<const uint8_t*>(data);
  const T top = static_cast<T>(static_cast<T>(1) << (sizeof(T) * 8 - 1));
  while (len--) {
    crc = static_cast<T>(crc ^ static_cast<T>(static_cast<T>(*p++) << (sizeof(T) * 8 - 8)));
    for (uint8_t k = 0; k < 8; k++) {
      crc = (crc & top) ? static_cast<T>(static_cast<T>(crc << 1) ^ poly) : static_cast<T>(crc << 1);
    }
  }
  return crc;
}

// 低位先移（反射）：多项式按位反转后的写法，如 0x8C（= 0x31 反转）、0xA001（= 0x8005 反转）
template <class T>
T crcLsbFirst(const void* data, size_t len, T crc, T polyReflected) {
  const uint8_t* p = static_cast<const uint8_t*>(data);
  while (len--) {
    crc = static_cast<T>(crc ^ *p++);
    for (uint8_t k = 0; k < 8; k++) {
      crc = (crc & 1u) ? static_cast<T>(static_cast<T>(crc >> 1) ^ polyReflected) : static_cast<T>(crc >> 1);
    }
  }
  return crc;
}

}  // namespace detail

// CRC-8/SMBUS（多项式 0x07，初值 0）：SMBus 的 PEC、不少 I2C 传感器
inline uint8_t crc8Smbus(const void* data, size_t len, uint8_t crc = 0x00) {
  return detail::crcMsbFirst<uint8_t>(data, len, crc, 0x07);
}

// CRC-8/MAXIM（1-Wire，多项式 0x31 反射，初值 0）：DS18B20 的 ROM 编码和暂存器、其他 1-Wire 器件
inline uint8_t crc8Maxim(const void* data, size_t len, uint8_t crc = 0x00) {
  return detail::crcLsbFirst<uint8_t>(data, len, crc, 0x8C);
}

// Sensirion 的 CRC-8（多项式 0x31，初值 0xFF）：SHT3x、SHT4x、SCD4x、SGP 等，每两字节数据跟一字节 CRC
inline uint8_t crc8Sensirion(const void* data, size_t len, uint8_t crc = 0xFF) {
  return detail::crcMsbFirst<uint8_t>(data, len, crc, 0x31);
}

// CRC-16/MODBUS（多项式 0x8005 反射，初值 0xFFFF）：Modbus RTU 帧尾，低字节先发
inline uint16_t crc16Modbus(const void* data, size_t len, uint16_t crc = 0xFFFF) {
  return detail::crcLsbFirst<uint16_t>(data, len, crc, 0xA001);
}

// CRC-16/CCITT-FALSE（多项式 0x1021，初值 0xFFFF，也叫 CRC-16/IBM-3740）：很多自定义串口和无线协议
inline uint16_t crc16Ccitt(const void* data, size_t len, uint16_t crc = 0xFFFF) {
  return detail::crcMsbFirst<uint16_t>(data, len, crc, 0x1021);
}

// CRC-16/XMODEM（多项式 0x1021，初值 0）：XMODEM、YMODEM 文件传输
inline uint16_t crc16Xmodem(const void* data, size_t len, uint16_t crc = 0x0000) {
  return detail::crcMsbFirst<uint16_t>(data, len, crc, 0x1021);
}

// CRC-32（IEEE 802.3，和 zlib、以太网、PNG 相同）：Settings 的存储记录用它
inline uint32_t crc32(const void* data, size_t len, uint32_t crc = 0) {
  return ~detail::crcLsbFirst<uint32_t>(data, len, ~crc, 0xEDB88320u);
}

}  // namespace wyvern
