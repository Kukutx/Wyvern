#pragma once
// ESP32 无线升级（OTA）：同一网络里用 PlatformIO（upload_protocol = espota）或 Arduino IDE 的“网络端口”
// 上传固件，不用每次插 USB 线。在 ArduinoOTA 之上加了口令退避、空闲才开端口和延迟确认（回滚）。
//
//   #include <wyvern_ota.h>   // 不在 Wyvern.h 里，要单独包含，而且整个程序只能有一个源文件包含它（见下）
//   void setup() {
//     ... 连上 WiFi，MDNS.begin(name) ...
//     wyvern::ota::begin(name, OTA_PASSWORD, stopMotors, resumeAfterFailedUpdate);
//   }
//   void loop() {
//     wyvern::ota::handle(robotIsIdle());   // 每轮都调用，没设口令也要
//   }
//
// 安全（以 smart-car 为例的威胁分析见 projects/smart-car/docs/threat-model.md）：
//   - 只有设置了 OTA_PASSWORD 才开启。ArduinoOTA 用口令做挑战应答，口令本身不在网络上传：
//     Arduino 核心 3.3.1 起是 PBKDF2-HMAC-SHA256（1 万轮），更早的核心是 MD5。
//   - 口令连续错 kMaxAuthFails 次就关闭 OTA 端口，第一次 1 分钟，之后每次翻倍，最长 1 小时。
//     既挡住猜口令，也避免有人反复发错口令，让每次 PBKDF2 计算把主循环卡住。
//   - handle(idle) 只在调用方说“空闲”且持续 kIdleOpenMs 之后才打开端口（比如小车没在动、没有未过期的指令）。
//     设备在干活的时候端口是关的，网络上的人没法通过 OTA 打断控制循环。
//   - 开始写入前调用 onStart：调用方在这里停车、关掉电机驱动。升级过程中 loop 被占住，不处理任何指令。
//   - 成功后芯片自动重启；失败（断网、口令错、校验不过）时调用 onAbort，旧固件继续运行。
//   - loop 任务挂在任务看门狗上时，写入过程中按进度喂狗，避免中途重启。
//   - 固件本身没有签名，知道口令的人可以刷任何固件；口令要足够长且随机（建议 16 位以上）。
//
// 回滚：Arduino 核心默认在 setup() 之前就把刚升级的固件标记为可用，新固件只要能启动就不会回滚。
// 这里改成稳定运行 kConfirmMs 后才确认：新固件在这之前崩溃、看门狗重启或断电，下次上电自动回到旧固件。
// 所以真板上 loop 必须每轮调用 handle()（没设口令时也要调用，它负责确认）。做法是覆盖核心的弱符号
// verifyRollbackLater()，这个定义在本头文件里，所以只能被一个源文件包含（通常是草图的 .ino）。
//
// 分区表要有两个应用分区（如 min_spiffs.csv），改分区后先用 USB 烧一次。
//
// 上半部分 AuthBackoff、Gate 是纯逻辑（不依赖 Arduino，电脑上测试），下半部分只在 ESP32 的 Arduino 核心下编译。
#include <stdint.h>

namespace wyvern {
namespace ota {

constexpr uint8_t kMaxAuthFails = 5;      // 连续输错这么多次口令就关闭端口
constexpr uint32_t kBaseLockMs = 60000;   // 第一次关 1 分钟，之后每次翻倍
constexpr uint32_t kMaxLockMs = 3600000;  // 最长 1 小时
constexpr uint32_t kIdleOpenMs = 3000;    // 空闲持续这么久才打开端口
constexpr uint32_t kConfirmMs = 30000;    // 升级后的新固件稳定运行这么久才确认，之前重启就回滚

// 口令错误退避。时间用 millis()，按无符号差值计算；tick() 每轮调用，过期的锁及时清掉，
// 免得 49.7 天后 millis() 回绕时差值又落进锁定期。
class AuthBackoff {
 public:
  bool locked(uint32_t now) const { return lockMs_ != 0 && now - lockedAt_ < lockMs_; }
  uint32_t lockMs() const { return lockMs_; }

