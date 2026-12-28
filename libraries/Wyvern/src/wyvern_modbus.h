#pragma once
// Modbus RTU 主站：经 RS485 读写温湿度变送器、电能表、土壤传感器、继电器板这类从站设备。
// 不阻塞：发起请求后主循环照常运行，poll() 每轮调用，回复收齐并校验完、或者超时，返回一次 true。
//
//   wyvern::ModbusMaster<> bus(Serial1, 9600, 4);  // 串口、波特率（只用来算帧间隔）、RS485 模块的 DE/RE 脚
//   wyvern::Every every(2000);
//   void setup() { Serial1.begin(9600); bus.begin(); }
//   void loop() {
//     if (every.due(millis()) && !bus.busy()) bus.readInput(1, 0x0001, 2);  // 从站 1，输入寄存器 1 起读 2 个
//     if (bus.poll()) {
//       if (bus.ok()) show(bus.reg(0), bus.reg(1));
//       else Serial.println(wyvern::ModbusRtu::statusName(bus.status()));
//     }
//   }
//
// - 功能码：01 / 02 读线圈 / 离散输入，03 / 04 读保持 / 输入寄存器，05 写单个线圈，06 写单个寄存器，
//   16（0x10）写多个寄存器。
// - 同一时间只有一个请求，忙的时候发起新请求返回 false。从站地址 0 是广播：只能写，发完就算成功，从站不回复。
// - 模板参数 MaxRegs 是一次最多读写的寄存器个数（默认 16），缓冲区 9 + 2 × MaxRegs 字节；
//   读线圈 / 离散输入一次最多 16 × MaxRegs 个。
// - 串口由草图自己 begin()（波特率、校验位、ESP32 的引脚各不相同）。构造时给的波特率只用来算
//   3.5 个字符的帧间隔和发送时长。
// - 接了 DE 脚时，发送前拉高，flush() 等最后一个字节发完再拉低，这一段是阻塞的（9600 波特发 8 字节约 9 ms）；
//   自动切换收发的 RS485 模块不接 DE 脚（传 -1），发送完全不阻塞。
// - 寄存器按大端存（高字节先发）。32 位值占两个寄存器，高低字的先后各家设备不同，
//   u32()、i32()、f32() 的 lowWordFirst 按设备手册选（比如 PZEM-004T 低字在前）。
// - 回复开头的 0x00、0xFF 会跳过：有些 RS485 模块切换收发时会多出一个这样的字节，它们都不是合法的从站地址。
//
// ModbusRtu 是纯逻辑（不依赖 Arduino，电脑上测试）：组帧、逐字节收回复、校验、超时。

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "wyvern_crc.h"

namespace wyvern {

class ModbusRtu {
 public:
  enum Status : uint8_t {
    Idle,       // 还没有请求
    Pending,    // 请求已组好，等发送
    Waiting,    // 已发出，等回复
    Ok,         // 成功；读到的数据用 reg() / bitAt() 取
    Timeout,    // 超时没收齐（从站没接、地址不对、波特率或校验位不对）
    CrcError,   // 收齐了但 CRC 不对（干扰、接线、终端电阻）
    BadReply,   // 回复的地址、功能码、长度或回显和请求对不上
    Exception,  // 从站回了异常码，用 exceptionCode() 取
  };
  // 常见异常码
  static const uint8_t kIllegalFunction = 1;  // 不支持这个功能码
  static const uint8_t kIllegalAddress = 2;   // 寄存器地址不存在
  static const uint8_t kIllegalValue = 3;     // 数值或个数不合法
  static const uint8_t kDeviceFailure = 4;    // 从站内部故障
  static const uint8_t kBroadcast = 0;

  // buf 至少 9 + 2 × 一次最多读写的寄存器个数；timeoutMs 从发送完毕算起
  ModbusRtu(uint8_t* buf, uint8_t cap, uint16_t timeoutMs = 200) : buf_(buf), cap_(cap), timeoutMs_(timeoutMs) {}

