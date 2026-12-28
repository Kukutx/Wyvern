#pragma once
// Sensirion SCD40 / SCD41 二氧化碳传感器（光声原理，同时给出温度和湿度），I2C 地址固定 0x62。不阻塞。
//
//   wyvern::Scd4x co2;  // 周期测量，约 5 秒一个读数
//   void setup() { Wire.begin(); co2.begin(Wire, millis()); }
//   void loop() {
//     if (co2.update(Wire, millis())) {
//       Serial.print(co2.ppm());
//       Serial.println(" ppm");
//     }
//   }
//
// - 三种模式：Periodic（约 5 秒一次，默认）、LowPower（约 30 秒一次，省电）、SingleShot（只有 SCD41：
//   每个周期测一次、测完空闲，周期由构造参数给，最短 5 秒）。
// - 传感器按自己的节拍出数据。驱动先问数据好了没有再读，不会读到 NACK；周期比传感器的节拍略短，
//   每次拿到数据后重新对齐，两边时钟有偏差也不会漏读或越等越久。
// - 初始化分几步：停止测量（等 500 ms）、重新加载设置、读序列号校验、写配置、开始测量，由 update()
//   一步步推进，不卡 loop()。第一个读数在开始测量约 5 秒后。SCD41 若被别的程序设成了睡眠，第一次初始化
//   会失败并发唤醒命令，下一个周期再初始化就好。
// - setAmbientPressure(hPa)：传当前气压（比如 BME280 的读数）做压力补偿，测量中随时可以调用，读完下一个
//   数据时写给传感器。没有气压计时用 setAltitude() 按海拔补偿。气压偏离 1013 hPa 越多，补偿越重要。
// - setTemperatureOffset()：传感器自身和外壳发热会让温度读数偏高，出厂默认按 4 °C 补偿。这个值只影响温度和
//   湿度读数，不影响 CO2。
// - 自动自校准（ASC）出厂开启：它假定传感器累计运行的每一周里，至少有一次连续运行 4 小时以上、期间接触到
//   室外新鲜空气（约 400 ppm）。长期放在不通风的地方（大棚、密闭箱）要用 setAutoCalibration(false) 关掉。
// - 改温度补偿、海拔、ASC 会让驱动重新初始化一次（这些命令只能在传感器空闲时发），设置不写入传感器的
//   EEPROM，断电后由驱动重新写。
// - scd4xDecode() 是纯逻辑，可以单独用来解码别的方式读来的 9 字节数据。

#include <math.h>
#include <stdint.h>

#include "wyvern_crc.h"
#include "wyvern_i2c.h"

namespace wyvern {

// read_measurement 的 9 字节：CO2、温度、湿度三个 16 位数（高字节在前），各跟 1 字节 CRC-8。三个 CRC 都对才返回 true
inline bool scd4xDecode(const uint8_t* b, uint16_t& ppm, float& celsius, float& humidity) {
  uint16_t w[3];
  for (uint8_t i = 0; i < 3; i++) {
    const uint8_t* p = b + 3 * i;
    if (crc8Sensirion(p, 2) != p[2]) return false;
    w[i] = static_cast<uint16_t>((p[0] << 8) | p[1]);
  }
  ppm = w[0];
  celsius = -45.0f + 175.0f * static_cast<float>(w[1]) / 65535.0f;
  humidity = 100.0f * static_cast<float>(w[2]) / 65535.0f;
  return true;
}

// SCD40 / SCD41，用法见文件开头
class Scd4x : public I2cSensor<Scd4x> {
 public:
  enum class Mode : uint8_t { Periodic, LowPower, SingleShot };

  // periodMs 只在 SingleShot 模式下用（最短 5000）；另外两种模式的节拍由传感器决定
  // begin() 只做初始化的第一步（停止测量），返回传感器是否应答，后面几步由 update() 推进。
  // setPeriod()：单次测量模式最短 5 秒；另外两种模式可以比传感器的节拍长（每次读最新的一个数据），
  // 不能比默认值（4.5 秒、28.5 秒）短
  explicit Scd4x(Mode mode = Mode::Periodic, uint32_t periodMs = 60000)
      : I2cSensor<Scd4x>(0x62, periodFor(mode, periodMs)), mode_(mode) {
    setMinPeriod(static_cast<uint16_t>(periodFor(mode, 0)));
    // 数据没好时每 100 ms 再问一次（Sensirion 示例的间隔）。周期测量提前 0.5 秒、低功耗提前 1.5 秒开始问
    setBusyRetry(100, mode == Mode::LowPower ? 60 : 30);
    setPeriodFromRead(true);  // 每次拿到数据后和传感器的节拍重新对齐
  }

