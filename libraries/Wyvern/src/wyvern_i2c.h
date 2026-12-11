#pragma once
// I2C 工具：读写设备的小函数、按周期测量的传感器的公共流程（I2cSensor），总线卡死时恢复，扫描设备地址。
//
//   void setup() {
//     if (!wyvern::i2cRecoverBus(SDA, SCL)) Serial.println("[i2c] 总线恢复失败，检查接线和上拉");
//     Wire.begin();
//     uint8_t found[8];
//     uint8_t n = wyvern::i2cScan(Wire, found, sizeof(found));
//     uint16_t config;
//     if (wyvern::i2cReadReg16(Wire, 0x40, 0x00, config)) Serial.println(config, HEX);
//   }
//
// - 读写函数、i2cScan 和 I2cSensor 都是模板：传 Wire、Wire1 或任何有 beginTransmission / write /
//   endTransmission / requestFrom / available / read 的对象。本头文件不包含 Wire.h，不用 I2C 的草图
//   不会因此多编译 Wire 库；电脑上测试时传一个模拟总线。
// - 卡死的原因：主控在一次读的中途复位（重新上电、看门狗、烧录），从机还在等时钟，一直把 SDA 拉低。
//   这时 Wire 的所有操作都会失败或超时，从机本身不复位就不会好。
// - i2cRecoverBus() 按 I2C 规范的做法：在 SCL 上最多打 9 个时钟让从机把剩下的位送完，SDA 释放后
//   再发一个 STOP。要在 Wire.begin() 之前调用（或先 Wire.end()），因为它直接操作这两个引脚。
//   引脚按开漏方式驱动：拉低时输出低电平，释放时切回带上拉的输入，不会把总线推高。
//
// I2cSensor 是按周期测量的传感器驱动的公共流程：初始化 → 发测量命令 → 等转换 → 读结果，一步一步推进，不阻塞。
// wyvern_humidity.h、wyvern_bme280.h、wyvern_bh1750.h、wyvern_ina219.h 里的驱动都继承它，用法都一样：
//
//   wyvern::Sht4x sht;
//   void setup() { Wire.begin(); sht.begin(Wire, millis()); }
//   void loop() {
//     if (sht.update(Wire, millis())) Serial.println(sht.celsius());
//     if (!sht.ok()) { /* 没接、掉线或连续读错 */ }
//   }
//
// - update() 每轮 loop 调用，一次最多做一步总线操作（几百微秒），读到新数据的那一轮返回 true。
//   测量按周期进行，周期从发命令的时刻算起，不会因为等转换越拖越长。
// - begin() 可以不调用：update() 第一次就会初始化。设备没接或初始化失败时，每个周期重试一次；
//   连续失败 3 次（不应答、校验错、一直忙）后重新初始化，传感器断电重启后会自己恢复。
// - 读失败时数值保持上一次的，ok() 变成 false；errors() 是累计失败次数，可以放进状态报告。
// - 深度睡眠唤醒后测一次就睡这类用法：begin() 之后调用 measureNow(sensor, Wire)，阻塞到读完（BME280
//   单倍过采样约 10 ms），返回是否读到。
// - 自己写驱动：继承 I2cSensor<自己的类>，构造时传地址和周期，再实现下面四个函数，初始化、周期测量、
//   等转换、失败重试和掉线重连都不用再写。这四个函数可以是 private，加一行 friend class wyvern::I2cSensor<自己的类>;
//
//   template <class W> bool init(W& wire, uint16_t& settleMs);  // 复位、写配置；settleMs 是到第一次测量要等多久
//   template <class W> bool start(W& wire);                     // 发测量命令
//   uint16_t conversionMs() const;                              // 发命令后多久能读
//   template <class W> SensorRead read(W& wire);                // 读结果、校验、换算
//
// - 初始化要分几步、每步之间要等（比如 SCD4x 停止测量后要等 500 ms）：init() 改为返回 SensorRead，
//   Busy 表示这一步做完了、settleMs 后再调用一次，Done 表示全部完成，Failed 下个周期从头再来。
//   做到第几步用 initStep() / setInitStep() 记，begin() 和失败后基类会清零。
// - read() 返回 Busy 时基类默认每 5 ms 再读一次，最多 10 次。设备要等得更久，或者一次读要分几步
//   （先问数据好了没有、再读数据），在构造函数里调用 setBusyRetry(间隔, 次数)。
// - 传感器按自己的节拍出数据（SCD4x）：调用 setPeriodFromRead(true)，周期改为从拿到数据的时刻算起，
//   每次和传感器重新对齐，两边时钟有偏差也不会越差越多；setMinPeriod() 限制 setPeriod() 的下限。

#include <stddef.h>
#include <stdint.h>

