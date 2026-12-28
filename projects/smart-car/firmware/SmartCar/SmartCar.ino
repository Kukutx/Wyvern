// Wyvern 智能小车：ESP32 + TB6612FNG + 两个直流减速电机 + HC-SR04
// 可选模块：测速码盘、电池电压检测、舵机云台、三路红外循迹（config.h 里逐个开启）。
//
// 手机连上小车的 WiFi 热点，浏览器打开 http://192.168.4.1 ，用网页摇杆遥控。
// 配置了家里 WiFi（secrets.h）时同时接入家庭网络，可用 http://wyvern-car.local 访问，
// 供电脑上的 AI 网关（../ai-bridge）通过 /api/* 控制。
//
// 控制链路（每 10ms 一次）：
//   扫描中 → 停车
//   闭环动作（/api/move、/api/turn）→ DriveGoal::step() 按码盘脉冲走准距离/角度
//   循迹模式（/api/line）→ lineSteer() → arcadeMix()
//   手动（网页摇杆 / 串口 / /api/drive）→ arcadeMix()
//   → 电池过低拦截 → 避障拦截 → 斜坡限速 → TB6612 PWM
// 安全：每条指令都有有效期，过期自动停车（网页 FAILSAFE_MS；/api/drive 自带时长，最长 API_MAX_MS；
//       闭环动作和循迹需调用方持续读状态续期，GOAL_LEASE_MS 内没有续期即停）；
//       避障和电池保护在板子上执行，不依赖手机或 AI。
//       控制周期卡住（网络库阻塞）时由独立任务刹车，loop 卡死时任务看门狗重启（motor_guard.h）。
// 访问控制：热点上的客户端放行；家庭网络上的客户端需带口令 API_TOKEN，口令为空时只读（net_guard.h）。
//       所有指令和参数严格解析，格式不对或超范围返回 400（protocol.h）。详见 docs/security.md。
// 驱动和通用逻辑（电机、测距、码盘、舵机、混控、闭环、里程计、电池、循迹）来自仓库共享库
// libraries/Wyvern（命名空间 wyvern::），本目录只放小车自己的配置、协议和安全策略。

// 共享库放第一行：Arduino IDE 靠草图里的头文件找库（先运行 tools/link_arduino_libs.py 链接到草图库目录）
#include <Wyvern.h>
#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <wyvern_ota.h>  // 只能在这一个源文件里包含（见头文件说明）
#include "config.h"
#include "config_check.h"
#include "motor_guard.h"
#include "net_guard.h"
#include "protocol.h"
#include "web_page.h"

#if !CAR_SIM_MODE
#include <WebSocketsServer.h>
WebSocketsServer ws(WS_PORT);
#endif

WebServer http(HTTP_PORT);
wyvern::HBridgeMotor leftMotor = wyvern::HBridgeMotor::pwmDir(PIN_PWMA, PIN_AIN1, PIN_AIN2, INVERT_LEFT);
wyvern::HBridgeMotor rightMotor = wyvern::HBridgeMotor::pwmDir(PIN_PWMB, PIN_BIN1, PIN_BIN2, INVERT_RIGHT);
#if ENABLE_ULTRASONIC
wyvern::HcSr04 sonar(PIN_TRIG, PIN_ECHO, SONAR_MAX_CM, SONAR_PERIOD_MS);  // ESP32 上用中断测回波，不阻塞控制周期
#endif
#if ENABLE_ENCODERS
wyvern::PulseCounter encLeft(PIN_ENC_LEFT, ENC_DEBOUNCE_US);
wyvern::PulseCounter encRight(PIN_ENC_RIGHT, ENC_DEBOUNCE_US);
#endif
#if ENABLE_SERVO
wyvern::ServoOut servo;
// 云台脉宽范围由中心脉宽和最大角度推出，ServoOut 会把超出的脉宽截断（config_check.h 保证在 500~2500us 内）
const float kServoSpanUs = SERVO_MAX_DEG * (SERVO_US_PER_DEG < 0 ? -SERVO_US_PER_DEG : SERVO_US_PER_DEG);
const uint16_t kServoMinUs = (uint16_t)(SERVO_CENTER_US - kServoSpanUs);
const uint16_t kServoMaxUs = (uint16_t)(SERVO_CENTER_US + kServoSpanUs);
#endif
mguard::ControlWatchdog ctrlGuard;
auth::AuthThrottle authThrottle(AUTH_MAX_FAILS, AUTH_LOCK_MS);

// ---------- 状态 ----------
struct Command {
  int x = 0, y = 0;       // 摇杆 -100..100
  int speed = 70;         // 速度档 0..100
  bool avoid = true;      // 避障开关
};

enum class Mode : uint8_t { Manual, Line };

Command cmd;
uint32_t lastCmdMs = 0;
uint32_t cmdHoldMs = FAILSAFE_MS;  // 指令有效期：网页 FAILSAFE_MS，串口 SERIAL_HOLD_MS，API 自带
bool hasClient = false;
const wyvern::DriveLimits kJoyLimits{JOY_DEADZONE, MAX_DUTY, MIN_DUTY};
wyvern::Wheels target{0, 0}, output{0, 0};
bool blocked = false;
bool estop = false;          // 急停：本周期直接清零输出，不走斜坡
float frontCm = -1;          // 正前方距离；舵机没朝前或在扫描时为 -1