  uint16_t ppm() const { return ppm_; }
  float celsius() const { return celsius_; }
  float humidity() const { return humidity_; }
  // 48 位序列号，初始化时读出（CRC 校验过），没读到时是 0
  uint64_t serialNumber() const { return serial_; }
  Mode mode() const { return mode_; }

  // 当前气压（hPa，700～1200），读完下一个数据时写给传感器；NaN 或超出范围时忽略
  void setAmbientPressure(float hpa) {
    if (!(hpa >= 700.0f && hpa <= 1200.0f)) return;
    pressureHpa_ = static_cast<uint16_t>(hpa + 0.5f);
    pressurePending_ = true;
  }

  // 安装地点的海拔（米，0～3000）。设了 setAmbientPressure() 之后以气压为准
  void setAltitude(uint16_t meters) {
    altitude_ = meters > 3000 ? 3000 : meters;
    configure(kAltitudeSet);
  }

  // 温度补偿（°C，0～20），出厂默认 4
  void setTemperatureOffset(float celsius) {
    if (!(celsius >= 0.0f && celsius <= 20.0f)) return;
    offsetRaw_ = static_cast<uint16_t>(celsius * 65535.0f / 175.0f + 0.5f);
    configure(kOffsetSet);
  }

  void setAutoCalibration(bool on) {
    asc_ = on;
    configure(kAscSet);
  }

 private:
  friend class I2cSensor<Scd4x>;

  enum : uint16_t {
    kWakeUp = 0x36F6,
    kStopPeriodic = 0x3F86,
    kReinit = 0x3646,
    kGetSerial = 0x3682,
    kSetOffset = 0x241D,
    kSetAltitude = 0x2427,
    kSetAsc = 0x2416,
    kSetPressure = 0xE000,
    kStartPeriodic = 0x21B1,
    kStartLowPower = 0x21AC,
    kSingleShot = 0x219D,
    kDataReady = 0xE4B8,
    kReadMeasurement = 0xEC05,
  };
  enum : uint8_t { kOffsetSet = 1, kAltitudeSet = 2, kAscSet = 4 };
  // 初始化的步骤
  enum : uint8_t { kInitStop, kInitReinit, kInitSerial, kInitReadSerial, kInitOffset, kInitAltitude, kInitAsc };
  // 一次测量里 read() 的步骤
  enum class Step : uint8_t { AskReady, Ready, Data };

  static uint32_t periodFor(Mode mode, uint32_t periodMs) {
    // 比传感器的节拍短一点，拿到数据后重新对齐
    if (mode == Mode::Periodic) return 4500;
    if (mode == Mode::LowPower) return 28500;
    return periodMs < 5000 ? 5000 : periodMs;
  }

  void configure(uint8_t flag) {
    configured_ |= flag;
    if (initStep() > kInitReadSerial) {
      setInitStep(kInitOffset);  // 正在写配置（传感器空闲）：从第一项配置重新写起
    } else if (initStep() == 0) {
      requestInit();  // 测量中：先停止测量，空闲时再写
    }
    // 初始化的前几步：配置会在后面写，不用打断（停止测量后的 500 ms 里再发命令会被拒绝）
  }

  template <class TwoWireT>
  bool command(TwoWireT& wire, uint16_t cmd) {
    const uint8_t b[2] = {static_cast<uint8_t>(cmd >> 8), static_cast<uint8_t>(cmd)};
    return i2cWrite(wire, address(), b, 2);
  }

  template <class TwoWireT>
  bool command(TwoWireT& wire, uint16_t cmd, uint16_t arg) {
    uint8_t b[5] = {static_cast<uint8_t>(cmd >> 8), static_cast<uint8_t>(cmd), static_cast<uint8_t>(arg >> 8),
                    static_cast<uint8_t>(arg), 0};
    b[4] = crc8Sensirion(b + 2, 2);
    return i2cWrite(wire, address(), b, 5);
  }

