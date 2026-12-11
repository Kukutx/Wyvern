#pragma once
// 控制接口的访问判定。不依赖 Arduino，可在电脑上单测（test/test_net_guard）。
//
// 规则（详见 docs/security.md）：
//   - 连在小车热点上的客户端直接放行：热点有 WPA2 密码，能连上就已经过了一道鉴权。
//   - 家庭网络（STA）上的客户端必须带口令 API_TOKEN；口令为空时家庭网络只能读状态、不能控制。
//     仿真模式例外（Velxio 只有 STA，且运行在沙箱里）。
//   - 口令比较用常量时间；连续猜错会锁定一段时间，防暴力破解。
//   - 停车永远放行：让车更安全的操作不设门槛。

#include <stddef.h>
#include <stdint.h>

namespace auth {

// 口令格式（编译期检查用）：留空，或 12~64 个字母、数字、- 和 _。
// 只用这些字符，页面放进 URL 时不需要转义；12 位随机字符配合失败锁定足以防暴力猜测。
constexpr bool tokenCharOk(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
}
constexpr bool tokenCharsOk(const char* s) { return *s == '\0' || (tokenCharOk(*s) && tokenCharsOk(s + 1)); }
constexpr size_t cstrLen(const char* s) { return *s == '\0' ? 0 : 1 + cstrLen(s + 1); }
constexpr bool tokenFormatOk(const char* s) {
  return cstrLen(s) == 0 || (cstrLen(s) >= 12 && cstrLen(s) <= 64 && tokenCharsOk(s));
}

// a.b.c.d → 主机字节序的 32 位整数
inline uint32_t ip4(uint8_t a, uint8_t b, uint8_t c, uint8_t d) {
  return (uint32_t(a) << 24) | (uint32_t(b) << 16) | (uint32_t(c) << 8) | uint32_t(d);
}

inline bool sameSubnet(uint32_t a, uint32_t b, uint32_t mask) { return (a & mask) == (b & mask); }

// 请求是否来自热点一侧。apIp / staIp 为 0 表示该接口未启用。
// 家庭网络恰好和热点同网段时无法区分来源，按“不是热点”处理（宁可多要一次口令）。
inline bool viaAccessPoint(uint32_t remote, uint32_t apIp, uint32_t staIp, uint32_t mask) {
  if (apIp == 0 || remote == 0) return false;
  if (staIp != 0 && sameSubnet(staIp, apIp, mask)) return false;
  return sameSubnet(remote, apIp, mask);
}

// 常量时间比较：耗时只取决于 expected 的长度，不随“猜对了几位”变化。
inline bool tokenEquals(const char* given, const char* expected) {
  if (given == nullptr || expected == nullptr) return false;
  unsigned diff = 0;
  size_t gi = 0;
  size_t ei = 0;
  for (; expected[ei] != '\0'; ++ei) {
    char g = given[gi];
    diff |= unsigned(uint8_t(g) ^ uint8_t(expected[ei]));
    if (g != '\0') ++gi;
  }
  diff |= unsigned(uint8_t(given[gi]));  // given 比 expected 长
  return diff == 0 && ei > 0;
}

// 连续失败 maxFails 次后锁定 lockMs；成功一次清零。时间用 millis()，按无符号差值计算。
// 无符号差值每 49.7 天回绕一次：锁定过期后如果一直没人碰，回绕时差值又会落进锁定期，
// 平白再锁一次。所以调用方要在主循环里每轮调用 tick()，及时把过期的锁清掉。
class AuthThrottle {
 public:
  AuthThrottle(uint8_t maxFails, uint32_t lockMs) : maxFails_(maxFails), lockMs_(lockMs) {}

  bool locked(uint32_t now) const { return fails_ >= maxFails_ && now - lockedAt_ < lockMs_; }

  // 锁定期已过就清零计数
  void tick(uint32_t now) {
    if (fails_ >= maxFails_ && now - lockedAt_ >= lockMs_) fails_ = 0;
  }

  void fail(uint32_t now) {
    tick(now);
    if (fails_ < 255) ++fails_;
    if (fails_ >= maxFails_) lockedAt_ = now;
  }

  void success() { fails_ = 0; }

 private:
  uint8_t maxFails_;
  uint32_t lockMs_;
  uint8_t fails_ = 0;
  uint32_t lockedAt_ = 0;
};

enum class Access : uint8_t {
  Allowed,    // 放行
  NeedToken,  // 401：没带口令
  BadToken,   // 401：口令错误
  Locked,     // 429：猜错太多次，暂时锁定
  Disabled,   // 403：没设置 API_TOKEN，家庭网络不允许控制
};

// 对“会让车动”的请求做判定。given 为请求里带的口令（没带传 "" 或 nullptr）。
inline Access checkControl(bool fromAp, bool simMode, const char* expected, const char* given,
                           AuthThrottle& throttle, uint32_t now) {
  if (fromAp) return Access::Allowed;
  if (expected == nullptr || expected[0] == '\0') return simMode ? Access::Allowed : Access::Disabled;
  if (throttle.locked(now)) return Access::Locked;
  if (given == nullptr || given[0] == '\0') return Access::NeedToken;
  if (!tokenEquals(given, expected)) {
    throttle.fail(now);
    return Access::BadToken;
  }
  throttle.success();
  return Access::Allowed;
}

inline int httpStatus(Access a) {
  switch (a) {
    case Access::Allowed: return 200;
    case Access::NeedToken:
    case Access::BadToken: return 401;
    case Access::Locked: return 429;
    case Access::Disabled: return 403;
  }
  return 403;
}

inline const char* message(Access a) {
  switch (a) {
    case Access::Allowed: return "ok";
    case Access::NeedToken: return "token required";
    case Access::BadToken: return "bad token";
    case Access::Locked: return "too many attempts, retry later";
    case Access::Disabled: return "control from home network disabled: set API_TOKEN in secrets.h";
  }
  return "forbidden";
}

}  // namespace auth
