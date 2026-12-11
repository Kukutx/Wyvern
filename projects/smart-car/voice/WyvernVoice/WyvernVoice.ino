// Wyvern 离线语音遥控器（ESP32-S3 + INMP441 麦克风）
//
// 在板子上用乐鑫 ESP-SR 做离线识别：先说唤醒词 “Hi ESP”，再说英文命令，
// 识别结果通过 WiFi 发给小车的 /api/*。不需要电脑、手机或互联网。
//
// 命令（唤醒后几秒内可以连续说，不用每次都唤醒）：
//   go forward / go back / turn left / turn right / turn around / stop
//   faster / slower / follow the line
//
// 小车有码盘时用闭环动作（/api/move、/api/turn），否则用限时的 /api/drive。
// 闭环动作和循迹需要持续续期：本程序每 400ms 读一次 /api/status，断电或断网时小车 1.5 秒内自己停。

#include <Arduino.h>
#include <HTTPClient.h>
#include <WiFi.h>

#include "ESP_I2S.h"
#include "ESP_SR.h"
#include "config.h"

enum Command {
  CMD_FORWARD,
  CMD_BACKWARD,
  CMD_LEFT,
  CMD_RIGHT,
  CMD_AROUND,
  CMD_STOP,
  CMD_FASTER,
  CMD_SLOWER,
  CMD_LINE,
};

// 同一个命令可以有多种说法。ESP-SR 对两个词以上的短语识别更稳，所以不用单个词。
static const sr_cmd_t kCommands[] = {
    {CMD_FORWARD, "go forward"},     {CMD_FORWARD, "move forward"}, {CMD_BACKWARD, "go back"},
    {CMD_BACKWARD, "move back"},     {CMD_LEFT, "turn left"},       {CMD_RIGHT, "turn right"},
    {CMD_AROUND, "turn around"},     {CMD_STOP, "stop now"},        {CMD_STOP, "stop the car"},
    {CMD_STOP, "stop moving"},       {CMD_FASTER, "go faster"},     {CMD_FASTER, "speed up"},
    {CMD_SLOWER, "go slower"},       {CMD_SLOWER, "slow down"},     {CMD_LINE, "follow the line"},
};

static const char* const kNames[] = {"前进", "后退", "左转", "右转", "掉头", "停车", "加速", "减速", "循迹"};

static I2SClass i2s;
static QueueHandle_t commandQueue;
static String carUrl;
static bool hasEncoders = false;
static bool hasLine = false;
static int speedPct = SPEED_DEFAULT;
static bool leaseActive = false;  // 小车正在执行需要续期的动作
static uint32_t lastPoll = 0;

// ---------- 小车接口 ----------
static int carGet(const String& path, String* body = nullptr) {
  HTTPClient http;
  http.setTimeout(1000);
  if (!http.begin(carUrl + path)) return -1;
  http.addHeader(CLIENT_HEADER, "1");
  if (strlen(API_TOKEN)) http.addHeader("X-Token", API_TOKEN);
  int code = http.GET();
  if (body && code > 0) *body = http.getString();
  http.end();
  return code;
}

static void readCarInfo() {
  String body;
  if (carGet("/api/info", &body) == 200) {
    hasEncoders = body.indexOf("\"encoders\":1") >= 0;
    hasLine = body.indexOf("\"line\":1") >= 0;
    Serial.printf("[car] 已连接 %s，码盘：%s，循迹：%s\n", carUrl.c_str(), hasEncoders ? "有" : "无",
                  hasLine ? "有" : "无");
  } else {
    Serial.printf("[car] 读不到 %s/api/info，按基础功能处理\n", carUrl.c_str());
  }
}

static void drive(int x, int y, int ms) {
  leaseActive = false;
  carGet("/api/drive?x=" + String(x) + "&y=" + String(y) + "&speed=" + String(speedPct) + "&ms=" + String(ms));
}

static void startLeased(const String& path) {
  leaseActive = carGet(path) == 200;
  lastPoll = millis();
}

static void execute(int cmd) {
  switch (cmd) {
    case CMD_STOP:
      leaseActive = false;
      carGet("/api/stop");
      break;
    case CMD_FORWARD:
    case CMD_BACKWARD: {
      int dir = cmd == CMD_FORWARD ? 1 : -1;
      if (hasEncoders) startLeased("/api/move?cm=" + String(dir * MOVE_CM) + "&speed=" + String(speedPct));
      else drive(0, dir * 100, DRIVE_MS);
      break;
    }
    case CMD_LEFT:
    case CMD_RIGHT:
    case CMD_AROUND: {
      int deg = cmd == CMD_LEFT ? -TURN_DEG : (cmd == CMD_RIGHT ? TURN_DEG : 2 * TURN_DEG);
      if (hasEncoders) startLeased("/api/turn?deg=" + String(deg) + "&speed=" + String(speedPct));
      else drive(deg > 0 ? 100 : -100, 0, TURN_MS * abs(deg) / TURN_DEG);
      break;
    }
    case CMD_FASTER:
      speedPct = min(100, speedPct + SPEED_STEP);
      Serial.printf("[car] 速度档 %d\n", speedPct);
      break;
    case CMD_SLOWER:
      speedPct = max(30, speedPct - SPEED_STEP);
      Serial.printf("[car] 速度档 %d\n", speedPct);
      break;
    case CMD_LINE:
      if (hasLine) startLeased("/api/line?speed=" + String(min(speedPct, 50)) + "&ms=" + String(LINE_MS));
      else Serial.println("[car] 这辆车没有循迹传感器");
      break;
  }
}

