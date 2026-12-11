#pragma once
// 传感器读数处理：指数滑动平均（Ema）、中值滤波（MedianFilter）、迟滞比较（Hysteresis）、
// 一段时间内的统计（RunningStats）。不依赖 Arduino，可在电脑上单测。

#include <math.h>
#include <stddef.h>
#include <stdint.h>

namespace wyvern {

// 指数滑动平均：alpha 越小越平滑、响应越慢。第一个样本直接作为初值。
class Ema {
 public:
  explicit Ema(float alpha = 0.2f) { setAlpha(alpha); }

  float update(float x) {
    value_ = primed_ ? value_ + alpha_ * (x - value_) : x;
    primed_ = true;
    return value_;
  }

  void setAlpha(float alpha) { alpha_ = alpha < 0.0f ? 0.0f : (alpha > 1.0f ? 1.0f : alpha); }
  void reset() { primed_ = false; }
  float value() const { return value_; }
  bool primed() const { return primed_; }

 private:
  float alpha_ = 0.2f;
  float value_ = 0.0f;
  bool primed_ = false;
};

// 滑动窗口中值：去掉偶发的跳变值（超声波、红外测距常见）。N 建议取奇数，3 或 5 就够。
// 窗口未满时取已有样本的中值。
template <class T, size_t N>
class MedianFilter {
  static_assert(N >= 1 && N <= 15, "MedianFilter 窗口应在 1..15 之间");

 public:
  T update(T x) {
    buf_[head_] = x;
    head_ = (head_ + 1) % N;
    if (count_ < N) count_++;
    return value();
  }

  T value() const {
    if (count_ == 0) return T();
    T tmp[N];
    for (size_t i = 0; i < count_; i++) tmp[i] = buf_[i];
    // 插入排序：N 很小，比通用排序省代码也省栈
    for (size_t i = 1; i < count_; i++) {
      T v = tmp[i];
      size_t j = i;
      while (j > 0 && v < tmp[j - 1]) {
        tmp[j] = tmp[j - 1];
        j--;
      }
      tmp[j] = v;
    }
    return tmp[count_ / 2];
  }

  void reset() {
    count_ = 0;
    head_ = 0;
  }
  size_t size() const { return count_; }

 private:
  T buf_[N];
  size_t head_ = 0;
  size_t count_ = 0;
};

// 迟滞比较：高于 high 变为 true，低于 low 变为 false，中间保持不变，避免在阈值附近来回抖动。
// 例：土壤湿度低于 30% 开泵、高于 45% 关泵 → Hysteresis dry(30, 45) 再取反。
class Hysteresis {
 public:
  Hysteresis(float low, float high, bool initial = false) : low_(low), high_(high), state_(initial) {
    if (low_ > high_) {
      float t = low_;
      low_ = high_;
      high_ = t;
    }
  }

  bool update(float v) {
    if (state_ && v < low_)
      state_ = false;
    else if (!state_ && v > high_)
      state_ = true;
    return state_;
  }

  bool state() const { return state_; }
  void force(bool s) { state_ = s; }

 private:
  float low_;
  float high_;
  bool state_;
};

// 一段时间内读数的个数、平均值、最小、最大和标准差，不保存样本（Welford 算法，长时间累加也不丢精度）。
// 用来做遥测（每秒报一次平均和波动）、看传感器噪声有多大、量 loop() 耗时。
//   wyvern::RunningStats loopUs;
//   loopUs.add(static_cast<float>(micros() - start));
//   if (report.due(now)) { Serial.println(loopUs.highest()); loopUs.reset(); }
// 最小、最大叫 lowest() / highest()：AVR 的 Arduino.h 把 min、max 定义成了宏。
class RunningStats {
 public:
  // 加入一个读数；NaN 不计入
  void add(float x) {
    if (x != x) return;
    count_++;
    if (count_ == 1) {
      mean_ = lowest_ = highest_ = x;
      m2_ = 0.0f;
      return;
    }
    if (x < lowest_) lowest_ = x;
    if (x > highest_) highest_ = x;
    float d = x - mean_;
    mean_ += d / static_cast<float>(count_);
    m2_ += d * (x - mean_);
  }

  void reset() {
    count_ = 0;
    mean_ = m2_ = lowest_ = highest_ = 0.0f;
  }

  uint32_t count() const { return count_; }
  // 没有读数时下面几个都返回 0
  float mean() const { return mean_; }
  float lowest() const { return lowest_; }
  float highest() const { return highest_; }
  // 样本方差（除以 n - 1）；少于两个读数时为 0
  float variance() const { return count_ > 1 ? m2_ / static_cast<float>(count_ - 1) : 0.0f; }
  float stddev() const { return sqrtf(variance()); }

 private:
  uint32_t count_ = 0;
  float mean_ = 0.0f;
  float m2_ = 0.0f;
  float lowest_ = 0.0f;
  float highest_ = 0.0f;
};

}  // namespace wyvern
