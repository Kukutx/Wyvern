// Wyvern 智能小车：ESP32 + TB6612FNG + 两个直流减速电机 + HC-SR04（可选）
// 手机连上小车的 WiFi 热点，浏览器打开 http://192.168.4.1 ，用网页摇杆遥控。
//
// 控制链路：网页摇杆 → WebSocket(81) 或 HTTP /drive → drive::mix() 混控
//           → 避障拦截 → 斜坡限速 → TB6612 PWM
// 安全：FAILSAFE_MS 内收不到指令自动停车；页面切到后台也会立即停车。

#include <WiFi.h>
#include <WebServer.h>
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

// ---------- 指令解析："x,y,speed,avoid" ----------
bool parseCommand(const char* s, uint32_t holdMs) {
  int x, y, sp, av;
  if (sscanf(s, "%d,%d,%d,%d", &x, &y, &sp, &av) != 4) return false;
  cmd.x = drive::clampi(x, -100, 100);
  cmd.y = drive::clampi(y, -100, 100);
  cmd.speed = drive::clampi(sp, 0, 100);
  cmd.avoid = av != 0;
  lastCmdMs = millis();
  cmdHoldMs = holdMs;
  hasClient = true;
  return true;
}

String statusJson() {
  // l/r：当前左右轮占空比；d：距离 cm（-1 未测到）；b：是否因障碍拦截了前进
  char buf[80];
  snprintf(buf, sizeof(buf), "{\"l\":%d,\"r\":%d,\"d\":%.1f,\"b\":%d}",
           output.left, output.right, sonar.cm(), blocked ? 1 : 0);
  return String(buf);
}

// ---------- HTTP ----------
void handleRoot() { http.send_P(200, "text/html; charset=utf-8", INDEX_HTML); }

void handleDrive() {
  if (!parseCommand(http.arg("c").c_str(), FAILSAFE_MS)) {
    http.send(400, "text/plain", "bad command");
    return;
  }
  http.send(200, "application/json", statusJson());
}

void handleStatus() { http.send(200, "application/json", statusJson()); }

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
  WiFi.mode(WIFI_AP);
  WiFi.softAP(AP_SSID, AP_PASSWORD, AP_CHANNEL);
  WiFi.setSleep(false);  // 关闭省电，降低控制延迟
  Serial.printf("[wifi] 热点 %s 已开启，手机连上后打开 http://%s\n", AP_SSID,
                WiFi.softAPIP().toString().c_str());
#endif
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

    // 被拦截时直接刹停，不走斜坡
    output.left = blocked && target.left == 0 ? 0 : drive::rampToward(output.left, target.left, RAMP_STEP);
    output.right = blocked && target.right == 0 ? 0 : drive::rampToward(output.right, target.right, RAMP_STEP);
    leftMotor.set(output.left);
    rightMotor.set(output.right);

    // 状态灯：有遥控连接时常亮，否则 1Hz 慢闪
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
