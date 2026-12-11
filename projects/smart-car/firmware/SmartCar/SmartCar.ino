// Wyvern 智能小车：ESP32 + TB6612FNG + 两个直流减速电机 + HC-SR04
// 可选模块：测速码盘、电池电压检测、舵机云台、三路红外循迹（config.h 里逐个开启）。
//
// 手机连上小车的 WiFi 热点，浏览器打开 http://192.168.4.1 ，用网页摇杆遥控。
// 配置了家里 WiFi（secrets.h）时同时接入家庭网络，可用 http://wyvern-car.local 访问，
// 供电脑上的 AI 网关（../ai-bridge）通过 /api/* 控制。
//
// 控制链路（每 10ms 一次）：
//   扫描中 → 停车
//   闭环动作（/api/move、/api/turn）→ cl::step() 按码盘脉冲走准距离/角度
//   循迹模式（/api/line）→ lineSteer() → drive::mix()
//   手动（网页摇杆 / 串口 / /api/drive）→ drive::mix()
//   → 电池过低拦截 → 避障拦截 → 斜坡限速 → TB6612 PWM
// 安全：每条指令都有有效期，过期自动停车（网页 FAILSAFE_MS；/api/drive 自带时长，最长 API_MAX_MS；
//       闭环动作和循迹需调用方持续读状态续期，GOAL_LEASE_MS 内没有续期即停）；
//       避障和电池保护在板子上执行，不依赖手机或 AI。

#include <stdarg.h>
#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include "ota.h"
#include "config.h"
#include "battery.h"
#include "closed_loop.h"
#include "drive.h"
#include "encoders.h"
#include "line.h"
#include "motor.h"
#include "odometry.h"
#include "pan_servo.h"
#include "sonar.h"
#include "web_page.h"

#if !CAR_SIM_MODE
#include <WebSocketsServer.h>
WebSocketsServer ws(WS_PORT);
#endif

WebServer http(HTTP_PORT);
Motor leftMotor(PIN_PWMA, PIN_AIN1, PIN_AIN2, 0, INVERT_LEFT);
Motor rightMotor(PIN_PWMB, PIN_BIN1, PIN_BIN2, 1, INVERT_RIGHT);
Sonar sonar;
PanServo servo;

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
Wheels target{0, 0}, output{0, 0};
bool blocked = false;
bool estop = false;          // 急停：本周期直接清零输出，不走斜坡
float frontCm = -1;          // 正前方距离；舵机没朝前或在扫描时为 -1

// 闭环动作与循迹：需要调用方续期（leaseMs）
cl::Goal goal;
cl::Params clParams;
uint32_t leaseMs = 0;
Mode mode = Mode::Manual;
struct LineRun {
  int speed = 50;
  uint32_t untilMs = 0;
  uint32_t lostSince = 0;
  int8_t lastSide = 0;
  const char* result = "";   // run / done / lost / cancel
  uint8_t sensors = 0;       // bit2 左、bit1 中、bit0 右
} lineRun;

// 里程计
Pose pose;
long ticksL = 0, ticksR = 0;
int8_t dirL = 1, dirR = 1;   // 码盘不分方向，用最近一次下发的方向
const float kMmPerTick = odo::mmPerTick(WHEEL_DIAMETER_MM, ENC_TICKS_PER_REV);

// 电池
float batV = 0;
BatteryLevel batLevel = BatteryLevel::Unknown;

// 扫描
struct Scan {
  bool busy = false;
  int from = -60, step = 20;
  uint8_t n = 0, idx = 0;
  uint32_t nextMs = 0;
  int16_t angle[32];
  float cm[32];
} scan;
uint32_t servoSettleUntil = 0;

// ---------- 指令 ----------
void endGoalAndLine(cl::State why) {
  cl::cancel(goal, why);
  if (mode == Mode::Line) {
    mode = Mode::Manual;
    lineRun.result = "cancel";
  }
}

void centerServo() {
  if (servo.angle() != 0) {
    servo.write(0);
    servoSettleUntil = millis() + SERVO_SETTLE_MS * 2;
  }
}