  void tick(uint32_t now) {
    if (lockMs_ != 0 && now - lockedAt_ >= lockMs_) lockMs_ = 0;
  }

  // 记一次口令错误；返回 true 表示这次开始锁定
  bool fail(uint32_t now) {
    tick(now);
    if (locked(now)) return false;  // 端口关着时不会有新的口令错误
    if (++fails_ < kMaxAuthFails) return false;
    fails_ = 0;
    uint32_t ms = kBaseLockMs;
    for (uint8_t i = 0; i < level_ && ms < kMaxLockMs; ++i) ms *= 2;
    lockMs_ = ms < kMaxLockMs ? ms : kMaxLockMs;
    lockedAt_ = now;
    if (level_ < 255) ++level_;
    return true;
  }

  // 口令正确：全部清零
  void success() {
    fails_ = 0;
    level_ = 0;
    lockMs_ = 0;
  }

 private:
  uint8_t fails_ = 0;
  uint8_t level_ = 0;  // 已经锁过几次，决定下次锁多久
  uint32_t lockedAt_ = 0;
  uint32_t lockMs_ = 0;
};

// 端口开关：空闲持续 kIdleOpenMs 且没被锁定才打开；一不空闲或被锁定立刻关闭。
class Gate {
 public:
  bool update(bool idle, bool locked, uint32_t now) {
    if (!idle || locked) {
      waiting_ = open_ = false;
      return false;
    }
    if (!waiting_) {
      waiting_ = true;
      idleSince_ = now;
    }
    if (!open_ && now - idleSince_ >= kIdleOpenMs) open_ = true;  // 打开后不再看差值，不怕回绕
    return open_;
  }

 private:
  bool waiting_ = false;
  bool open_ = false;
  uint32_t idleSince_ = 0;
};

}  // namespace ota
}  // namespace wyvern

#if defined(ARDUINO) && defined(ARDUINO_ARCH_ESP32)
#include <Arduino.h>
#include <ArduinoOTA.h>
#include <ESPmDNS.h>
#include <esp_ota_ops.h>
#include <esp_task_wdt.h>

#ifdef CONFIG_APP_ROLLBACK_ENABLE
// 覆盖核心里的弱符号：启动时先不确认新固件，由 handle() 在稳定运行 kConfirmMs 后确认。
// 这个头文件只能被一个源文件包含（草图的 .ino），否则这里会重复定义。
extern "C" bool verifyRollbackLater() { return true; }
#endif

