#pragma once
// 事件总线：模块之间通过事件通信，发布的一方不用知道谁在听。订阅表定长，不分配堆。
//
//   enum class Topic : uint8_t { DoorOpened, DoorClosed, LowBattery };
//   struct Event { Topic topic; int32_t value; };
//   wyvern::EventBus<Event, 4, 8> bus;  // 最多 4 个订阅者，中断里最多攒 8 个事件
//
//   void onEvent(const Event& e, void*) {
//     if (e.topic == Topic::LowBattery) Serial.println(e.value);
//   }
//   void onDoorPin() { bus.post(Event{Topic::DoorOpened, 0}); }  // 中断里：先排队
//   void setup() { bus.subscribe(onEvent); }
//   void loop() {
//     bus.dispatch();                                  // 把中断里排的事件逐个分发
//     if (batteryLow()) bus.publish(Event{Topic::LowBattery, readMv()});  // 主循环里：立即分发
//   }
//
// - 订阅者按订阅顺序调用，在调用 publish() / dispatch() 的地方执行，不在中断里。
// - post() 背后是 IsrQueue：只能有一个地方调用（一个中断或一个任务）。主循环和订阅者里用 publish()。
// - 订阅者里可以 publish()（嵌套分发）、unsubscribe()（包括退订自己）。分发过程中新订阅的，
//   是否收到正在分发的这个事件不确定。
// - context 原样传给订阅者，用来把对象指针交给普通函数：bus.subscribe(onEvent, &display)。

#include <stdint.h>

#include "wyvern_queue.h"

namespace wyvern {

template <class E, uint8_t MaxSubscribers = 4, uint8_t QueueSize = 8>
class EventBus {
  static_assert(MaxSubscribers >= 1, "EventBus 至少要有一个订阅位置");

 public:
  typedef void (*Handler)(const E& event, void* context);

  // 订阅；位置满了、handler 为空或同一组 (handler, context) 已订阅时返回 false
  bool subscribe(Handler handler, void* context = nullptr) {
    if (!handler || find(handler, context) >= 0) return false;
    for (uint8_t i = 0; i < MaxSubscribers; i++) {
      if (!slots_[i].handler) {
        slots_[i].handler = handler;
        slots_[i].context = context;
        return true;
      }
    }
    return false;
  }

  // 退订；没订阅过返回 false
  bool unsubscribe(Handler handler, void* context = nullptr) {
    int i = handler ? find(handler, context) : -1;
    if (i < 0) return false;
    slots_[i].handler = nullptr;
    slots_[i].context = nullptr;
    return true;
  }

  // 立即把事件交给所有订阅者，返回调用了几个
  uint8_t publish(const E& event) {
    uint8_t called = 0;
    for (uint8_t i = 0; i < MaxSubscribers; i++) {
      Handler h = slots_[i].handler;
      if (!h) continue;
      h(event, slots_[i].context);
      called++;
    }
    return called;
  }

  // 中断或另一个任务里：事件排队，等 dispatch() 分发。队列满了返回 false
  bool post(const E& event) { return queue_.push(event); }

  // 主循环里：分发排队的事件，返回分发了几个。只处理调用时已经在队列里的，
  // 中断一直在发也不会让这里停不下来
  uint8_t dispatch() {
    uint8_t n = queue_.size();
    uint8_t done = 0;
    E event;
    while (done < n && queue_.pop(event)) {
      publish(event);
      done++;
    }
    return done;
  }

  // 上次调用以来因为队列满而丢掉的事件数（超过 255 时按 256 取模）
  uint8_t takeDropped() { return queue_.takeDropped(); }

  uint8_t pending() const { return queue_.size(); }

  uint8_t subscribers() const {
    uint8_t n = 0;
    for (uint8_t i = 0; i < MaxSubscribers; i++) {
      if (slots_[i].handler) n++;
    }
    return n;
  }

 private:
  struct Slot {
    Handler handler;
    void* context;
  };

  int find(Handler handler, void* context) const {
    for (uint8_t i = 0; i < MaxSubscribers; i++) {
      if (slots_[i].handler == handler && slots_[i].context == context) return i;
    }
    return -1;
  }

  Slot slots_[MaxSubscribers] = {};
  IsrQueue<E, QueueSize> queue_;
};

}  // namespace wyvern