// 闭环动作与循迹：需要调用方续期（leaseMs）
wyvern::DriveGoal goal;
wyvern::DriveGoalParams goalParams;
uint32_t leaseMs = 0;
Mode mode = Mode::Manual;
struct LineRun {
  int speed = 50;
  wyvern::Lease window;       // 本次循迹允许的时长
  uint32_t lostSince = 0;
  int8_t lastSide = 0;
  const char* result = "";   // run / done / lost / cancel
  uint8_t sensors = 0;       // bit2 左、bit1 中、bit0 右
} lineRun;

// 里程计
wyvern::Pose pose;
long ticksL = 0, ticksR = 0;
int8_t dirL = 1, dirR = 1;   // 码盘不分方向，用最近一次下发的方向
const float kMmPerTick = wyvern::mmPerTick(WHEEL_DIAMETER_MM, ENC_TICKS_PER_REV);

// 电池
float batV = 0;
wyvern::Ema batFilter(0.2f);  // 电机启停会让电压瞬间跌落，平滑后再分级
wyvern::BatteryLevel batLevel = wyvern::BatteryLevel::Unknown;

// 扫描
struct Scan {
  bool busy = false;
  int from = -60, step = 20;
  uint8_t n = 0, idx = 0;
  wyvern::Lease settle;  // 舵机转到下一个角度后等它稳定
  int16_t angle[32];
  float cm[32];
} scan;
wyvern::Lease servoSettling;  // 云台刚回正、读数还不可信的这段时间
int servoAngle = 0;  // 云台角度：0 = 正前方，正数向右；没接舵机时一直是 0

// ---------- 硬件小工具 ----------
// 累计码盘脉冲（只增不减，不分方向）；没接码盘时恒为 0
void readTicks(long& left, long& right) {
#if ENABLE_ENCODERS
  left = encLeft.count();
  right = encRight.count();
#else
  left = right = 0;
#endif
}

// 云台转到 deg 度（限制在 ±SERVO_MAX_DEG），按 SERVO_CENTER_US 和 SERVO_US_PER_DEG 换算脉宽
void servoWrite(int deg) {
  servoAngle = wyvern::clamp(deg, -SERVO_MAX_DEG, SERVO_MAX_DEG);
#if ENABLE_SERVO
  servo.writeMicros((uint16_t)(SERVO_CENTER_US + servoAngle * SERVO_US_PER_DEG));
#endif
}

// ---------- 指令 ----------
void endGoalAndLine(wyvern::DriveGoal::State why) {
  goal.cancel(why);
  if (mode == Mode::Line) {
    mode = Mode::Manual;
    lineRun.result = "cancel";
  }
}

void centerServo() {
  if (servoAngle != 0) {
    servoWrite(0);
    servoSettling.grant(millis(), SERVO_SETTLE_MS * 2);
  }
}

// 手动指令（网页、串口、/api/drive）都走这里；holdMs 是这条指令的有效期，过期即停车。
// 让车动的手动指令会取消正在进行的闭环动作和循迹。
void setCommand(int x, int y, int speed, bool avoid, uint32_t holdMs) {
  if (x != 0 || y != 0) {
    endGoalAndLine(wyvern::DriveGoal::Cancelled);
    centerServo();
  }
  cmd.x = wyvern::clamp(x, -100, 100);
  cmd.y = wyvern::clamp(y, -100, 100);
  cmd.speed = wyvern::clamp(speed, 0, 100);
  cmd.avoid = avoid;
  lastCmdMs = millis();
  cmdHoldMs = holdMs;
  hasClient = true;
}

// 文本格式 "x,y,speed,avoid"，网页、WebSocket 和串口用；格式不对或超范围直接拒绝
bool parseCommand(const char* s, uint32_t holdMs) {
  proto::DriveCmd c;
  if (!proto::parseDrive(s, &c)) return false;
  setCommand(c.x, c.y, c.speed, c.avoid, holdMs);
  return true;
}

void stopNow() {
  endGoalAndLine(wyvern::DriveGoal::Cancelled);
  setCommand(0, 0, cmd.speed, cmd.avoid, 0);
  estop = true;
}

uint32_t remainingMs() {
  uint32_t elapsed = millis() - lastCmdMs;
  return (hasClient && elapsed < cmdHoldMs) ? cmdHoldMs - elapsed : 0;
}

int cruiseDuty(int speedPct) {
  int d = MAX_DUTY * wyvern::clamp(speedPct, 0, 100) / 100;
  return d < MIN_DUTY + 20 ? MIN_DUTY + 20 : d;
}

// ---------- JSON ----------
// 最长的输出是 32 个点的扫描结果（约 400 字节）；状态在全部模块打开、闭环和循迹同时进行时约 300 字节
typedef wyvern::JsonBuffer<448> Json;

// 缓冲区按最长的情况留了余量；万一不够，返回一个合法的错误对象，而不是半截 JSON
String jsonText(const wyvern::JsonWriter& j) {
  return j.ok() ? String(j.c_str()) : String("{\"error\":\"json overflow\"}");
}

