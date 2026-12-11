#pragma once
// 内部工具：把 attachInterrupt() 需要的无参函数转发到对象的成员函数。
// 每个类最多 kSlots 个实例使用中断。
// WYVERN_ISR_ATTR 草图也可以用：ESP8266、ESP32 要求中断函数放在 IRAM 里（ESP32 用核心给的宏），其他平台为空。

#include <Arduino.h>

#if defined(ARDUINO_ISR_ATTR)
#define WYVERN_ISR_ATTR ARDUINO_ISR_ATTR
#elif defined(IRAM_ATTR)
#define WYVERN_ISR_ATTR IRAM_ATTR
#else
#define WYVERN_ISR_ATTR
#endif

namespace wyvern {
namespace detail {

typedef void (*IsrFn)();

// T 需要有公开的 void handleInterrupt() 成员
template <class T>
class IsrSlots {
 public:
  static const uint8_t kSlots = 4;

  // 给 owner 分配一个中断函数；同一个 owner 重复调用返回同一个；没有空位返回 nullptr
  static IsrFn claim(T* owner) {
    for (uint8_t i = 0; i < kSlots; i++) {
      if (slots()[i] == owner) return table(i);
    }
    for (uint8_t i = 0; i < kSlots; i++) {
      if (slots()[i] == nullptr) {
        slots()[i] = owner;
        return table(i);
      }
    }
    return nullptr;
  }

  static void release(T* owner) {
    for (uint8_t i = 0; i < kSlots; i++) {
      if (slots()[i] == owner) slots()[i] = nullptr;
    }
  }

 private:
  static T** slots() {
    static T* s[kSlots] = {};
    return s;
  }

  template <uint8_t I>
  static void WYVERN_ISR_ATTR isr() {
    T* t = slots()[I];
    if (t) t->handleInterrupt();
  }

  static IsrFn table(uint8_t i) {
    static const IsrFn fns[kSlots] = {isr<0>, isr<1>, isr<2>, isr<3>};
    return fns[i];
  }
};

// 引脚能否接中断。核心没有提供 NOT_AN_INTERRUPT 时假定都能。
inline bool pinSupportsInterrupt(uint8_t pin) {
#ifdef NOT_AN_INTERRUPT
  return digitalPinToInterrupt(pin) != NOT_AN_INTERRUPT;
#else
  (void)pin;
  return true;
#endif
}

}  // namespace detail
}  // namespace wyvern
