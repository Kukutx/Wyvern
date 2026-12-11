#pragma once
// 三路红外循迹的转向决策。纯逻辑，可在电脑上单测。
// 输入三个传感器“是否在线上”，输出摇杆量 (x, y)，交给 arcadeMix() 混控。

#include <stdint.h>

namespace wyvern {

struct LineDecision {
  int x;            // -100..100，右为正
  int y;            // -100..100，前为正
  int8_t lastSide;  // 最近一次看到线在哪边：-1 左，0 中，+1 右
  bool lost;        // 三路都没看到线
};

// turn：偏线时的修正量；cruise：偏线时的前进量（正中时全速 100）
inline LineDecision lineSteer(bool left, bool center, bool right, int8_t lastSide, int turn = 60, int cruise = 70) {
  if (left && !right) return LineDecision{-turn, cruise, -1, false};  // 线偏左，往左修
  if (right && !left) return LineDecision{turn, cruise, 1, false};    // 线偏右，往右修
  // 正中或十字路口：保留上次偏向，丢线时朝那边找
  if (center || (left && right)) return LineDecision{0, 100, lastSide, false};
  // 丢线：朝最后看到线的一侧原地找；从没偏过就停下
  if (lastSide == 0) return LineDecision{0, 0, 0, true};
  return LineDecision{lastSide * 100, 0, lastSide, true};
}

}  // namespace wyvern