// 基础字段（一直有）：l/r 左右轮占空比；d 正前方距离 cm（-1 未测到）；b 是否因障碍拦截了前进；
//   rem 当前手动指令剩余 ms；ip 家庭网络 IP；mode manual/line
// 可选字段：goal 闭环动作 {k,st,p(‰)}；odo [x_cm,y_cm,heading]；bat 伏数与 batl 分级；
//   line 循迹 {st,s(传感器位)}；scan 扫描中为 1
String statusJson() {
  Json j;
  j.beginObject();
  j.field("l", output.left).field("r", output.right).field("d", frontCm, 1).field("b", blocked ? 1 : 0);
  j.field("rem", remainingMs());
  j.field("ip", WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString().c_str() : "");
  j.field("mode", mode == Mode::Line ? "line" : "manual");
  if (goal.kind() != wyvern::DriveGoal::None) {
    long tl, tr;
    readTicks(tl, tr);
    j.beginObject("goal");
    j.field("k", goal.kind() == wyvern::DriveGoal::Straight ? "move" : "turn");
    j.field("st", wyvern::DriveGoal::stateName(goal.state())).field("p", goal.progressPermille(tl, tr));
    j.end();
  }
#if ENABLE_ENCODERS
  j.beginArray("odo").value(pose.x, 1).value(pose.y, 1).value(pose.heading, 1).end();
#endif
#if ENABLE_BATTERY
  j.field("bat", batV, 2).field("batl", wyvern::batteryLevelName(batLevel));
#endif
#if ENABLE_LINE
  if (lineRun.result[0]) j.beginObject("line").field("st", lineRun.result).field("s", lineRun.sensors).end();
#endif
  if (scan.busy) j.field("scan", 1);
  j.end();
  return jsonText(j);
}

// 固件能力与参数，AI 网关据此决定给模型哪些工具、用什么限值。
// 开关写成 0/1 而不是 true/false：语音固件按 "encoders":1 这样的文本匹配
String infoJson() {
  Json j;
  j.beginObject().field("fw", FW_VERSION).field("sim", CAR_SIM_MODE);
  j.beginObject("features");
  j.field("ultrasonic", ENABLE_ULTRASONIC).field("encoders", ENABLE_ENCODERS).field("battery", ENABLE_BATTERY);
  j.field("servo", ENABLE_SERVO && ENABLE_ULTRASONIC ? 1 : 0).field("line", ENABLE_LINE);
  j.field("ws", CAR_SIM_MODE ? 0 : 1);
  j.end();
  j.beginObject("limits");
  j.field("api_max_ms", API_MAX_MS).field("failsafe_ms", FAILSAFE_MS).field("obstacle_cm", OBSTACLE_CM);
  j.field("sonar_max_cm", SONAR_MAX_CM).field("goal_lease_ms", GOAL_LEASE_MS).field("goal_max_cm", GOAL_MAX_CM);
  j.field("goal_max_deg", GOAL_MAX_DEG).field("line_max_ms", LINE_MAX_MS).field("servo_max_deg", SERVO_MAX_DEG);
  j.end();
  j.beginObject("geometry");
  j.field("wheel_mm", WHEEL_DIAMETER_MM, 1).field("track_mm", TRACK_WIDTH_MM, 1);
  j.field("ticks_per_rev", ENC_TICKS_PER_REV);
  j.end();
  j.end();
  return jsonText(j);
}

// ---------- HTTP ----------
// 页面以 gzip 形式存在闪存里（web_page.h 由 web/build.py 生成），浏览器收到后自己解压，
// 传输量约为原文的三分之一。no-cache：浏览器每次都重新取，刷固件后不会看到旧页面。
// 网页不许被别的网站用 iframe 嵌入（防点击劫持：嵌入后的点击是同源请求，X-Wyvern 头挡不住），
// 也不带 Referer（地址里可能有 ?token=）
void handleRoot() {
  http.sendHeader("X-Frame-Options", "DENY");
  http.sendHeader("Content-Security-Policy", "frame-ancestors 'none'");
  http.sendHeader("Referrer-Policy", "no-referrer");
  http.sendHeader("Content-Encoding", "gzip");
  http.sendHeader("Cache-Control", "no-cache");
  http.send_P(200, "text/html; charset=utf-8", (const char*)INDEX_HTML_GZ, INDEX_HTML_GZ_LEN);
}

// 会让车动的请求必须带 CLIENT_HEADER（防局域网内跨站触发）。
// Velxio 网关是否转发自定义请求头未验证，仿真模式下不强制。
bool clientOk() {
#if CAR_SIM_MODE
  return true;
#else
  return http.hasHeader(CLIENT_HEADER);
#endif
}

uint32_t ipToU32(const IPAddress& ip) { return auth::ip4(ip[0], ip[1], ip[2], ip[3]); }

// 请求是否来自小车自己的热点（WPA2 已鉴权）。仿真模式只有 STA，一律按家庭网络处理。
bool fromAccessPoint(const IPAddress& remote) {
#if CAR_SIM_MODE
  (void)remote;
  return false;
#else
  uint32_t sta = WiFi.status() == WL_CONNECTED ? ipToU32(WiFi.localIP()) : 0;
  return auth::viaAccessPoint(ipToU32(remote), ipToU32(WiFi.softAPIP()), sta, auth::ip4(255, 255, 255, 0));
#endif
}

auth::Access checkAccess(const IPAddress& remote, const char* token) {
  return auth::checkControl(fromAccessPoint(remote), CAR_SIM_MODE, API_TOKEN, token, authThrottle, millis());
}

// 口令优先取 X-Token 头（AI 网关），其次 ?token=（浏览器页面）
auth::Access httpAccess() {
  String token = http.hasHeader("X-Token") ? http.header("X-Token") : http.arg("token");
  return checkAccess(http.client().remoteIP(), token.c_str());
}