// 手动指令（网页、串口、/api/drive）都走这里；holdMs 是这条指令的有效期，过期即停车。
// 让车动的手动指令会取消正在进行的闭环动作和循迹。
void setCommand(int x, int y, int speed, bool avoid, uint32_t holdMs) {
  if (x != 0 || y != 0) {
    endGoalAndLine(cl::State::Cancelled);
    centerServo();
  }
  cmd.x = drive::clampi(x, -100, 100);
  cmd.y = drive::clampi(y, -100, 100);
  cmd.speed = drive::clampi(speed, 0, 100);
  cmd.avoid = avoid;
  lastCmdMs = millis();
  cmdHoldMs = holdMs;
  hasClient = true;
}

// 文本格式 "x,y,speed,avoid"，网页和串口用
bool parseCommand(const char* s, uint32_t holdMs) {
  int x, y, sp, av;
  if (sscanf(s, "%d,%d,%d,%d", &x, &y, &sp, &av) != 4) return false;
  setCommand(x, y, sp, av != 0, holdMs);
  return true;
}

void stopNow() {
  endGoalAndLine(cl::State::Cancelled);
  setCommand(0, 0, cmd.speed, cmd.avoid, 0);
  estop = true;
}

uint32_t remainingMs() {
  uint32_t elapsed = millis() - lastCmdMs;
  return (hasClient && elapsed < cmdHoldMs) ? cmdHoldMs - elapsed : 0;
}

int cruiseDuty(int speedPct) {
  int d = MAX_DUTY * drive::clampi(speedPct, 0, 100) / 100;
  return d < MIN_DUTY + 20 ? MIN_DUTY + 20 : d;
}

// ---------- JSON ----------
struct JsonBuf {
  char buf[420];
  size_t n = 0;
  void add(const char* fmt, ...) {
    if (n >= sizeof(buf)) return;
    va_list ap;
    va_start(ap, fmt);
    int w = vsnprintf(buf + n, sizeof(buf) - n, fmt, ap);
    va_end(ap);
    if (w > 0) n += (size_t)w;
  }
};

// 基础字段（一直有）：l/r 左右轮占空比；d 正前方距离 cm（-1 未测到）；b 是否因障碍拦截了前进；
//   rem 当前手动指令剩余 ms；ip 家庭网络 IP；mode manual/line
// 可选字段：goal 闭环动作 {k,st,p(‰)}；odo [x_cm,y_cm,heading]；bat 伏数与 batl 分级；
//   line 循迹 {st,s(传感器位)}；scan 扫描中为 1
String statusJson() {
  JsonBuf j;
  j.add("{\"l\":%d,\"r\":%d,\"d\":%.1f,\"b\":%d,\"rem\":%u,\"ip\":\"%s\",\"mode\":\"%s\"",
        output.left, output.right, frontCm, blocked ? 1 : 0, (unsigned)remainingMs(),
        WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString().c_str() : "",
        mode == Mode::Line ? "line" : "manual");
  if (goal.kind != cl::Kind::None) {
    long tl, tr;
    enc::read(tl, tr);
    j.add(",\"goal\":{\"k\":\"%s\",\"st\":\"%s\",\"p\":%d}",
          goal.kind == cl::Kind::Straight ? "move" : "turn", cl::stateName(goal.state),
          cl::progressPermille(goal, tl, tr));
  }
#if ENABLE_ENCODERS
  j.add(",\"odo\":[%.1f,%.1f,%.1f]", pose.x, pose.y, pose.heading);
#endif
#if ENABLE_BATTERY
  j.add(",\"bat\":%.2f,\"batl\":\"%s\"", batV, batteryLevelName(batLevel));
#endif
#if ENABLE_LINE
  if (lineRun.result[0]) j.add(",\"line\":{\"st\":\"%s\",\"s\":%u}", lineRun.result, lineRun.sensors);
#endif
  if (scan.busy) j.add(",\"scan\":1");
  j.add("}");
  return String(j.buf);
}

