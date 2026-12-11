#pragma once
// 历史数据：把一个时间桶（默认 1 分钟）内的读数取平均，压缩后放进环形缓冲区。
// 1440 个桶 = 24 小时，每个桶 6 字节，共约 8.4KB。不依赖 Arduino，可在电脑上测试。

#include <stddef.h>
#include <stdint.h>

#include "env_math.h"

namespace env {

// 压缩存储：温度 0.01°C、湿度 0.01%、气压 0.1hPa；缺失用哨兵值
struct Packed {
  int16_t t;
  uint16_t h;
  uint16_t p;
};

const int16_t kMissingT = INT16_MIN;
const uint16_t kMissingU = 0xFFFF;

inline int32_t roundToInt(float x) { return static_cast<int32_t>(x < 0 ? x - 0.5f : x + 0.5f); }

inline Packed pack(const Sample& s) {
  Packed out{kMissingT, kMissingU, kMissingU};
  if (plausibleTemperature(s.t)) out.t = static_cast<int16_t>(roundToInt(s.t * 100.0f));
  if (plausibleHumidity(s.h)) out.h = static_cast<uint16_t>(roundToInt(s.h * 100.0f));
  if (plausiblePressure(s.p)) out.p = static_cast<uint16_t>(roundToInt(s.p * 10.0f));
  return out;
}

inline Sample unpack(const Packed& v) {
  Sample s = emptySample();
  if (v.t != kMissingT) s.t = v.t / 100.0f;
  if (v.h != kMissingU) s.h = v.h / 100.0f;
  if (v.p != kMissingU) s.p = v.p / 10.0f;
  return s;
}

// 一个时间桶内的平均值；每个分量单独计数，缺失的分量不参与平均
class Accumulator {
 public:
  void add(const Sample& s) {
    addOne(s.t, sum_[0], n_[0]);
    addOne(s.h, sum_[1], n_[1]);
    addOne(s.p, sum_[2], n_[2]);
  }

  Sample mean() const {
    return Sample{avg(sum_[0], n_[0]), avg(sum_[1], n_[1]), avg(sum_[2], n_[2])};
  }

  bool empty() const { return n_[0] == 0 && n_[1] == 0 && n_[2] == 0; }

  void reset() {
    for (int i = 0; i < 3; ++i) {
      sum_[i] = 0;
      n_[i] = 0;
    }
  }

 private:
  static void addOne(float x, double& sum, uint16_t& n) {
    if (has(x) && n < UINT16_MAX) {
      sum += x;
      ++n;
    }
  }
  static float avg(double sum, uint16_t n) { return n == 0 ? NAN : static_cast<float>(sum / n); }

  double sum_[3] = {0, 0, 0};
  uint16_t n_[3] = {0, 0, 0};
};

// 定长环形缓冲区，写满后覆盖最旧的数据。at(0) 是最旧的，at(size()-1) 是最新的。
template <size_t N>
class Ring {
  static_assert(N > 0, "Ring 容量必须大于 0");

 public:
  void push(const Packed& v) {
    buf_[head_] = v;
    head_ = (head_ + 1) % N;
    if (size_ < N) ++size_;
  }

  size_t size() const { return size_; }
  static size_t capacity() { return N; }

  const Packed& at(size_t i) const { return buf_[(head_ + N - size_ + i) % N]; }

  void clear() {
    head_ = 0;
    size_ = 0;
  }

 private:
  Packed buf_[N];
  size_t head_ = 0;
  size_t size_ = 0;
};

enum class Field : uint8_t { Temperature, Humidity, Pressure };

inline float fieldOf(const Sample& s, Field f) {
  switch (f) {
    case Field::Humidity:
      return s.h;
    case Field::Pressure:
      return s.p;
    case Field::Temperature:
    default:
      return s.t;
  }
}

struct Range {
  float min;
  float max;
  size_t count;  // 参与统计的有效值个数，0 表示这段时间没有数据
};

// 最近 lastN 个桶里某个分量的最小、最大值
template <size_t N>
Range rangeOf(const Ring<N>& ring, Field f, size_t lastN) {
  Range r{NAN, NAN, 0};
  const size_t n = lastN < ring.size() ? lastN : ring.size();
  for (size_t i = ring.size() - n; i < ring.size(); ++i) {
    const float x = fieldOf(unpack(ring.at(i)), f);
    if (!has(x)) continue;
    if (r.count == 0 || x < r.min) r.min = x;
    if (r.count == 0 || x > r.max) r.max = x;
    ++r.count;
  }
  return r;
}

}  // namespace env