  // 发起请求：只组帧，由调用方发送后调用 sent()。参数不合法、缓冲区放不下或正忙时返回 false，什么都不改。
  bool readCoils(uint8_t addr, uint16_t start, uint16_t count) { return readRequest(1, addr, start, count); }
  bool readDiscreteInputs(uint8_t addr, uint16_t start, uint16_t count) { return readRequest(2, addr, start, count); }
  bool readHolding(uint8_t addr, uint16_t start, uint16_t count) { return readRequest(3, addr, start, count); }
  bool readInput(uint8_t addr, uint16_t start, uint16_t count) { return readRequest(4, addr, start, count); }
  bool writeCoil(uint8_t addr, uint16_t coil, bool on) {
    return writeSingle(5, addr, coil, on ? static_cast<uint16_t>(0xFF00) : static_cast<uint16_t>(0));
  }
  bool writeRegister(uint8_t addr, uint16_t reg, uint16_t value) { return writeSingle(6, addr, reg, value); }
  bool writeRegisters(uint8_t addr, uint16_t start, const uint16_t* values, uint16_t count) {
    if (busy() || addr > 247 || values == nullptr || count == 0 || count > 123 ||
        static_cast<uint32_t>(start) + count > 0x10000u || 9u + 2u * count > cap_) {
      return false;
    }
    header(16, addr, start, count);
    buf_[6] = static_cast<uint8_t>(2u * count);
    for (uint16_t i = 0; i < count; i++) put16(buf_ + 7 + 2 * i, values[i]);
    memcpy(echo_, buf_ + 2, 4);
    seal(static_cast<uint8_t>(7 + 2 * count));
    return true;
  }

  // 要发送的帧（Pending 时有效）
  const uint8_t* frame() const { return buf_; }
  uint8_t frameLength() const { return status_ == Pending ? txLen_ : 0; }

  // 帧已发出。extraMs：调用时还没发完的部分要多久（不等 flush() 时传发送时长），算进超时
  void sent(uint32_t now, uint16_t extraMs = 0) {
    if (status_ != Pending) return;
    if (addr_ == kBroadcast) {
      finish(Ok);
      return;
    }
    status_ = Waiting;
    sentAt_ = now;
    waitMs_ = static_cast<uint32_t>(timeoutMs_) + extraMs;
    rxLen_ = 0;
    expect_ = 0;
  }

  // 收到的一个字节。不在等回复时忽略
  void feed(uint8_t b) {
    if (status_ != Waiting) return;
    if (rxLen_ == 0 && (b == 0x00 || b == 0xFF)) return;
    buf_[rxLen_++] = b;
    if (rxLen_ == 1) {
      if (b != addr_) finish(BadReply);
    } else if (rxLen_ == 2) {
      if (b == (fn_ | 0x80)) {
        expect_ = 5;
      } else if (b != fn_) {
        finish(BadReply);
      } else if (fn_ >= 5) {
        expect_ = 8;
      }
    } else if (rxLen_ == 3 && expect_ == 0) {
      if (b != dataBytes()) {
        finish(BadReply);
      } else {
        expect_ = static_cast<uint8_t>(5 + b);
      }
    }
    if (status_ == Waiting && expect_ != 0 && rxLen_ == expect_) complete();
  }

  // 每轮调用：检查超时。请求结束（成功或失败）后返回一次 true
  bool update(uint32_t now) {
    if (status_ == Waiting && now - sentAt_ >= waitMs_) finish(Timeout);
    bool d = done_;
    done_ = false;
    return d;
  }

  // 放弃当前请求（比如换了串口参数），回到 Idle
  void cancel() {
    status_ = Idle;
    done_ = false;
  }

  Status status() const { return status_; }
  bool busy() const { return status_ == Pending || status_ == Waiting; }
  bool ok() const { return status_ == Ok; }
  uint8_t exceptionCode() const { return status_ == Exception ? exception_ : 0; }
  uint8_t address() const { return addr_; }
  uint16_t timeoutMs() const { return timeoutMs_; }
  uint8_t function() const { return fn_; }
  // 读请求成功时读到的个数（寄存器或位）；写请求、未成功时为 0
  uint16_t count() const { return status_ == Ok && fn_ <= 4 && addr_ != kBroadcast ? qty_ : 0; }