namespace wyvern {

// 设备是否应答这个地址
template <class TwoWireT>
bool i2cProbe(TwoWireT& wire, uint8_t address) {
  wire.beginTransmission(address);
  return wire.endTransmission() == 0;
}

// 写 len 个字节（一次传输，结尾发 STOP）。地址和每个字节都应答才返回 true
template <class TwoWireT>
bool i2cWrite(TwoWireT& wire, uint8_t address, const uint8_t* data, uint8_t len) {
  wire.beginTransmission(address);
  for (uint8_t i = 0; i < len; i++) wire.write(data[i]);
  return wire.endTransmission() == 0;
}

// 读 len 个字节。设备给的字节数不对时返回 false，多出来的字节读掉丢弃
template <class TwoWireT>
bool i2cRead(TwoWireT& wire, uint8_t address, uint8_t* buf, uint8_t len) {
  const size_t got = static_cast<size_t>(wire.requestFrom(address, len));
  uint8_t n = 0;
  while (wire.available() > 0) {
    const int b = wire.read();
    if (n < len && b >= 0) buf[n++] = static_cast<uint8_t>(b);
  }
  return got == len && n == len;
}

// 从寄存器 reg 起连续读 len 个字节（先写寄存器地址，再读）。BME280 这类地址自动递增的芯片一次读完一组寄存器
template <class TwoWireT>
bool i2cReadRegs(TwoWireT& wire, uint8_t address, uint8_t reg, uint8_t* buf, uint8_t len) {
  return i2cWrite(wire, address, &reg, 1) && i2cRead(wire, address, buf, len);
}

template <class TwoWireT>
bool i2cWriteReg8(TwoWireT& wire, uint8_t address, uint8_t reg, uint8_t value) {
  const uint8_t b[2] = {reg, value};
  return i2cWrite(wire, address, b, 2);
}

// 16 位寄存器（高字节在前，INA219、INA226 等）
template <class TwoWireT>
bool i2cReadReg16(TwoWireT& wire, uint8_t address, uint8_t reg, uint16_t& value) {
  uint8_t b[2];
  if (!i2cReadRegs(wire, address, reg, b, 2)) return false;
  value = static_cast<uint16_t>((b[0] << 8) | b[1]);
  return true;
}

template <class TwoWireT>
bool i2cWriteReg16(TwoWireT& wire, uint8_t address, uint8_t reg, uint16_t value) {
  const uint8_t b[3] = {reg, static_cast<uint8_t>(value >> 8), static_cast<uint8_t>(value)};
  return i2cWrite(wire, address, b, 3);
}

// 扫描 7 位地址 0x08~0x77（0x00~0x07、0x78~0x7F 是保留地址），应答的地址按从小到大写进 found，
// 最多写 capacity 个；返回应答的设备总数（可能比 capacity 多）
template <class TwoWireT>
uint8_t i2cScan(TwoWireT& wire, uint8_t* found = nullptr, uint8_t capacity = 0) {
  uint8_t count = 0;
  for (uint8_t address = 0x08; address <= 0x77; address++) {
    if (i2cProbe(wire, address)) {
      if (found && count < capacity) found[count] = address;
      count++;
    }
  }
  return count;
}

// 驱动读结果的三种情况：读到了、设备还在转换（过几毫秒再读）、失败（不应答或校验错）
enum class SensorRead : uint8_t { Done, Busy, Failed };

namespace detail {
// init() 可以返回 bool（一步完成）或 SensorRead（分几步）
inline SensorRead asSensorRead(bool ok) { return ok ? SensorRead::Done : SensorRead::Failed; }
inline SensorRead asSensorRead(SensorRead r) { return r; }

// I2cSensor 里和设备类型无关的状态和计时。放在非模板类里，程序用了几种传感器也只编译出一份
struct SensorCore {
  enum class Phase : uint8_t { Init, Idle, Converting };
  enum : uint8_t { kFailLimit = 3 };

  SensorCore(uint8_t addr, uint32_t periodMs) : address(addr), period(periodMs) {}

  bool due(uint32_t now) const { return now - since >= wait; }
  bool ok() const { return hasReading && consecutive < kFailLimit; }

  void setWait(uint32_t from, uint32_t ms) {
    since = from;
    wait = ms;
  }
  void setPeriod(uint32_t ms) { period = ms < minPeriod ? minPeriod : ms; }
  void startNow() {
    if (phase == Phase::Idle && !settling) wait = 1;
  }
  void requestInit() {
    if (phase == Phase::Converting) {
      initPending = true;
    } else if (phase == Phase::Idle) {
      phase = Phase::Init;
      wait = 1;
    }
  }