// 固件能力与参数，AI 网关据此决定给模型哪些工具、用什么限值
String infoJson() {
  JsonBuf j;
  j.add("{\"fw\":\"%s\",\"sim\":%d,", FW_VERSION, CAR_SIM_MODE);
  j.add("\"features\":{\"ultrasonic\":%d,\"encoders\":%d,\"battery\":%d,\"servo\":%d,\"line\":%d,\"ws\":%d},",
        ENABLE_ULTRASONIC, ENABLE_ENCODERS, ENABLE_BATTERY, ENABLE_SERVO && ENABLE_ULTRASONIC, ENABLE_LINE,
        !CAR_SIM_MODE);
  j.add("\"limits\":{\"api_max_ms\":%d,\"failsafe_ms\":%d,\"obstacle_cm\":%d,\"sonar_max_cm\":400,"
        "\"goal_lease_ms\":%d,\"goal_max_cm\":%d,\"goal_max_deg\":%d,\"line_max_ms\":%d,\"servo_max_deg\":%d},",
        API_MAX_MS, FAILSAFE_MS, OBSTACLE_CM, GOAL_LEASE_MS, GOAL_MAX_CM, GOAL_MAX_DEG, LINE_MAX_MS, SERVO_MAX_DEG);
  j.add("\"geometry\":{\"wheel_mm\":%.1f,\"track_mm\":%.1f,\"ticks_per_rev\":%d}}",
        WHEEL_DIAMETER_MM, TRACK_WIDTH_MM, ENC_TICKS_PER_REV);
  return String(j.buf);
}