  // 第 i 个寄存器（功能码 03 / 04 成功后有效，越界或没有数据时返回 0）
  uint16_t reg(uint16_t i) const {
    if (!hasRegs() || i >= qty_) return 0;
    return static_cast<uint16_t>((buf_[3 + 2 * i] << 8) | buf_[4 + 2 * i]);
  }
  int16_t i16(uint16_t i) const { return static_cast<int16_t>(reg(i)); }
  // 第 i、i + 1 两个寄存器拼成的 32 位值；lowWordFirst 为 true 时第 i 个是低 16 位
  uint32_t u32(uint16_t i, bool lowWordFirst = false) const {
    if (!hasRegs() || static_cast<uint32_t>(i) + 1 >= qty_) return 0;
    uint32_t a = reg(i), b = reg(static_cast<uint16_t>(i + 1));
    return lowWordFirst ? (b << 16) | a : (a << 16) | b;
  }
  int32_t i32(uint16_t i, bool lowWordFirst = false) const { return static_cast<int32_t>(u32(i, lowWordFirst)); }
  // IEEE 754 单精度浮点（电能表常用）
  float f32(uint16_t i, bool lowWordFirst = false) const {
    uint32_t u = u32(i, lowWordFirst);
    float f;
    memcpy(&f, &u, sizeof(f));
    return f;
  }
  // 第 i 个线圈 / 离散输入（功能码 01 / 02 成功后有效）。不叫 bit()：AVR 的 Arduino.h 把 bit 定义成了宏
  bool bitAt(uint16_t i) const {
    if (status_ != Ok || (fn_ != 1 && fn_ != 2) || i >= qty_) return false;
    return (buf_[3 + i / 8] >> (i % 8)) & 1u;
  }

  // 状态的英文短名，打日志用
  static const char* statusName(Status s) {
    switch (s) {
      case Idle:
        return "idle";
      case Pending:
        return "pending";
      case Waiting:
        return "waiting";
      case Ok:
        return "ok";
      case Timeout:
        return "timeout";
      case CrcError:
        return "crc error";
      case BadReply:
        return "bad reply";
      case Exception:
        return "exception";
    }
    return "?";
  }

 private:
  bool readRequest(uint8_t fn, uint8_t addr, uint16_t start, uint16_t count) {
    const bool bits = fn <= 2;
    const uint16_t maxCount = bits ? 2000 : 125;
    const uint16_t bytes = bits ? static_cast<uint16_t>((count + 7u) / 8u) : static_cast<uint16_t>(2u * count);
    if (busy() || addr == kBroadcast || addr > 247 || count == 0 || count > maxCount ||
        static_cast<uint32_t>(start) + count > 0x10000u || 5u + bytes > cap_ || cap_ < 8) {
      return false;
    }
    header(fn, addr, start, count);
    seal(6);
    return true;
  }

  bool writeSingle(uint8_t fn, uint8_t addr, uint16_t reg, uint16_t value) {
    if (busy() || addr > 247 || cap_ < 8) return false;
    header(fn, addr, reg, value);
    memcpy(echo_, buf_ + 2, 4);
    seal(6);
    return true;
  }

  // 帧头：地址、功能码、两个 16 位字段（起始地址，个数或数值）
  void header(uint8_t fn, uint8_t addr, uint16_t a, uint16_t b) {
    fn_ = fn;
    addr_ = addr;
    qty_ = (fn <= 4 || fn == 16) ? b : 0;
    buf_[0] = addr;
    buf_[1] = fn;
    put16(buf_ + 2, a);
    put16(buf_ + 4, b);
  }

  static void put16(uint8_t* p, uint16_t v) {
    p[0] = static_cast<uint8_t>(v >> 8);
    p[1] = static_cast<uint8_t>(v & 0xFFu);
  }

  // 补上 CRC（低字节在前），进入 Pending
  void seal(uint8_t len) {
    uint16_t c = crc16Modbus(buf_, len);
    buf_[len] = static_cast<uint8_t>(c & 0xFFu);
    buf_[len + 1] = static_cast<uint8_t>(c >> 8);
    txLen_ = static_cast<uint8_t>(len + 2);
    status_ = Pending;
    done_ = false;
    exception_ = 0;
  }

  // 读请求回复里数据部分的字节数
  uint8_t dataBytes() const { return static_cast<uint8_t>(fn_ <= 2 ? (qty_ + 7u) / 8u : 2u * qty_); }

  bool hasRegs() const { return status_ == Ok && (fn_ == 3 || fn_ == 4); }

  void complete() {
    uint16_t c = crc16Modbus(buf_, static_cast<size_t>(expect_ - 2));
    if (buf_[expect_ - 2] != static_cast<uint8_t>(c & 0xFFu) || buf_[expect_ - 1] != static_cast<uint8_t>(c >> 8)) {
      finish(CrcError);
    } else if (buf_[1] & 0x80) {
      exception_ = buf_[2];
      finish(Exception);
    } else if (fn_ >= 5 && memcmp(buf_ + 2, echo_, 4) != 0) {
      finish(BadReply);
    } else {
      finish(Ok);
    }
  }