bool authorized() { return httpAccess() == auth::Access::Allowed; }

// 鉴权 + 防跨站；通过时顺便为闭环动作和循迹续期
bool guard() {
  if (!clientOk()) {
    http.send(403, "text/plain", "missing " CLIENT_HEADER " header");
    return false;
  }
  auth::Access a = httpAccess();
  if (a != auth::Access::Allowed) {
    http.send(auth::httpStatus(a), "text/plain", auth::message(a));
    return false;
  }
  leaseMs = millis();
  return true;
}

void sendStatus() { http.send(200, "application/json", statusJson()); }

// {"error": msg}，msg 里的引号等字符会被转义
String errorJson(const char* msg) {
  wyvern::JsonBuffer<128> j;
  j.beginObject().field("error", msg).end();
  return jsonText(j);
}

void sendError(int code, const char* msg) { http.send(code, "application/json", errorJson(msg)); }

// 查询参数严格解析：没带时用默认值；带了但格式不对或超范围时回 400 并返回 false，调用方直接 return。
bool argInt(const char* name, long lo, long hi, long fallback, int& out) {
  long v = fallback;
  if (http.hasArg(name) && !proto::parseIntArg(http.arg(name).c_str(), lo, hi, &v)) {
    char msg[64];
    snprintf(msg, sizeof(msg), "bad %s (integer %ld..%ld)", name, lo, hi);
    sendError(400, msg);
    return false;
  }
  out = (int)v;
  return true;
}

bool argFloat(const char* name, float lo, float hi, float fallback, float& out) {
  float v = fallback;
  if (http.hasArg(name) && !proto::parseFloatArg(http.arg(name).c_str(), lo, hi, &v)) {
    char msg[64];
    snprintf(msg, sizeof(msg), "bad %s (number %g..%g)", name, (double)lo, (double)hi);
    sendError(400, msg);
    return false;
  }
  out = v;
  return true;
}

void handleDrive() {
  if (!guard()) return;
  if (!parseCommand(http.arg("c").c_str(), FAILSAFE_MS)) {
    http.send(400, "text/plain", "bad command");
    return;
  }
  sendStatus();
}

// 读状态：不需要请求头。/status 给手机页面用；/api/status 给 AI 网关用，
// 带了合法请求头时为闭环动作和循迹续期（手机页面轮询不会替失联的网关续期）
void handleStatus() { sendStatus(); }

void handleApiStatus() {
  if (clientOk() && authorized()) leaseMs = millis();
  sendStatus();
}

void handleInfo() { http.send(200, "application/json", infoJson()); }

// ---------- AI / 程序控制接口 /api/* ----------
// GET /api/drive?x=0&y=100&speed=60&ms=800&avoid=1：按摇杆量走 ms 毫秒后自动停
void handleApiDrive() {
  if (!guard()) return;
  int x, y, speed, ms, avoid;
  if (!argInt("x", -100, 100, 0, x) || !argInt("y", -100, 100, 0, y) ||
      !argInt("speed", 0, 100, cmd.speed, speed) || !argInt("ms", 0, API_MAX_MS, FAILSAFE_MS, ms) ||
      !argInt("avoid", 0, 1, 1, avoid))
    return;
  setCommand(x, y, speed, avoid != 0, (uint32_t)ms);
  sendStatus();
}

// 停车不设门槛：不要口令、不要请求头。让车更安全的操作谁都可以做。
void handleApiStop() {
  stopNow();
  sendStatus();
}

// 闭环动作：需要码盘。启动后调用方每隔 < GOAL_LEASE_MS 读一次 /api/status，直到 goal.st 不再是 run
void startGoal(wyvern::DriveGoal::Kind kind, int dir, long ticks, int speedPct, uint32_t timeoutMs) {
  endGoalAndLine(wyvern::DriveGoal::Cancelled);
  centerServo();
  setCommand(0, 0, cmd.speed, true, 0);
  long tl, tr;
  readTicks(tl, tr);
  goal.start(kind, dir, ticks, cruiseDuty(speedPct), tl, tr, millis(), timeoutMs);
}

void handleApiMove() {
  if (!guard()) return;
#if ENABLE_ENCODERS
  float cm;
  int speed;
  if (!argFloat("cm", -(float)GOAL_MAX_CM, (float)GOAL_MAX_CM, 0, cm) || !argInt("speed", 0, 100, 60, speed)) return;
  long ticks = wyvern::ticksForDistance(cm, kMmPerTick);
  uint32_t timeout = (uint32_t)min(60000.0f, 2000 + fabsf(cm) * 200);  // 按 ≥5cm/s 估算上限
  startGoal(wyvern::DriveGoal::Straight, cm >= 0 ? 1 : -1, ticks, speed, timeout);
  sendStatus();
#else
  sendError(501, "encoders disabled");
#endif
}

void handleApiTurn() {
  if (!guard()) return;
#if ENABLE_ENCODERS
  float deg;
  int speed;
  if (!argFloat("deg", -(float)GOAL_MAX_DEG, (float)GOAL_MAX_DEG, 0, deg) || !argInt("speed", 0, 100, 50, speed))
    return;
  long ticks = wyvern::ticksForSpin(deg, TRACK_WIDTH_MM, kMmPerTick);
  uint32_t timeout = (uint32_t)min(60000.0f, 2000 + fabsf(deg) * 40);
  startGoal(wyvern::DriveGoal::Spin, deg >= 0 ? 1 : -1, ticks, speed, timeout);
  sendStatus();
#else
  sendError(501, "encoders disabled");
#endif
}