// ---------- HTTP ----------
// 页面以 gzip 形式存在闪存里（web_page.h 由 web/build.py 生成），浏览器收到后自己解压，
// 传输量约为原文的三分之一。no-cache：浏览器每次都重新取，刷固件后不会看到旧页面。
void handleRoot() {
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

bool authorized() {
  if (strlen(API_TOKEN) == 0) return true;
  return http.header("X-Token") == API_TOKEN || http.arg("token") == API_TOKEN;
}

// 鉴权 + 防跨站；通过时顺便为闭环动作和循迹续期
bool guard() {
  if (!clientOk()) {
    http.send(403, "text/plain", "missing " CLIENT_HEADER " header");
    return false;
  }
  if (!authorized()) {
    http.send(401, "text/plain", "unauthorized");
    return false;
  }
  leaseMs = millis();
  return true;
}

void sendStatus() { http.send(200, "application/json", statusJson()); }

void sendError(int code, const char* msg) {
  char buf[96];
  snprintf(buf, sizeof(buf), "{\"error\":\"%s\"}", msg);
  http.send(code, "application/json", buf);
}

int argInt(const char* name, int fallback) {
  return http.hasArg(name) ? http.arg(name).toInt() : fallback;
}

float argFloat(const char* name, float fallback) {
  return http.hasArg(name) ? http.arg(name).toFloat() : fallback;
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
  int ms = drive::clampi(argInt("ms", FAILSAFE_MS), 0, API_MAX_MS);
  setCommand(argInt("x", 0), argInt("y", 0), argInt("speed", cmd.speed), argInt("avoid", 1) != 0, ms);
  sendStatus();
}

void handleApiStop() {
  if (!guard()) return;
  stopNow();
  sendStatus();
}

// 闭环动作：需要码盘。启动后调用方每隔 < GOAL_LEASE_MS 读一次 /api/status，直到 goal.st 不再是 run
void startGoal(cl::Kind kind, int dir, long ticks, int speedPct, uint32_t timeoutMs) {
  endGoalAndLine(cl::State::Cancelled);
  centerServo();
  setCommand(0, 0, cmd.speed, true, 0);
  long tl, tr;
  enc::read(tl, tr);
  cl::start(goal, kind, dir, ticks, cruiseDuty(speedPct), tl, tr, millis(), timeoutMs);
}

void handleApiMove() {
  if (!guard()) return;
#if ENABLE_ENCODERS
  float cm = constrain(argFloat("cm", 0), -(float)GOAL_MAX_CM, (float)GOAL_MAX_CM);
  long ticks = odo::ticksForDistance(cm, kMmPerTick);
  uint32_t timeout = (uint32_t)min(60000.0f, 2000 + fabsf(cm) * 200);  // 按 ≥5cm/s 估算上限
  startGoal(cl::Kind::Straight, cm >= 0 ? 1 : -1, ticks, argInt("speed", 60), timeout);
  sendStatus();
#else
  sendError(501, "encoders disabled");
#endif
}

void handleApiTurn() {
  if (!guard()) return;
#if ENABLE_ENCODERS
  float deg = constrain(argFloat("deg", 0), -(float)GOAL_MAX_DEG, (float)GOAL_MAX_DEG);
  long ticks = odo::ticksForSpin(deg, TRACK_WIDTH_MM, kMmPerTick);
  uint32_t timeout = (uint32_t)min(60000.0f, 2000 + fabsf(deg) * 40);
  startGoal(cl::Kind::Spin, deg >= 0 ? 1 : -1, ticks, argInt("speed", 50), timeout);
  sendStatus();
#else
  sendError(501, "encoders disabled");
#endif
}

void handleApiPoseReset() {
  if (!guard()) return;
  pose = Pose{};
  sendStatus();
}

// 循迹：GET /api/line?speed=50&ms=20000，同样需要续期
void handleApiLine() {
  if (!guard()) return;
#if ENABLE_LINE
  endGoalAndLine(cl::State::Cancelled);
  centerServo();
  setCommand(0, 0, cmd.speed, true, 0);
  mode = Mode::Line;
  lineRun.speed = drive::clampi(argInt("speed", 50), 20, 100);
  lineRun.untilMs = millis() + (uint32_t)drive::clampi(argInt("ms", 20000), 0, LINE_MAX_MS);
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
  int from = drive::clampi(argInt("from", -60), -SERVO_MAX_DEG, SERVO_MAX_DEG);
  int to = drive::clampi(argInt("to", 60), -SERVO_MAX_DEG, SERVO_MAX_DEG);
  int step = drive::clampi(abs(argInt("step", 20)), 5, 90);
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
  servo.write(from);
  scan.nextMs = millis() + SERVO_SETTLE_MS * 3;  // 第一次转动幅度大，多等一会
  sendStatus();
#else
  sendError(501, "servo disabled");
#endif
}

void handleApiScanResult() {
  JsonBuf j;
  j.add("{\"busy\":%d,\"pts\":[", scan.busy ? 1 : 0);
  uint8_t done = scan.busy ? scan.idx : scan.n;
  for (uint8_t i = 0; i < done; i++) j.add("%s[%d,%.1f]", i ? "," : "", scan.angle[i], scan.cm[i]);
  j.add("]}");
  http.send(200, "application/json", j.buf);
}

// ---------- 串口指令（仿真和调试用）----------
// 在串口监视器输入同样的 "x,y,speed,avoid"，例如 0,100,70,1 前进、0,0,70,1 停车；info 查看配置。
// 网页每 100ms 发一次心跳，所以网页指令 FAILSAFE_MS 后失效；串口是手敲的，保持 SERIAL_HOLD_MS。
void pollSerial() {
  static char line[48];
  static size_t len = 0;
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n' || c == '\r') {
      if (len) {
        line[len] = '\0';
        if (strcmp(line, "info") == 0) Serial.println(infoJson());
        else if (parseCommand(line, SERIAL_HOLD_MS)) Serial.println("[serial] ok");
        else Serial.println("格式：x,y,speed,avoid  例如 0,100,70,1；输入 info 查看配置");
        len = 0;
      }
    } else if (len < sizeof(line) - 1) {
      line[len++] = c;
    }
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

void startMdns() {
  if (MDNS.begin(MDNS_NAME)) {
    MDNS.addService("http", "tcp", HTTP_PORT);
    Serial.printf("[mdns] http://%s.local\n", MDNS_NAME);
  }
#if ENABLE_OTA && !CAR_SIM_MODE
  ota::begin(MDNS_NAME, OTA_PASSWORD, otaStopCar, otaResumeCar);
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

void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.println("\n== Wyvern 智能小车 " FW_VERSION " ==");

  pinMode(PIN_STATUS_LED, OUTPUT);
  pinMode(PIN_STBY, OUTPUT);
  digitalWrite(PIN_STBY, HIGH);
  leftMotor.begin();
  rightMotor.begin();
  sonar.begin();
  servo.begin();
  enc::begin();
#if ENABLE_LINE
  pinMode(PIN_LINE_LEFT, INPUT);
  pinMode(PIN_LINE_CENTER, INPUT);
  pinMode(PIN_LINE_RIGHT, INPUT);
#endif
  clParams.minDuty = MIN_DUTY + 10;

  startWifi();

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
  ws.onEvent([](uint8_t num, WStype_t type, uint8_t* payload, size_t len) {
    switch (type) {
      case WStype_CONNECTED:
        Serial.printf("[ws] 客户端 %u 已连接\n", num);
        break;
      case WStype_DISCONNECTED:
        Serial.printf("[ws] 客户端 %u 断开\n", num);
        setCommand(0, 0, cmd.speed, cmd.avoid, 0);  // 断开立即停车，不等超时
        break;
      case WStype_TEXT: {
        char buf[48];
        size_t n = len < sizeof(buf) - 1 ? len : sizeof(buf) - 1;
        memcpy(buf, payload, n);
        buf[n] = '\0';
        parseCommand(buf, FAILSAFE_MS);
        break;
      }
      default:
        break;
    }
  });
#endif
  Serial.println("[ok] 就绪");
}

// ---------- 控制周期中的各个部分 ----------
void updateOdometry() {
#if ENABLE_ENCODERS
  long tl, tr;
  enc::read(tl, tr);
  long dl = tl - ticksL, dr = tr - ticksR;
  ticksL = tl;
  ticksR = tr;
  if (output.left != 0) dirL = output.left > 0 ? 1 : -1;  // 停车后轮子惯性滑行，沿用最后方向
  if (output.right != 0) dirR = output.right > 0 ? 1 : -1;
  if (dl || dr) odo::integrate(pose, dl * kMmPerTick * dirL, dr * kMmPerTick * dirR, TRACK_WIDTH_MM);
#endif
}

void updateBattery(uint32_t now) {
#if ENABLE_BATTERY
  static uint32_t last = 0;
  if (now - last < 250) return;
  last = now;
  float v = batteryVolts(analogReadMilliVolts(PIN_BATTERY), BAT_R_HIGH, BAT_R_LOW);
  batV = smooth(batV, v, 0.2f);
  BatteryLevel prev = batLevel;
  batLevel = classifyBattery(batV, batLevel, BAT_LOW_V, BAT_CRITICAL_V, BAT_HYSTERESIS_V);
  if (batLevel != prev) Serial.printf("[bat] %.2fV %s\n", batV, batteryLevelName(batLevel));
#else
  (void)now;
#endif
}

void updateScan(uint32_t now) {
#if ENABLE_SERVO && ENABLE_ULTRASONIC
  if (!scan.busy || (int32_t)(now - scan.nextMs) < 0) return;
  scan.angle[scan.idx] = servo.angle();
  scan.cm[scan.idx] = sonar.measureNow();
  scan.idx++;
  if (scan.idx < scan.n) {
    servo.write(scan.from + scan.idx * scan.step);
    scan.nextMs = now + SERVO_SETTLE_MS;
  } else {
    scan.busy = false;
    centerServo();
  }
#else
  (void)now;
#endif
}

Wheels lineTarget(uint32_t now) {
#if ENABLE_LINE
  if ((int32_t)(now - lineRun.untilMs) >= 0) {
    mode = Mode::Manual;
    lineRun.result = "done";
    return Wheels{0, 0};
  }
  bool l = digitalRead(PIN_LINE_LEFT) == LINE_ON_LEVEL;
  bool c = digitalRead(PIN_LINE_CENTER) == LINE_ON_LEVEL;
  bool r = digitalRead(PIN_LINE_RIGHT) == LINE_ON_LEVEL;
  lineRun.sensors = (uint8_t)((l << 2) | (c << 1) | r);
  LineDecision d = lineSteer(l, c, r, lineRun.lastSide);
  lineRun.lastSide = d.lastSide;
  if (d.lost) {
    if (!lineRun.lostSince) lineRun.lostSince = now;
    if (now - lineRun.lostSince > LINE_LOST_MS || (d.x == 0 && d.y == 0)) {
      mode = Mode::Manual;
      lineRun.result = "lost";
      return Wheels{0, 0};
    }
  } else {
    lineRun.lostSince = 0;
  }
  return drive::mix(d.x, d.y, lineRun.speed, 0, MAX_DUTY, MIN_DUTY);
#else
  (void)now;
  mode = Mode::Manual;
  return Wheels{0, 0};
#endif
}

void loop() {
  http.handleClient();
#if !CAR_SIM_MODE
  ws.loop();
#endif
  pollSerial();
#if ENABLE_OTA && !CAR_SIM_MODE
  ota::handle();
#endif

  uint32_t now = millis();
  updateBattery(now);
  updateScan(now);
  if (!scan.busy) {
    float cm = sonar.update(now);
    bool facingFront = servo.angle() == 0 && (int32_t)(now - servoSettleUntil) >= 0;
    frontCm = facingFront ? cm : -1;
  } else {
    frontCm = -1;
  }

  // 10ms 控制周期
  static uint32_t lastCtrl = 0;
  if (now - lastCtrl >= 10) {
    lastCtrl = now;
    updateOdometry();

    bool alive = hasClient && (now - lastCmdMs < cmdHoldMs);
    bool leased = now - leaseMs < GOAL_LEASE_MS;
    bool avoid = cmd.avoid;
    bool obstacle = frontCm > 0 && frontCm < OBSTACLE_CM;

    if (scan.busy) {
      target = Wheels{0, 0};
    } else if (goal.running()) {
      avoid = true;
      if (!leased) cl::cancel(goal, cl::State::Cancelled);
      else if (goal.forward() && obstacle) cl::cancel(goal, cl::State::Blocked);
      long tl, tr;
      enc::read(tl, tr);
      target = cl::step(goal, tl, tr, now, clParams);
    } else if (mode == Mode::Line) {
      avoid = true;
      if (!leased) {
        mode = Mode::Manual;
        lineRun.result = "cancel";
        target = Wheels{0, 0};
      } else {
        target = lineTarget(now);
      }
    } else if (alive) {
      target = drive::mix(cmd.x, cmd.y, cmd.speed, JOY_DEADZONE, MAX_DUTY, MIN_DUTY);
    } else {
      target = Wheels{0, 0};
    }

    if (batLevel == BatteryLevel::Critical) target = Wheels{0, 0};  // 电量过低：保护电池，拒绝行驶

    blocked = avoid && obstacle && (target.left + target.right > 0);
    target = drive::blockForward(target, blocked);

    // 被拦截或急停时直接刹停，不走斜坡
    bool hard = estop || blocked;
    estop = false;
    output.left = hard && target.left == 0 ? 0 : drive::rampToward(output.left, target.left, RAMP_STEP);
    output.right = hard && target.right == 0 ? 0 : drive::rampToward(output.right, target.right, RAMP_STEP);
    leftMotor.set(output.left);
    rightMotor.set(output.right);

    // 状态灯：正在执行指令时常亮，否则 1Hz 慢闪
    bool busy = alive || goal.running() || mode == Mode::Line || scan.busy;
    digitalWrite(PIN_STATUS_LED, busy ? HIGH : ((now / 500) % 2));
  }

#if SERIAL_STATUS_MS
  // 轮速或拦截状态变化时打印到串口，方便仿真时观察
  static uint32_t lastLog = 0;
  static Wheels logged{0, 0};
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