  void finish(Status s) {
    status_ = s;
    done_ = true;
  }

  uint8_t* buf_;
  uint8_t cap_;
  uint16_t timeoutMs_;
  Status status_ = Idle;
  bool done_ = false;
  uint8_t addr_ = 0;
  uint8_t fn_ = 0;
  uint16_t qty_ = 0;
  uint8_t echo_[4] = {0, 0, 0, 0};
  uint8_t txLen_ = 0;
  uint8_t rxLen_ = 0;
  uint8_t expect_ = 0;
  uint8_t exception_ = 0;
  uint32_t sentAt_ = 0;
  uint32_t waitMs_ = 0;
};

}  // namespace wyvern

#if defined(ARDUINO)
#include <Arduino.h>

namespace wyvern {

template <uint8_t MaxRegs = 16>
class ModbusMaster : public ModbusRtu {
  static_assert(MaxRegs >= 1 && MaxRegs <= 123, "MaxRegs 取 1 到 123");

 public:
  // io：已经 begin() 过的串口（HardwareSerial、SoftwareSerial 等任何 Stream）；dePin 为 -1 表示不控制收发方向
  ModbusMaster(Stream& io, uint32_t baud, int dePin = -1, uint16_t timeoutMs = 200)
      : ModbusRtu(storage_, sizeof(storage_), timeoutMs), io_(io), baud_(baud == 0 ? 9600 : baud), de_(dePin) {
    // 3.5 个字符（按每字符 11 位算，覆盖带校验位或两个停止位的格式）；19200 波特以上规范定为 1.75 ms
    // 再加 1 ms：millis() 只有 1 ms 分辨率
    gapMs_ = static_cast<uint16_t>((baud_ > 19200 ? 2u : (38500u + baud_ - 1) / baud_) + 1u);
  }

  void begin() {
    if (de_ >= 0) {
      digitalWrite(static_cast<uint8_t>(de_), LOW);  // 先写电平再设输出，上电时不会先发一下
      pinMode(static_cast<uint8_t>(de_), OUTPUT);
    }
    quietSince_ = static_cast<uint32_t>(millis());
    holdMs_ = gapMs_;
  }

  // 每轮调用：到时间就发送、收字节、查超时。请求结束（成功或失败）后返回一次 true
  bool poll() {
    uint32_t now = static_cast<uint32_t>(millis());
    if (status() == Pending) {
      if (!queued_) {
        queued_ = true;
        queuedAt_ = now;
      }
      // 总线安静够了就发；一直有杂波（比如没接偏置电阻的空线）也不能永远等，等满超时照发
      if (now - quietSince_ >= holdMs_ || now - queuedAt_ >= static_cast<uint32_t>(timeoutMs()) + holdMs_) {
        transmit();
        now = static_cast<uint32_t>(millis());
      }
    } else {
      queued_ = false;
    }
    while (io_.available() > 0) {
      int c = io_.read();
      if (c < 0) break;
      quietSince_ = now;
      holdMs_ = gapMs_;
      feed(static_cast<uint8_t>(c));
    }
    return update(now);
  }

  int dePin() const { return de_; }

 private:
  void transmit() {
    queued_ = false;
    while (io_.available() > 0) io_.read();  // 上一轮迟到的字节不能混进这次的回复
    const uint8_t len = frameLength();
    const uint16_t txMs = static_cast<uint16_t>((11000u * len + baud_ - 1) / baud_ + 1);
    if (de_ >= 0) digitalWrite(static_cast<uint8_t>(de_), HIGH);
    io_.write(frame(), len);
    if (de_ >= 0) {
      io_.flush();
      digitalWrite(static_cast<uint8_t>(de_), LOW);
    }
    const uint16_t pending = de_ >= 0 ? 0 : txMs;
    const bool broadcast = address() == kBroadcast;
    quietSince_ = static_cast<uint32_t>(millis());
    // 广播没有回复，留 100 ms 给从站处理，再发下一帧
    holdMs_ = static_cast<uint16_t>(pending + (broadcast ? 100 : gapMs_));
    sent(quietSince_, pending);
  }

  uint8_t storage_[9 + 2 * MaxRegs];
  Stream& io_;
  uint32_t baud_;
  int de_;
  uint16_t gapMs_;
  uint16_t holdMs_ = 0;
  bool queued_ = false;
  uint32_t quietSince_ = 0;
  uint32_t queuedAt_ = 0;
};

}  // namespace wyvern
#endif