void handleApiPoseReset() {
  if (!guard()) return;
  pose = wyvern::Pose();
  sendStatus();
}

// 循迹：GET /api/line?speed=50&ms=20000，同样需要续期
void handleApiLine() {
  if (!guard()) return;
#if ENABLE_LINE
  int speed, ms;
  if (!argInt("speed", 0, 100, 50, speed) || !argInt("ms", 0, LINE_MAX_MS, 20000, ms)) return;
  endGoalAndLine(wyvern::DriveGoal::Cancelled);
  centerServo();
  setCommand(0, 0, cmd.speed, true, 0);
  mode = Mode::Line;
  lineRun.speed = wyvern::clamp(speed, 20, 100);
  lineRun.window.grant(millis(), (uint32_t)ms);
  lineRun.lostSince = 0;
  lineRun.lastSide = 0;
  lineRun.result = "run";
  sendStatus();
#else
  sendError(501, "line sensors disabled");
#endif
}

// 扫描：GET /api/scan?from=-60&to=60&step=20 开始；GET /api/scan/result 取结果。扫描期间车保持停止。
void handleApiScan() {
  if (!guard()) return;
#if ENABLE_SERVO && ENABLE_ULTRASONIC
  int from, to, step;
  if (!argInt("from", -SERVO_MAX_DEG, SERVO_MAX_DEG, -60, from) || !argInt("to", -SERVO_MAX_DEG, SERVO_MAX_DEG, 60, to) ||
      !argInt("step", -90, 90, 20, step))
    return;
  step = wyvern::clamp(abs(step), 5, 90);
  if (to < from) {
    int t = from;
    from = to;
    to = t;
  }
  stopNow();
  scan.from = from;
  scan.step = step;
  scan.n = (uint8_t)min(32, (to - from) / step + 1);
  scan.idx = 0;
  scan.busy = true;
  servoWrite(from);
  scan.settle.grant(millis(), SERVO_SETTLE_MS * 3);  // 第一次转动幅度大，多等一会
  sendStatus();
#else
  sendError(501, "servo disabled");
#endif
}

void handleApiScanResult() {
  Json j;
  j.beginObject().field("busy", scan.busy ? 1 : 0).beginArray("pts");
  uint8_t done = scan.busy ? scan.idx : scan.n;
  for (uint8_t i = 0; i < done; i++) j.beginArray().value(scan.angle[i]).value(scan.cm[i], 1).end();
  j.end().end();
  http.send(200, "application/json", jsonText(j));
}

// ---------- 串口指令（仿真和调试用）----------
// 在串口监视器输入同样的 "x,y,speed,avoid"，例如 0,100,70,1 前进、0,0,70,1 停车；info 查看配置。
// 网页每 100ms 发一次心跳，所以网页指令 FAILSAFE_MS 后失效；串口是手敲的，保持 SERIAL_HOLD_MS。
// 超长的行整行丢弃，不会把截断的半截当成指令执行。
wyvern::LineReader<48> serialLine;

void pollSerial() {
  while (serialLine.poll(Serial)) {
    const char* line = serialLine.line();
    if (strcmp(line, "info") == 0) Serial.println(infoJson());
    else if (parseCommand(line, SERIAL_HOLD_MS)) Serial.println("[serial] ok");
    else Serial.println("格式：x,y,speed,avoid  例如 0,100,70,1；输入 info 查看配置");
  }
}

// ---------- WiFi ----------
// 无线升级开始前：停车、清零输出、关掉电机驱动。升级期间 loop 不跑，指令全部作废。
void otaStopCar() {
  stopNow();
  output.left = output.right = 0;
  leftMotor.set(0);
  rightMotor.set(0);
  digitalWrite(PIN_STBY, LOW);
}

// 升级失败、继续用旧固件：重新使能电机驱动（指令早已过期，车不会自己动）
void otaResumeCar() { digitalWrite(PIN_STBY, HIGH); }

// 车停着、没有未过期的指令、也没在扫描时才允许无线升级：wyvern_ota.h 只在空闲时打开端口，
// 车在跑的时候网络上的人没法通过 OTA 握手卡住控制循环
bool otaIdle() { return output.left == 0 && output.right == 0 && remainingMs() == 0 && !scan.busy; }

void startMdns() {
  if (MDNS.begin(MDNS_NAME)) {
    MDNS.addService("http", "tcp", HTTP_PORT);
    Serial.printf("[mdns] http://%s.local\n", MDNS_NAME);
  }
#if ENABLE_OTA && !CAR_SIM_MODE
  wyvern::ota::begin(MDNS_NAME, OTA_PASSWORD, otaStopCar, otaResumeCar);
#endif
}