// 续期：动作结束（goal/line 不再是 run）后停止轮询
static void renewLease() {
  if (!leaseActive || millis() - lastPoll < LEASE_POLL_MS) return;
  lastPoll = millis();
  String body;
  if (carGet("/api/status", &body) != 200) return;  // 一次失败不要紧，小车 1.5 秒没续期会自己停
  leaseActive = body.indexOf("\"st\":\"run\"") >= 0;
}

// ---------- 语音识别 ----------
static void onSrEvent(sr_event_t event, int command_id, int phrase_id) {
  switch (event) {
    case SR_EVENT_WAKEWORD:
      Serial.println("[sr] 唤醒，请说命令");
      ESP_SR.setMode(SR_MODE_COMMAND);  // 单麦克风没有 CHANNEL 事件，直接进命令模式
      break;
    case SR_EVENT_WAKEWORD_CHANNEL:
      ESP_SR.setMode(SR_MODE_COMMAND);
      break;
    case SR_EVENT_TIMEOUT:
      Serial.println("[sr] 超时，回到等待唤醒");
      ESP_SR.setMode(SR_MODE_WAKEWORD);
      break;
    case SR_EVENT_COMMAND:
      (void)phrase_id;
      if (command_id < 0 || command_id > CMD_LINE) break;
      Serial.printf("[sr] 命令：%s\n", kNames[command_id]);
      xQueueSend(commandQueue, &command_id, 0);  // 识别回调里不做网络请求，交给 loop()
      ESP_SR.setMode(SR_MODE_COMMAND);            // 允许连续说下一条
      break;
    default:
      break;
  }
}

static void startWifi() {
  bool home = strlen(HOME_WIFI_SSID) > 0;
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(home ? HOME_WIFI_SSID : CAR_AP_SSID, home ? HOME_WIFI_PASS : CAR_AP_PASSWORD);
  carUrl = strlen(CAR_URL) ? CAR_URL : (home ? CAR_MDNS_URL : CAR_AP_URL);
  Serial.printf("[wifi] 连接 %s", home ? HOME_WIFI_SSID : CAR_AP_SSID);
  uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 15000) {
    delay(300);
    Serial.print('.');
  }
  Serial.println(WiFi.status() == WL_CONNECTED ? " 已连接" : " 暂未连上，后台继续重试");
}

void setup() {
  Serial.begin(115200);
  commandQueue = xQueueCreate(4, sizeof(int));
  startWifi();
  if (WiFi.status() == WL_CONNECTED) readCarInfo();

  // INMP441 输出 24 位数据放在 32 位槽里，ESP-SR 要 16 位 16kHz，用 I2S 驱动自带的转换
  i2s.setTimeout(1000);
  i2s.setPins(MIC_PIN_BCK, MIC_PIN_WS, -1, MIC_PIN_DIN);
  if (!i2s.begin(I2S_MODE_STD, 16000, I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_MONO, I2S_STD_SLOT_LEFT)) {
    Serial.println("[mic] I2S 初始化失败，检查接线");
  }
  i2s.configureRX(16000, I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_MONO, I2S_RX_TRANSFORM_32_TO_16);

  ESP_SR.onEvent(onSrEvent);
  if (!ESP_SR.begin(i2s, kCommands, sizeof(kCommands) / sizeof(kCommands[0]), SR_CHANNELS_MONO, SR_MODE_WAKEWORD,
                    "M")) {
    Serial.println("[sr] 语音识别启动失败：确认开发板带 PSRAM，分区选 ESP SR 16M");
  }
  Serial.printf("[voice] Wyvern 语音遥控器 %s 就绪，说 “Hi ESP” 唤醒\n", FW_VERSION);
}

void loop() {
  static bool infoRead = false;
  if (!infoRead && WiFi.status() == WL_CONNECTED) {
    readCarInfo();
    infoRead = true;
  }
  int cmd;
  if (xQueueReceive(commandQueue, &cmd, pdMS_TO_TICKS(20)) == pdTRUE) execute(cmd);
  renewLease();
}