  // 初始化：每次调用做一步，settleMs 是到下一步要等多久
  template <class TwoWireT>
  SensorRead init(TwoWireT& wire, uint16_t& settleMs) {
    settleMs = 1;
    switch (initStep()) {
      case kInitStop:  // 复位前可能还在周期测量
        if (!command(wire, kStopPeriodic)) {
          // 没接，或者 SCD41 在睡眠：发唤醒命令（传感器不应答这条），下一个周期再从头初始化
          command(wire, kWakeUp);
          return SensorRead::Failed;
        }
        setInitStep(kInitReinit);
        settleMs = 500;
        return SensorRead::Busy;
      case kInitReinit:
        if (!command(wire, kReinit)) return SensorRead::Failed;
        setInitStep(kInitSerial);
        settleMs = 30;
        return SensorRead::Busy;
      case kInitSerial:
        if (!command(wire, kGetSerial)) return SensorRead::Failed;
        setInitStep(kInitReadSerial);
        return SensorRead::Busy;
      case kInitReadSerial: {
        uint8_t b[9];
        if (!i2cRead(wire, address(), b, 9)) return SensorRead::Failed;
        uint64_t serial = 0;
        for (uint8_t i = 0; i < 3; i++) {
          const uint8_t* p = b + 3 * i;
          if (crc8Sensirion(p, 2) != p[2]) return SensorRead::Failed;
          serial = (serial << 16) | static_cast<uint16_t>((p[0] << 8) | p[1]);
        }
        serial_ = serial;
        setInitStep(kInitOffset);
        break;
      }
      default:
        break;
    }
    // 写配置（只写改过的），然后开始测量
    while (initStep() <= kInitAsc) {
      const uint8_t s = initStep();
      setInitStep(static_cast<uint8_t>(s + 1));
      bool sent = true, wrote = false;
      if (s == kInitOffset && (configured_ & kOffsetSet)) {
        sent = command(wire, kSetOffset, offsetRaw_);
        wrote = true;
      } else if (s == kInitAltitude && (configured_ & kAltitudeSet)) {
        sent = command(wire, kSetAltitude, altitude_);
        wrote = true;
      } else if (s == kInitAsc && (configured_ & kAscSet)) {
        sent = command(wire, kSetAsc, asc_ ? 1 : 0);
        wrote = true;
      }
      if (!sent) return SensorRead::Failed;
      if (wrote) return SensorRead::Busy;  // 下一条命令隔 1 ms
    }
    if (mode_ != Mode::SingleShot && !command(wire, mode_ == Mode::Periodic ? kStartPeriodic : kStartLowPower)) {
      return SensorRead::Failed;
    }
    // 周期测量的第一个数据在开始后一个节拍出来（周期可能被改长，按默认值等）
    settleMs = mode_ == Mode::SingleShot ? 1 : static_cast<uint16_t>(periodFor(mode_, 0));
    return SensorRead::Done;
  }

  template <class TwoWireT>
  bool start(TwoWireT& wire) {
    if (mode_ == Mode::SingleShot) {
      read_ = Step::AskReady;
      return command(wire, kSingleShot);
    }
    read_ = Step::Ready;
    return command(wire, kDataReady);
  }

  uint16_t conversionMs() const { return mode_ == Mode::SingleShot ? 5000 : 1; }

  template <class TwoWireT>
  SensorRead read(TwoWireT& wire) {
    switch (read_) {
      case Step::AskReady:
        if (!command(wire, kDataReady)) return SensorRead::Failed;
        read_ = Step::Ready;
        return SensorRead::Busy;
      case Step::Ready: {
        uint8_t b[3];
        if (!i2cRead(wire, address(), b, 3) || crc8Sensirion(b, 2) != b[2]) return SensorRead::Failed;
        const bool ready = (((b[0] << 8) | b[1]) & 0x07FF) != 0;  // 低 11 位全 0 表示还没有新数据
        if (!command(wire, ready ? kReadMeasurement : kDataReady)) return SensorRead::Failed;
        if (ready) read_ = Step::Data;
        return SensorRead::Busy;
      }
      case Step::Data:
        break;
    }
    uint8_t b[9];
    uint16_t co2;
    float t, h;
    if (!i2cRead(wire, address(), b, 9) || !scd4xDecode(b, co2, t, h)) return SensorRead::Failed;
    ppm_ = co2;
    celsius_ = t;
    humidity_ = h;
    // 测量中也能改气压补偿；下一条命令要隔 1 ms 以上，下一次 start() 远在那之后
    if (pressurePending_ && command(wire, kSetPressure, pressureHpa_)) pressurePending_ = false;
    return SensorRead::Done;
  }

  Mode mode_;
  Step read_ = Step::AskReady;
  uint8_t configured_ = 0;
  bool asc_ = true;
  bool pressurePending_ = false;
  uint16_t pressureHpa_ = 1013;
  uint16_t altitude_ = 0;
  uint16_t offsetRaw_ = 0;
  uint16_t ppm_ = 0;
  float celsius_ = NAN;
  float humidity_ = NAN;
  uint64_t serial_ = 0;
};

}  // namespace wyvern