void startWifi() {
#if CAR_SIM_MODE
  WiFi.mode(WIFI_STA);
  WiFi.begin(SIM_STA_SSID, SIM_STA_PASS);
  Serial.print("[wifi] 连接仿真网络");
  while (WiFi.status() != WL_CONNECTED) {
    delay(300);
    Serial.print('.');
  }
  Serial.printf("\n[wifi] 已连接，IP：%s\n", WiFi.localIP().toString().c_str());
#else
  bool useHome = strlen(HOME_WIFI_SSID) > 0;
  // 热点始终开启，手机直连永远可用；配置了家里 WiFi 时同时接入（AP+STA）。
  // 注意：接入家庭网络后，热点会跟随路由器的信道。
  WiFi.mode(useHome ? WIFI_AP_STA : WIFI_AP);
  WiFi.softAP(AP_SSID, AP_PASSWORD, AP_CHANNEL);
  WiFi.setSleep(false);  // 关闭省电，降低控制延迟
  Serial.printf("[wifi] 热点 %s 已开启，手机连上后打开 http://%s\n", AP_SSID,
                WiFi.softAPIP().toString().c_str());
  if (useHome) {
    WiFi.setAutoReconnect(true);
    WiFi.begin(HOME_WIFI_SSID, HOME_WIFI_PASS);
    Serial.printf("[wifi] 连接家里 WiFi %s", HOME_WIFI_SSID);
    uint32_t t0 = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - t0 < STA_CONNECT_TIMEOUT_MS) {
      delay(250);
      Serial.print('.');
    }
    if (WiFi.status() == WL_CONNECTED) {
      Serial.printf("\n[wifi] 已接入家庭网络，IP：%s\n", WiFi.localIP().toString().c_str());
    } else {
      Serial.println("\n[wifi] 暂未连上，后台会继续重试；热点不受影响");
    }
  }
#endif
  startMdns();
}

#if !CAR_SIM_MODE
// WebSocket 只接受来自小车自己页面的连接：Origin 的主机名须是热点 IP、家庭网络 IP 或 mDNS 名。
// 只比主机名不比端口（页面在 80，WS 在 81）。没有 Origin 头的非浏览器客户端放行。
bool originAllowed(const String& origin) {
  int start = origin.indexOf("://");
  String host = start >= 0 ? origin.substring(start + 3) : origin;
  int end = host.indexOf(':');
  if (end < 0) end = host.indexOf('/');
  if (end >= 0) host = host.substring(0, end);
  return host == WiFi.softAPIP().toString() ||
         (WiFi.status() == WL_CONNECTED && host == WiFi.localIP().toString()) ||
         host.equalsIgnoreCase(MDNS_NAME ".local");
}
#endif

// 开机时提醒不安全的默认配置
void warnInsecureDefaults() {
#if !CAR_SIM_MODE
  if (strcmp(AP_PASSWORD, AP_DEFAULT_PASSWORD) == 0)
    Serial.println("[安全] 热点仍是公开的默认密码，附近的人都能连上并控制小车；请在 secrets.h 里设置 AP_PASSWORD");
  if (strlen(HOME_WIFI_SSID) > 0 && strlen(API_TOKEN) == 0)
    Serial.println("[安全] 没有设置 API_TOKEN：家庭网络上只能读状态，不能控制；在 secrets.h 里设置后 AI 网关才能开车");
#else
  if (strlen(API_TOKEN) == 0) Serial.println("[安全] 仿真模式未设置 API_TOKEN，控制接口对网关开放");
#endif
}

// 控制周期看门狗在独立任务里调用：只做引脚操作。STBY 拉低后 TB6612 输出高阻，电机立即失去驱动；
// 同时把两路设为短路刹车（HBridgeMotor::set(0) 只写引脚和 PWM），接 L298N 等没有 STBY 的驱动板时也能停下
void brakeFromGuard() {
  digitalWrite(PIN_STBY, LOW);
  leftMotor.set(0);
  rightMotor.set(0);
}

void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.println("\n== Wyvern 智能小车 " FW_VERSION " ==");

  pinMode(PIN_STATUS_LED, OUTPUT);
  // 先把两路电机设为刹车，再使能驱动芯片，避免上电瞬间方向脚悬空导致电机抽动
  leftMotor.begin(PWM_FREQ_HZ);
  rightMotor.begin(PWM_FREQ_HZ);
  pinMode(PIN_STBY, OUTPUT);
  digitalWrite(PIN_STBY, HIGH);
#if ENABLE_ULTRASONIC
  if (!sonar.begin()) Serial.println("[sonar] Echo 脚不支持中断，改用阻塞测距");
#endif
#if ENABLE_ENCODERS
  if (!encLeft.begin() || !encRight.begin()) Serial.println("[enc] 码盘引脚不支持中断，检查 PIN_ENC_*");
#endif
#if ENABLE_SERVO
  if (servo.begin(PIN_SERVO, kServoMinUs, kServoMaxUs)) servoWrite(0);
  else Serial.println("[servo] 舵机 PWM 初始化失败");
#endif
#if ENABLE_LINE
  pinMode(PIN_LINE_LEFT, INPUT);
  pinMode(PIN_LINE_CENTER, INPUT);
  pinMode(PIN_LINE_RIGHT, INPUT);
#endif
  goalParams.minDuty = MIN_DUTY + 10;

  startWifi();
  warnInsecureDefaults();

  http.on("/", handleRoot);
  http.on("/drive", handleDrive);
  http.on("/status", handleStatus);
  http.on("/api/status", handleApiStatus);
  http.on("/api/info", handleInfo);
  http.on("/api/drive", handleApiDrive);
  http.on("/api/stop", handleApiStop);
  http.on("/api/move", handleApiMove);
  http.on("/api/turn", handleApiTurn);
  http.on("/api/pose/reset", handleApiPoseReset);
  http.on("/api/line", handleApiLine);
  http.on("/api/scan", handleApiScan);
  http.on("/api/scan/result", handleApiScanResult);
  const char* headerKeys[] = {"X-Token", CLIENT_HEADER};
  http.collectHeaders(headerKeys, 2);
  http.onNotFound([] { http.send(404, "text/plain", "not found"); });
  http.begin();

