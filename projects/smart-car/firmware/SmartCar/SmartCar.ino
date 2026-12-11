// Wyvern 智能小车：ESP32 + TB6612FNG + 两个直流减速电机 + HC-SR04（可选）
// 手机连上小车的 WiFi 热点，浏览器打开 http://192.168.4.1 ，用网页摇杆遥控。
// 配置了家里 WiFi（secrets.h）时同时接入家庭网络，可用 http://wyvern-car.local 访问，
// 供电脑上的 AI 网关（../ai-bridge）通过 /api/* 控制。
//
// 控制链路：网页摇杆 / 串口 / AI 网关 → drive::mix() 混控 → 避障拦截 → 斜坡限速 → TB6612 PWM
// 安全：每条指令都有有效期，过期自动停车（网页 FAILSAFE_MS，API 指令自带时长，最长 API_MAX_MS）；
//       避障拦截在板子上执行，不依赖手机或 AI。

#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include "config.h"
#include "drive.h"
#include "motor.h"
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

struct Command {
  int x = 0, y = 0;       // 摇杆 -100..100
  int speed = 70;         // 速度档 0..100
  bool avoid = true;      // 避障开关
};

Command cmd;
uint32_t lastCmdMs = 0;
uint32_t cmdHoldMs = FAILSAFE_MS;  // 指令有效期：网页指令用 FAILSAFE_MS，串口指令用 SERIAL_HOLD_MS
bool hasClient = false;
Wheels target{0, 0}, output{0, 0};
bool blocked = false;
bool estop = false;          // 急停：本周期直接清零输出，不走斜坡

// ---------- 指令 ----------
// 所有来源（网页、串口、API）都走这里；holdMs 是这条指令的有效期，过期即停车
void setCommand(int x, int y, int speed, bool avoid, uint32_t holdMs) {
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
  setCommand(0, 0, cmd.speed, cmd.avoid, 0);
  estop = true;
}

uint32_t remainingMs() {
  uint32_t elapsed = millis() - lastCmdMs;
  return (hasClient && elapsed < cmdHoldMs) ? cmdHoldMs - elapsed : 0;
}

String statusJson() {
  // l/r：当前左右轮占空比；d：距离 cm（-1 未测到）；b：是否因障碍拦截了前进；
  // rem：当前指令剩余有效期 ms；ip：家庭网络 IP（未接入为空）
  char buf[160];
  snprintf(buf, sizeof(buf),
           "{\"l\":%d,\"r\":%d,\"d\":%.1f,\"b\":%d,\"rem\":%u,\"ip\":\"%s\"}",
           output.left, output.right, sonar.cm(), blocked ? 1 : 0, (unsigned)remainingMs(),
           WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString().c_str() : "");
  return String(buf);
}

// ---------- HTTP ----------
// 页面以 gzip 形式存在闪存里（web_page.h 由 web/build.py 生成），浏览器收到后自己解压，
// 传输量约为原文的三分之一。no-cache：浏览器每次都重新取，刷固件后不会看到旧页面。
void handleRoot() {
  http.sendHeader("Content-Encoding", "gzip");
  http.sendHeader("Cache-Control", "no-cache");
  http.send_P(200, "text/html; charset=utf-8", (const char*)INDEX_HTML_GZ, INDEX_HTML_GZ_LEN);
}

void handleDrive() {
  if (!parseCommand(http.arg("c").c_str(), FAILSAFE_MS)) {
    http.send(400, "text/plain", "bad command");
    return;
  }
  http.send(200, "application/json", statusJson());
}

void handleStatus() { http.send(200, "application/json", statusJson()); }

// ---------- AI / 程序控制接口 /api/* ----------
// 与网页摇杆不同，API 指令自带时长：车按指令走 ms 毫秒后自动停，调用方不用发心跳。
// 这样 AI 在“思考”时车是停着的，网络断开也不会失控。
bool authorized() {
  if (strlen(API_TOKEN) == 0) return true;
  return http.arg("token") == API_TOKEN || http.header("X-Token") == API_TOKEN;
}

int argInt(const char* name, int fallback) {
  return http.hasArg(name) ? http.arg(name).toInt() : fallback;
}