  // init() 的结果：Done 进入空闲（等 settle 后测量），Busy 等 settle 后做下一步，Failed 一个周期后重试
  bool initDone(SensorRead r, uint16_t settle, uint32_t now) {
    initPending = false;
    if (r != SensorRead::Busy) initStep = 0;
    if (r == SensorRead::Failed) {
      phase = Phase::Init;
      countFailure();
      setWait(now, period);
      return false;
    }
    phase = r == SensorRead::Done ? Phase::Idle : Phase::Init;
    settling = r == SensorRead::Done;
    setWait(now, settle);
    return true;
  }

  // start() 的结果；成功时由调用方按 conversionMs() 设等待时间
  bool started(bool sent, uint32_t now) {
    settling = false;
    if (!sent) {
      fail(now);
      return false;
    }
    phase = Phase::Converting;
    startedAt = now;
    busyTries = 0;
    return true;
  }

  // read() 的结果，读到新数据时返回 true
  bool readDone(SensorRead r, uint32_t now) {
    if (r == SensorRead::Busy && busyTries < busyLimit) {
      busyTries++;
      setWait(now, busyRetryMs);
      return false;
    }
    if (r != SensorRead::Done) {
      fail(now);
      return false;
    }
    phase = Phase::Idle;
    consecutive = 0;
    hasReading = true;
    if (initPending) {
      initPending = false;
      phase = Phase::Init;
      setWait(now, 1);
      return true;
    }
    // 下一次从这次发命令起满一个周期；按自己节拍出数据的设备从拿到数据起算
    setWait(periodFromRead ? now : startedAt, period);
    return true;
  }

  void countFailure() {
    if (errors != 0xFFFFFFFFUL) errors++;
    if (consecutive != 0xFF) consecutive++;
  }

  void fail(uint32_t now) {
    countFailure();
    phase = consecutive >= kFailLimit || initPending ? Phase::Init : Phase::Idle;
    initPending = false;
    setWait(now, period);
  }

  uint8_t address;
  Phase phase = Phase::Init;
  uint8_t consecutive = 0;
  uint8_t busyTries = 0;
  bool hasReading = false;
  bool initPending = false;     // 测量结束后重新初始化
  bool periodFromRead = false;  // 周期从拿到数据时算起
  bool settling = false;        // 初始化完成后的稳定时间
  uint8_t initStep = 0;
  uint8_t busyLimit = 10;
  uint16_t busyRetryMs = 5;
  uint16_t minPeriod = 0;
  uint32_t period;
  uint32_t since = 0;
  uint32_t wait = 0;
  uint32_t startedAt = 0;
  uint32_t errors = 0;
};

}  // namespace detail

// 按周期测量的 I2C 传感器驱动的公共流程，用法和自己写驱动的方法见本文件开头
template <class Derived>
class I2cSensor {
 public:
  // 立即初始化一次（分步初始化的驱动只做第一步，其余由 update() 推进），返回设备是否应答。
  // 失败时 update() 会继续按周期重试
  template <class TwoWireT>
  bool begin(TwoWireT& wire, uint32_t now = 0) {
    core_.initStep = 0;
    return tryInit(wire, now);
  }

  // 每轮 loop 调用，读到新数据的那一轮返回 true
  template <class TwoWireT>
  bool update(TwoWireT& wire, uint32_t now) {
    if (!core_.due(now)) return false;
    switch (core_.phase) {
      case Phase::Init:
        tryInit(wire, now);
        return false;
      case Phase::Idle:
        if (core_.started(self().start(wire), now)) core_.setWait(now, self().conversionMs());
        return false;
      case Phase::Converting:
        break;
    }
    return core_.readDone(self().read(wire), now);
  }

  // 有过读数，且最近没有连续失败 3 次
  bool ok() const { return core_.ok(); }
  // 累计失败次数（初始化、发命令、读结果）
  uint32_t errors() const { return core_.errors; }
  uint8_t consecutiveErrors() const { return core_.consecutive; }
  uint8_t address() const { return core_.address; }
  uint32_t period() const { return core_.period; }
  // 下一次 update() 立即开始测量，不等周期。正在初始化、初始化后的稳定时间里、正在测量时不影响；
  // 和上一次总线操作至少隔 1 ms
  void startNow() { core_.startNow(); }

  // 改测量周期，下一次测量起生效。不会短于驱动规定的下限（比如 SCD4x 不能比传感器的节拍短）
  void setPeriod(uint32_t ms) { core_.setPeriod(ms); }

 protected:
  I2cSensor(uint8_t address, uint32_t periodMs) : core_(address, periodMs) {}

  // 配置变了（比如 BH1750 改测量时间），重新初始化。正在测量时等这次测量结束（读到或失败）再初始化；
  // 本来就在等着初始化（比如失败后等重试）时不提前；否则下一次 update() 就初始化，和上一次总线操作
  // 至少隔 1 ms（SCD4x 这类设备执行一条命令要 1 ms，期间发下一条会被拒绝）
  void requestInit() { core_.requestInit(); }