#if !CAR_SIM_MODE
  ws.begin();
  ws.onValidateHttpHeader(
      [](String name, String value) { return !name.equalsIgnoreCase("Origin") || originAllowed(value); },
      nullptr, 0);
  // 用 lambda 而不是独立函数：Arduino 会给 .ino 里的函数自动生成原型，
  // 放在 #if 外面，仿真模式下 WStype_t 未定义会编译失败。
  // 鉴权在连接时做一次：热点客户端放行，家庭网络客户端须在 URL 里带 ?token=。
  // 未通过的连接直接断开；只有通过鉴权的客户端断开时才停车（否则谁都能靠反复连断来干扰）。
  ws.onEvent([](uint8_t num, WStype_t type, uint8_t* payload, size_t len) {
    static uint32_t authed = 0;  // 第 num 位 = 第 num 个客户端已通过鉴权
    uint32_t bit = num < 32 ? (1u << num) : 0;
    switch (type) {
      case WStype_CONNECTED: {
        char token[72];
        proto::queryParam((const char*)payload, len, "token", token, sizeof(token));
        auth::Access a = checkAccess(ws.remoteIP(num), token);
        if (a == auth::Access::Allowed && bit) {
          authed |= bit;
          Serial.printf("[ws] 客户端 %u 已连接\n", num);
        } else {
          authed &= ~bit;
          Serial.printf("[ws] 客户端 %u 被拒绝：%s\n", num, auth::message(a));
          ws.sendTXT(num, errorJson(auth::message(a)).c_str());
          ws.disconnect(num);
        }
        break;
      }
      case WStype_DISCONNECTED:
        if (authed & bit) {
          authed &= ~bit;
          Serial.printf("[ws] 客户端 %u 断开\n", num);
          setCommand(0, 0, cmd.speed, cmd.avoid, 0);  // 断开立即停车，不等超时
        }
        break;
      case WStype_TEXT: {
        if (!(authed & bit)) break;
        // 和 HTTP 一样严格：超长或中间夹着 '\0' 的消息整条丢弃，不截断后再解析
        if (len > proto::MAX_CMD_LEN || memchr(payload, 0, len) != nullptr) break;
        char buf[proto::MAX_CMD_LEN + 1];
        memcpy(buf, payload, len);
        buf[len] = '\0';
        parseCommand(buf, FAILSAFE_MS);
        break;
      }
      default:
        break;
    }
  });
#endif
  // 仿真器时序不稳定，不开任务看门狗，只保留控制周期看门狗
  ctrlGuard.begin(brakeFromGuard, CTRL_STALL_MS, !CAR_SIM_MODE);
  Serial.println("[ok] 就绪");
}

// ---------- 控制周期中的各个部分 ----------
void updateOdometry() {
#if ENABLE_ENCODERS
  long tl, tr;
  readTicks(tl, tr);
  long dl = tl - ticksL, dr = tr - ticksR;
  ticksL = tl;
  ticksR = tr;
  if (output.left != 0) dirL = output.left > 0 ? 1 : -1;  // 停车后轮子惯性滑行，沿用最后方向
  if (output.right != 0) dirR = output.right > 0 ? 1 : -1;
  if (dl || dr) wyvern::integrate(pose, dl * kMmPerTick * dirL, dr * kMmPerTick * dirR, TRACK_WIDTH_MM);
#endif
}

void updateBattery(uint32_t now) {
#if ENABLE_BATTERY
  static uint32_t last = 0;
  if (now - last < 250) return;
  last = now;
  batV = batFilter.update(wyvern::batteryVolts(analogReadMilliVolts(PIN_BATTERY), BAT_R_HIGH, BAT_R_LOW));
  wyvern::BatteryLevel prev = batLevel;
  batLevel = wyvern::classifyBattery(batV, batLevel, BAT_LOW_V, BAT_CRITICAL_V, BAT_HYSTERESIS_V);
  if (batLevel != prev) Serial.printf("[bat] %.2fV %s\n", batV, wyvern::batteryLevelName(batLevel));
#else
  (void)now;
#endif
}

void updateScan(uint32_t now) {
#if ENABLE_SERVO && ENABLE_ULTRASONIC
  if (!scan.busy || scan.settle.active(now)) return;
  scan.angle[scan.idx] = (int16_t)servoAngle;
  scan.cm[scan.idx] = sonar.measureNow();
  scan.idx++;
  if (scan.idx < scan.n) {
    servoWrite(scan.from + scan.idx * scan.step);
    scan.settle.grant(now, SERVO_SETTLE_MS);
  } else {
    scan.busy = false;
    centerServo();
  }
#else
  (void)now;
#endif
}