// GET /api/drive?x=0&y=100&speed=60&ms=800&avoid=1
void handleApiDrive() {
  if (!authorized()) { http.send(401, "text/plain", "unauthorized"); return; }
  int ms = drive::clampi(argInt("ms", FAILSAFE_MS), 0, API_MAX_MS);
  setCommand(argInt("x", 0), argInt("y", 0), argInt("speed", cmd.speed), argInt("avoid", 1) != 0, ms);
  http.send(200, "application/json", statusJson());
}

void handleApiStop() {
  if (!authorized()) { http.send(401, "text/plain", "unauthorized"); return; }
  stopNow();
  http.send(200, "application/json", statusJson());
}

// ---------- 串口指令（仿真和调试用）----------
// 在串口监视器输入同样的 "x,y,speed,avoid"，例如 0,100,70,1 前进、0,0,70,1 停车。
// 网页每 100ms 发一次心跳，所以网页指令 FAILSAFE_MS 后失效；串口是手敲的，保持 SERIAL_HOLD_MS。
void pollSerial() {
  static char line[48];
  static size_t len = 0;
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n' || c == '\r') {
      if (len) {
        line[len] = '\0';
        if (parseCommand(line, SERIAL_HOLD_MS)) Serial.println("[serial] ok");
        else Serial.println("格式：x,y,speed,avoid  例如 0,100,70,1");
        len = 0;
      }
    } else if (len < sizeof(line) - 1) {
      line[len++] = c;
    }
  }
}

// ---------- WiFi ----------
void startMdns() {
  if (MDNS.begin(MDNS_NAME)) {
    MDNS.addService("http", "tcp", HTTP_PORT);
    Serial.printf("[mdns] http://%s.local\n", MDNS_NAME);
  }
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

void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.println("\n== Wyvern 智能小车 ==");

  pinMode(PIN_STATUS_LED, OUTPUT);
  pinMode(PIN_STBY, OUTPUT);
  digitalWrite(PIN_STBY, HIGH);
  leftMotor.begin();
  rightMotor.begin();
  sonar.begin();

  startWifi();

  http.on("/", handleRoot);
  http.on("/drive", handleDrive);
  http.on("/status", handleStatus);
  http.on("/api/status", handleStatus);
  http.on("/api/drive", handleApiDrive);
  http.on("/api/stop", handleApiStop);
  const char* headerKeys[] = {"X-Token"};
  http.collectHeaders(headerKeys, 1);
  http.onNotFound([] { http.send(404, "text/plain", "not found"); });
  http.begin();

#if !CAR_SIM_MODE
  ws.begin();
  // 用 lambda 而不是独立函数：Arduino 会给 .ino 里的函数自动生成原型，
  // 放在 #if 外面，仿真模式下 WStype_t 未定义会编译失败。
  ws.onEvent([](uint8_t num, WStype_t type, uint8_t* payload, size_t len) {
    switch (type) {
      case WStype_CONNECTED:
        Serial.printf("[ws] 客户端 %u 已连接\n", num);
        break;
      case WStype_DISCONNECTED:
        Serial.printf("[ws] 客户端 %u 断开\n", num);
        cmd = Command{};  // 断开立即停车，不等超时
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

void loop() {
  http.handleClient();
#if !CAR_SIM_MODE
  ws.loop();
#endif
  pollSerial();

  uint32_t now = millis();
  float cm = sonar.update(now);

  // 10ms 控制周期
  static uint32_t lastCtrl = 0;
  if (now - lastCtrl >= 10) {
    lastCtrl = now;
    bool alive = hasClient && (now - lastCmdMs < cmdHoldMs);
    if (alive) {
      target = drive::mix(cmd.x, cmd.y, cmd.speed, JOY_DEADZONE, MAX_DUTY, MIN_DUTY);
    } else {
      target = Wheels{0, 0};
    }
    blocked = cmd.avoid && cm > 0 && cm < OBSTACLE_CM && (target.left + target.right > 0);
    target = drive::blockForward(target, blocked);

    // 被拦截或急停时直接刹停，不走斜坡
    bool hard = estop || blocked;
    estop = false;
    output.left = hard && target.left == 0 ? 0 : drive::rampToward(output.left, target.left, RAMP_STEP);
    output.right = hard && target.right == 0 ? 0 : drive::rampToward(output.right, target.right, RAMP_STEP);
    leftMotor.set(output.left);
    rightMotor.set(output.right);

    // 状态灯：正在执行指令时常亮，否则 1Hz 慢闪
    digitalWrite(PIN_STATUS_LED, alive ? HIGH : ((now / 500) % 2));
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
