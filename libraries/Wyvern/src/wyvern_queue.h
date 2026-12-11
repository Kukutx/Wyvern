#pragma once
// 中断和主循环之间传数据的定长队列（单生产者、单消费者）：不关中断、不分配堆。
// 典型用法是中断里只记下发生了什么，loop() 里再慢慢处理，中断函数保持很短。
//
//   struct Edge { uint32_t us; uint8_t pin; };
//   wyvern::IsrQueue<Edge, 16> edges;
//   void onEdge() { edges.push(Edge{micros(), 2}); }   // 中断里
//   void loop() {
//     Edge e;
//     while (edges.pop(e)) { ... }
//     if (uint8_t lost = edges.takeDropped()) { ... }  // 处理不过来时丢了几个
//   }
//
// - 只能有一个地方调用 push（一个中断或一个任务），一个地方调用 pop / peek / clear。
//   两个中断都要往里放时，各用一个队列。
// - 容量 N 是 2 到 128 之间的 2 的幂，N 个位置都能用。下标是 8 位，AVR 上读写也是原子的。
// - 生产者和消费者在不同核心上（ESP32 的任务、RP2040 双核）也可以用：写入数据和移动下标之间有内存屏障。
// - T 要能直接赋值复制（整数、指针、只含这些的结构体）。

#include <stdint.h>

namespace wyvern {
namespace detail {

// 编译器屏障之外，多核芯片还要让另一个核心按顺序看到写入。AVR 是单核、按序执行，编译器屏障就够了。
inline void memoryBarrier() {
#if defined(__AVR__)
  __asm__ __volatile__("" ::: "memory");
#elif defined(__GNUC__)
  __sync_synchronize();
#endif
}

}  // namespace detail

template <class T, uint8_t N>
class IsrQueue {
  static_assert(N >= 2 && N <= 128 && (N & (N - 1)) == 0, "IsrQueue 的容量必须是 2 到 128 之间的 2 的幂");

 public:
  // 生产者：放入一个元素；满了不覆盖旧数据，返回 false 并记一次丢弃
  bool push(const T& value) {
    uint8_t head = head_;
    if (static_cast<uint8_t>(head - tail_) >= N) {
      dropped_ = static_cast<uint8_t>(dropped_ + 1);
      return false;
    }
    buf_[head & (N - 1)] = value;
    detail::memoryBarrier();  // 先写数据，再让消费者看到新下标
    head_ = static_cast<uint8_t>(head + 1);
    return true;
  }

  // 消费者：取出最早的元素；空时返回 false，out 不变
  bool pop(T& out) {
    if (!peek(out)) return false;
    detail::memoryBarrier();  // 读完数据再释放这个位置
    tail_ = static_cast<uint8_t>(tail_ + 1);
    return true;
  }

  // 消费者：看最早的元素但不取出
  bool peek(T& out) const {
    uint8_t tail = tail_;
    if (tail == head_) return false;
    detail::memoryBarrier();  // 看到新下标之后再读数据
    out = buf_[tail & (N - 1)];
    return true;
  }

  // 消费者：丢掉队列里现有的全部元素
  void clear() { tail_ = head_; }

  // 消费者：上次调用以来因为满了而丢掉的个数（超过 255 时按 256 取模）
  uint8_t takeDropped() {
    uint8_t now = dropped_;
    uint8_t lost = static_cast<uint8_t>(now - droppedSeen_);
    droppedSeen_ = now;
    return lost;
  }

  // 下面几个在两边都能调用；对方同时在操作时，结果只代表调用那一刻
  uint8_t size() const { return static_cast<uint8_t>(head_ - tail_); }
  bool empty() const { return head_ == tail_; }
  bool full() const { return size() >= N; }
  static uint8_t capacity() { return N; }

 private:
  T buf_[N] = {};
  volatile uint8_t head_ = 0;     // 只由生产者写
  volatile uint8_t tail_ = 0;     // 只由消费者写
  volatile uint8_t dropped_ = 0;  // 只由生产者写
  uint8_t droppedSeen_ = 0;       // 只由消费者读写
};

}  // namespace wyvern