wyvern::Wheels lineTarget(uint32_t now) {
#if ENABLE_LINE
  if (!lineRun.window.active(now)) {
    mode = Mode::Manual;
    lineRun.result = "done";
    return wyvern::Wheels{0, 0};
  }
  bool l = digitalRead(PIN_LINE_LEFT) == LINE_ON_LEVEL;
  bool c = digitalRead(PIN_LINE_CENTER) == LINE_ON_LEVEL;
  bool r = digitalRead(PIN_LINE_RIGHT) == LINE_ON_LEVEL;
  lineRun.sensors = (uint8_t)((l << 2) | (c << 1) | r);
  wyvern::LineDecision d = wyvern::lineSteer(l, c, r, lineRun.lastSide);
  lineRun.lastSide = d.lastSide;
  if (d.lost) {
    if (!lineRun.lostSince) lineRun.lostSince = now;
    if (now - lineRun.lostSince > LINE_LOST_MS || (d.x == 0 && d.y == 0)) {
      mode = Mode::Manual;
      lineRun.result = "lost";
      return wyvern::Wheels{0, 0};
    }
  } else {
    lineRun.lostSince = 0;
  }
  const wyvern::DriveLimits lim{0, MAX_DUTY, MIN_DUTY};  // 循迹的转向量是算出来的，不需要死区
  return wyvern::arcadeMix(d.x, d.y, lineRun.speed, lim);
#else
  (void)now;
  mode = Mode::Manual;
  return wyvern::Wheels{0, 0};
#endif
}

void loop() {
  http.handleClient();
#if !CAR_SIM_MODE
  ws.loop();
#endif
  pollSerial();
#if !CAR_SIM_MODE
  wyvern::ota::handle(otaIdle());  // 没开 OTA 也要调用：负责确认刚升级的固件（见 wyvern_ota.h）
#endif

  uint32_t now = millis();
  authThrottle.tick(now);
  updateBattery(now);
  updateScan(now);
  frontCm = -1;
#if ENABLE_ULTRASONIC
  if (!scan.busy) {
    sonar.update(now);
    // 用租约而不是“到期时刻”比较：有符号差在舵机久不动（约 24.8 天）后会变号，误判成没回正
    bool facingFront = servoAngle == 0 && !servoSettling.active(now);
    if (facingFront) frontCm = sonar.cm();
  }
#endif

  // 10ms 控制周期
  static uint32_t lastCtrl = 0;
  if (now - lastCtrl >= 10) {
    lastCtrl = now;
    if (ctrlGuard.tripped()) {
      // 看门狗刚因控制周期卡住而刹车：取消当前所有动作，从停止状态重新开始，再重新使能驱动
      stopNow();
      output = wyvern::Wheels{0, 0};
      leftMotor.set(0);
      rightMotor.set(0);
      digitalWrite(PIN_STBY, HIGH);
      ctrlGuard.rearm();
      Serial.printf("[guard] 控制周期停顿超过 %d ms，已刹车并取消当前动作\n", CTRL_STALL_MS);
    }
    updateOdometry();

    bool alive = hasClient && (now - lastCmdMs < cmdHoldMs);
    bool leased = now - leaseMs < GOAL_LEASE_MS;
    bool avoid = cmd.avoid;
    bool obstacle = frontCm > 0 && frontCm < OBSTACLE_CM;

    if (scan.busy) {
      target = wyvern::Wheels{0, 0};
    } else if (goal.running()) {
      avoid = true;
      if (!leased) goal.cancel(wyvern::DriveGoal::Cancelled);
      else if (goal.forward() && obstacle) goal.cancel(wyvern::DriveGoal::Blocked);
      long tl, tr;
      readTicks(tl, tr);
      target = goal.step(tl, tr, now, goalParams);
    } else if (mode == Mode::Line) {
      avoid = true;
      if (!leased) {
        mode = Mode::Manual;
        lineRun.result = "cancel";
        target = wyvern::Wheels{0, 0};
      } else {
        target = lineTarget(now);
      }
    } else if (alive) {
      target = wyvern::arcadeMix(cmd.x, cmd.y, cmd.speed, kJoyLimits);
    } else {
      target = wyvern::Wheels{0, 0};
    }

    if (batLevel == wyvern::BatteryLevel::Critical) target = wyvern::Wheels{0, 0};  // 电量过低：保护电池，拒绝行驶

    blocked = avoid && obstacle && wyvern::isNetForward(target);
    target = wyvern::blockForward(target, blocked);

    // 被拦截或急停时直接刹停，不走斜坡
    bool hard = estop || blocked;
    estop = false;
    output.left = hard && target.left == 0 ? 0 : wyvern::rampToward(output.left, target.left, RAMP_STEP);
    output.right = hard && target.right == 0 ? 0 : wyvern::rampToward(output.right, target.right, RAMP_STEP);
    leftMotor.set(output.left);
    rightMotor.set(output.right);
    ctrlGuard.beat(output.left != 0 || output.right != 0);

    // 状态灯：正在执行指令时常亮，否则 1Hz 慢闪
    bool busy = alive || goal.running() || mode == Mode::Line || scan.busy;
    digitalWrite(PIN_STATUS_LED, busy ? HIGH : ((now / 500) % 2));
  }

#if SERIAL_STATUS_MS
  // 轮速或拦截状态变化时打印到串口，方便仿真时观察
  static uint32_t lastLog = 0;
  static wyvern::Wheels logged{0, 0};
  static bool loggedBlocked = false;
  if (now - lastLog >= SERIAL_STATUS_MS &&
      (output.left != logged.left || output.right != logged.right || blocked != loggedBlocked)) {
    lastLog = now;
    logged = output;
    loggedBlocked = blocked;
    Serial.println(statusJson());
  }
#endif

#if !CAR_SIM_MODE
  static uint32_t lastPush = 0;
  if (now - lastPush >= STATUS_PERIOD_MS && ws.connectedClients() > 0) {
    lastPush = now;
    String s = statusJson();
    ws.broadcastTXT(s);
  }
#endif
}