namespace wyvern {
namespace ota {

using Hook = void (*)();  // onStart / onAbort 回调

constexpr uint16_t kPort = 3232;  // espota 默认端口

namespace detail {

struct State {
  Hook onStart = nullptr;
  Hook onAbort = nullptr;
  bool enabled = false;
  bool listening = false;
  bool running = false;
  bool bootChecked = false;
  bool confirmed = false;
  uint8_t lastPct = 255;
  AuthBackoff backoff;
  Gate gate;
};

inline State& state() {
  static State s;
  return s;
}

inline void feedWatchdog() {
  if (esp_task_wdt_status(nullptr) == ESP_OK) esp_task_wdt_reset();
}

// 当前运行的是刚升级、还没确认的固件吗
inline bool pendingVerify() {
  const esp_partition_t* running = esp_ota_get_running_partition();
  esp_ota_img_states_t st;
  return running != nullptr && esp_ota_get_state_partition(running, &st) == ESP_OK && st == ESP_OTA_IMG_PENDING_VERIFY;
}

// 每轮调用：开机提示一次；稳定运行 kConfirmMs 后确认新固件
inline void confirmBoot(uint32_t now) {
  State& s = state();
  if (!s.bootChecked) {
    s.bootChecked = true;
    if (pendingVerify()) {
      Serial.printf("[ota] 刚升级的固件，稳定运行 %lu 秒后确认；之前重启会自动回到旧固件\n",
                    (unsigned long)(kConfirmMs / 1000));
    } else {
      s.confirmed = true;  // USB 烧录或已经确认过，不用处理
    }
  }
  if (!s.confirmed && now >= kConfirmMs) {
    s.confirmed = true;
    if (pendingVerify() && esp_ota_mark_app_valid_cancel_rollback() == ESP_OK) {
      Serial.println("[ota] 新固件运行正常，已确认（之后重启不再回滚）");
    }
  }
}

}  // namespace detail

// 在 WiFi 和 mDNS 都启动之后调用。password 为空时不开启，返回 false。
// 端口要等第一次 handle(idle=true) 持续 kIdleOpenMs 之后才真正打开。
inline bool begin(const char* hostname, const char* password, Hook onStart, Hook onAbort) {
  detail::State& s = detail::state();
  if (password == nullptr || password[0] == '\0') {
    Serial.println("[ota] 没有设置 OTA_PASSWORD，无线升级关闭");
    return false;
  }
  s.onStart = onStart;
  s.onAbort = onAbort;
  ArduinoOTA.setPort(kPort);
  ArduinoOTA.setHostname(hostname);
  ArduinoOTA.setPassword(password);
  ArduinoOTA.setMdnsEnabled(false);  // mDNS 由调用方启动；这里只追加 OTA 服务，避免重复初始化
  ArduinoOTA.onStart([] {
    detail::State& st = detail::state();
    st.backoff.success();  // 走到这里说明口令已经验证通过
    st.running = true;
    st.lastPct = 255;
    if (st.onStart) st.onStart();
    Serial.printf("[ota] 开始接收%s\n", ArduinoOTA.getCommand() == U_FLASH ? "固件" : "文件系统");
  });
  ArduinoOTA.onProgress([](unsigned int done, unsigned int total) {
    detail::State& st = detail::state();
    detail::feedWatchdog();
    uint8_t pct = total ? (uint8_t)(done * 100ULL / total) : 0;
    if (pct / 10 != st.lastPct / 10) {
      st.lastPct = pct;
      Serial.printf("[ota] %u%%\n", pct);
    }
  });
  ArduinoOTA.onEnd([] { Serial.println("[ota] 完成，重启"); });
  ArduinoOTA.onError([](ota_error_t err) {
    detail::State& st = detail::state();
    const char* why = err == OTA_AUTH_ERROR      ? "口令不对"
                      : err == OTA_BEGIN_ERROR   ? "空间不够或分区表不支持 OTA"
                      : err == OTA_CONNECT_ERROR ? "连不回电脑"
                      : err == OTA_RECEIVE_ERROR ? "接收中断"
                                                 : "写入或校验失败";
    Serial.printf("[ota] 失败：%s，继续运行当前固件\n", why);
    if (err == OTA_AUTH_ERROR && st.backoff.fail(millis())) {
      Serial.printf("[ota] 口令连续错 %u 次，无线升级暂停 %lu 秒\n", kMaxAuthFails,
                    (unsigned long)(st.backoff.lockMs() / 1000));
    }
    if (st.running && st.onAbort) st.onAbort();
    st.running = false;
  });
  MDNS.enableArduino(kPort, true);
  s.enabled = true;
  Serial.printf("[ota] 已开启：%s.local 端口 %u（设备空闲时接受升级）\n", hostname, kPort);
  return true;
}

// 每次 loop 调用一次（没设口令时也要调用，负责确认新固件）。
// idle：调用方此刻是否允许升级（小车：没在动、没有未过期的指令）。
// 端口打开时如果有升级请求，会在这里阻塞到升级结束。
// 关闭端口用 ArduinoOTA.end()：UDP 套接字关掉，期间的请求直接被协议栈丢弃，不会排队到之后处理。
inline void handle(bool idle = true) {
  detail::State& s = detail::state();
  uint32_t now = millis();
  detail::confirmBoot(now);
  if (!s.enabled) return;
  s.backoff.tick(now);
  bool open = s.gate.update(idle, s.backoff.locked(now), now);
  if (open != s.listening) {
    if (open) {
      ArduinoOTA.begin();
    } else {
      ArduinoOTA.end();
    }
    s.listening = open;
  }
  if (open) ArduinoOTA.handle();
}

// begin() 成功开启了无线升级吗
inline bool enabled() { return detail::state().enabled; }

}  // namespace ota
}  // namespace wyvern
#endif  // ARDUINO && ARDUINO_ARCH_ESP32