  // read() 返回 Busy 后隔多久再读、最多再读几次（默认 5 ms、10 次）
  void setBusyRetry(uint16_t retryMs, uint8_t limit) {
    core_.busyRetryMs = retryMs;
    core_.busyLimit = limit;
  }
  // 周期从拿到数据的时刻算起（默认从发命令的时刻）
  void setPeriodFromRead(bool on) { core_.periodFromRead = on; }
  void setMinPeriod(uint16_t ms) {
    core_.minPeriod = ms;
    core_.setPeriod(core_.period);
  }
  // 分步初始化做到第几步：begin()、初始化失败或完成后为 0
  uint8_t initStep() const { return core_.initStep; }
  void setInitStep(uint8_t step) { core_.initStep = step; }

 private:
  using Phase = detail::SensorCore::Phase;

  Derived& self() { return *static_cast<Derived*>(this); }

  template <class TwoWireT>
  bool tryInit(TwoWireT& wire, uint32_t now) {
    uint16_t settle = 0;
    const SensorRead r = detail::asSensorRead(self().init(wire, settle));  // 先算完：init() 会写 settle
    return core_.initDone(r, settle, now);
  }

  detail::SensorCore core_;
};

}  // namespace wyvern

#if defined(ARDUINO)
#include <Arduino.h>

namespace wyvern {

// 同步测一次：立即开始一次测量，等转换完读回，期间阻塞（每毫秒查一次）。深度睡眠唤醒后测一次就睡、或者本来
// 就隔几秒才读一次、不在乎卡十几毫秒的程序用；读数照常从驱动的取值函数拿。返回是否读到（失败或超时为 false）
template <class Sensor, class TwoWireT>
bool measureNow(Sensor& sensor, TwoWireT& wire, uint32_t timeoutMs = 1000) {
  sensor.startNow();
  const uint32_t errors = sensor.errors();
  const uint32_t start = millis();
  do {
    if (sensor.update(wire, static_cast<uint32_t>(millis()))) return true;
    if (sensor.errors() != errors) return false;
    delay(1);
  } while (static_cast<uint32_t>(millis()) - start < timeoutMs);
  return false;
}
namespace detail {

inline void i2cDriveLow(uint8_t pin) {
  digitalWrite(pin, LOW);  // 先写低再切输出：AVR 上同时关掉上拉，切换时不会先输出一下高电平
  pinMode(pin, OUTPUT);
}

inline void i2cRelease(uint8_t pin) { pinMode(pin, INPUT_PULLUP); }

// 等引脚变高（从机可以拉住 SCL 延长时钟），超时返回 false
inline bool i2cWaitHigh(uint8_t pin, uint32_t timeoutUs) {
  uint32_t start = static_cast<uint32_t>(micros());
  while (digitalRead(pin) == LOW) {
    if (static_cast<uint32_t>(micros()) - start >= timeoutUs) return false;
    delayMicroseconds(1);
  }
  return true;
}

}  // namespace detail

// 让卡住的 I2C 总线恢复空闲。返回 true 表示 SDA、SCL 都已是高电平。
// halfPeriodUs 是时钟半周期，默认 5 µs（约 100 kHz）。SCL 一直被拉低（短路、从机死锁）时返回 false
inline bool i2cRecoverBus(uint8_t sda, uint8_t scl, uint8_t halfPeriodUs = 5) {
  const uint32_t kStretchUs = 2000;  // 允许从机拉住时钟的最长时间
  detail::i2cRelease(sda);
  detail::i2cRelease(scl);
  delayMicroseconds(halfPeriodUs);
  if (!detail::i2cWaitHigh(scl, kStretchUs)) return false;
  if (digitalRead(sda) == HIGH) return true;  // 总线本来就空闲

  for (uint8_t i = 0; i < 9 && digitalRead(sda) == LOW; i++) {
    detail::i2cDriveLow(scl);
    delayMicroseconds(halfPeriodUs);
    detail::i2cRelease(scl);
    delayMicroseconds(halfPeriodUs);
    if (!detail::i2cWaitHigh(scl, kStretchUs)) return false;
  }

  // STOP：SCL 为高时 SDA 由低变高，让所有从机回到空闲状态
  detail::i2cDriveLow(scl);
  delayMicroseconds(halfPeriodUs);
  detail::i2cDriveLow(sda);
  delayMicroseconds(halfPeriodUs);
  detail::i2cRelease(scl);
  delayMicroseconds(halfPeriodUs);
  detail::i2cWaitHigh(scl, kStretchUs);
  detail::i2cRelease(sda);
  delayMicroseconds(halfPeriodUs);
  return digitalRead(sda) == HIGH && digitalRead(scl) == HIGH;
}

}  // namespace wyvern

#endif  // ARDUINO
