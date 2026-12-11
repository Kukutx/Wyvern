// Wyvern 中文离线语音遥控器（ESP32-S3 + INMP441 + esp-sr）
//
// 说“你好小智”唤醒，再说中文命令（前进、后退、左转、右转、掉头、停车、加速、减速、循迹），
// 芯片上离线识别后通过 WiFi 调小车的 /api/*。唤醒后几秒内可以连续说命令。
//
// 小车有码盘时用闭环动作（/api/move、/api/turn），否则用限时的 /api/drive。
// 闭环动作和循迹需要续期：这里每 400ms 读一次 /api/status，断电或断网时小车 1.5 秒内自己停。

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "car_client.h"
#include "esp_afe_sr_iface.h"
#include "esp_afe_sr_models.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_mn_iface.h"
#include "esp_mn_models.h"
#include "esp_mn_speech_commands.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "mic.h"
#include "model_path.h"
#include "nvs_flash.h"
#include "sdkconfig.h"

static const char* TAG = "voice";

enum {
  CMD_FORWARD,
  CMD_BACKWARD,
  CMD_LEFT,
  CMD_RIGHT,
  CMD_AROUND,
  CMD_STOP,
  CMD_FASTER,
  CMD_SLOWER,
  CMD_LINE,
  CMD_COUNT,
};

static const char* const kNames[CMD_COUNT] = {"前进", "后退", "左转", "右转", "掉头", "停车", "加速", "减速", "循迹"};

// 中文命令词用拼音（不带声调，空格分隔）；同一命令可以有多种说法
typedef struct {
  int id;
  const char* pinyin;
} phrase_t;

static const phrase_t kPhrases[] = {
    {CMD_FORWARD, "qian jin"},       {CMD_FORWARD, "xiang qian zou"}, {CMD_FORWARD, "wang qian zou"},
    {CMD_BACKWARD, "hou tui"},       {CMD_BACKWARD, "wang hou tui"},  {CMD_LEFT, "zuo zhuan"},
    {CMD_LEFT, "xiang zuo zhuan"},   {CMD_RIGHT, "you zhuan"},        {CMD_RIGHT, "xiang you zhuan"},
    {CMD_AROUND, "diao tou"},        {CMD_STOP, "ting che"},          {CMD_STOP, "ting xia"},
    {CMD_STOP, "ting zhi"},          {CMD_FASTER, "jia su"},          {CMD_FASTER, "kuai yi dian"},
    {CMD_SLOWER, "jian su"},         {CMD_SLOWER, "man yi dian"},     {CMD_LINE, "xun ji"},
    {CMD_LINE, "kai shi xun ji"},
};

// 动作参数，与英文版遥控器（../WyvernVoice/config.h）一致
#define DRIVE_MS 1500
#define TURN_MS 700
#define MOVE_CM 50
#define TURN_DEG 90
#define SPEED_DEFAULT 60
#define SPEED_STEP 15
#define LINE_MS 30000
#define LEASE_POLL_MS 400

static const esp_afe_sr_iface_t* s_afe;
static srmodel_list_t* s_models;
static QueueHandle_t s_cmds;

// ---------- WiFi ----------
static void on_wifi_event(void* arg, esp_event_base_t base, int32_t id, void* data) {
  if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
    esp_wifi_connect();  // 断线自动重连
  } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
    ip_event_got_ip_t* e = (ip_event_got_ip_t*)data;
    ESP_LOGI(TAG, "已接入 %s，IP " IPSTR, CONFIG_WYVERN_WIFI_SSID, IP2STR(&e->ip_info.ip));
  }
}

static void wifi_start(void) {
  ESP_ERROR_CHECK(esp_netif_init());
  ESP_ERROR_CHECK(esp_event_loop_create_default());
  esp_netif_create_default_wifi_sta();
  ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, on_wifi_event, NULL));
  ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_wifi_event, NULL));
  wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
  ESP_ERROR_CHECK(esp_wifi_init(&init));
  wifi_config_t cfg = {0};
  strlcpy((char*)cfg.sta.ssid, CONFIG_WYVERN_WIFI_SSID, sizeof(cfg.sta.ssid));
  strlcpy((char*)cfg.sta.password, CONFIG_WYVERN_WIFI_PASS, sizeof(cfg.sta.password));
  ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
  ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &cfg));
  ESP_ERROR_CHECK(esp_wifi_start());
  esp_wifi_set_ps(WIFI_PS_NONE);  // 关省电，指令延迟更低
  esp_wifi_connect();
}

// ---------- 小车 ----------
typedef struct {
  bool encoders;
  bool line;
  bool info_ok;
  int speed;
  bool lease;
  TickType_t last_poll;
} car_state_t;

static void car_read_info(car_state_t* car) {
  char body[512];
  if (car_get("/api/info", body, sizeof(body)) != 200) return;
  car->encoders = strstr(body, "\"encoders\":1") != NULL;
  car->line = strstr(body, "\"line\":1") != NULL;
  car->info_ok = true;
  ESP_LOGI(TAG, "小车已连接，码盘：%s，循迹：%s", car->encoders ? "有" : "无", car->line ? "有" : "无");
}

static void car_drive(car_state_t* car, int x, int y, int ms) {
  char path[96];
  car->lease = false;
  snprintf(path, sizeof(path), "/api/drive?x=%d&y=%d&speed=%d&ms=%d", x, y, car->speed, ms);
  car_get(path, NULL, 0);
}

static void car_leased(car_state_t* car, const char* path) {
  car->lease = car_get(path, NULL, 0) == 200;
  car->last_poll = xTaskGetTickCount();
}

static void car_execute(car_state_t* car, int cmd) {
  char path[96];
  switch (cmd) {
    case CMD_STOP:
      car->lease = false;
      car_get("/api/stop", NULL, 0);
      break;
    case CMD_FORWARD:
    case CMD_BACKWARD: {
      int dir = cmd == CMD_FORWARD ? 1 : -1;
      if (car->encoders) {
        snprintf(path, sizeof(path), "/api/move?cm=%d&speed=%d", dir * MOVE_CM, car->speed);
        car_leased(car, path);
      } else {
        car_drive(car, 0, dir * 100, DRIVE_MS);
      }
      break;
    }
    case CMD_LEFT:
    case CMD_RIGHT:
    case CMD_AROUND: {
      int deg = cmd == CMD_LEFT ? -TURN_DEG : (cmd == CMD_RIGHT ? TURN_DEG : 2 * TURN_DEG);
      if (car->encoders) {
        snprintf(path, sizeof(path), "/api/turn?deg=%d&speed=%d", deg, car->speed);
        car_leased(car, path);
      } else {
        car_drive(car, deg > 0 ? 100 : -100, 0, TURN_MS * abs(deg) / TURN_DEG);
      }
      break;
    }
    case CMD_FASTER:
      car->speed = car->speed + SPEED_STEP > 100 ? 100 : car->speed + SPEED_STEP;
      ESP_LOGI(TAG, "速度档 %d", car->speed);
      break;
    case CMD_SLOWER:
      car->speed = car->speed - SPEED_STEP < 30 ? 30 : car->speed - SPEED_STEP;
      ESP_LOGI(TAG, "速度档 %d", car->speed);
      break;
    case CMD_LINE:
      if (car->line) {
        snprintf(path, sizeof(path), "/api/line?speed=%d&ms=%d", car->speed > 50 ? 50 : car->speed, LINE_MS);
        car_leased(car, path);
      } else {
        ESP_LOGW(TAG, "这辆车没有循迹传感器");
      }
      break;
    default:
      break;
  }
}

static void car_task(void* arg) {
  car_state_t car = {.speed = SPEED_DEFAULT};
  char body[512];
  for (;;) {
    int cmd;
    if (xQueueReceive(s_cmds, &cmd, pdMS_TO_TICKS(50)) == pdTRUE) {
      if (!car.info_ok) car_read_info(&car);
      car_execute(&car, cmd);
    }
    if (!car.info_ok && xTaskGetTickCount() - car.last_poll > pdMS_TO_TICKS(3000)) {
      car.last_poll = xTaskGetTickCount();
      car_read_info(&car);
    }
    // 续期：动作结束（goal/line 不再是 run）后停止轮询
    if (car.lease && xTaskGetTickCount() - car.last_poll >= pdMS_TO_TICKS(LEASE_POLL_MS)) {
      car.last_poll = xTaskGetTickCount();
      if (car_get("/api/status", body, sizeof(body)) == 200) car.lease = strstr(body, "\"st\":\"run\"") != NULL;
    }
  }
}

// ---------- 语音识别 ----------
static void feed_task(void* arg) {
  esp_afe_sr_data_t* afe = arg;
  int chunk = s_afe->get_feed_chunksize(afe);
  int ch = s_afe->get_feed_channel_num(afe);  // 单麦克风 = 1
  int16_t* buf = malloc(chunk * ch * sizeof(int16_t));
  assert(buf);
  for (;;) {
    if (mic_read(buf, chunk * ch) == ESP_OK) s_afe->feed(afe, buf);
  }
}

static void detect_task(void* arg) {
  esp_afe_sr_data_t* afe = arg;
  char* mn_name = esp_srmodel_filter(s_models, ESP_MN_PREFIX, ESP_MN_CHINESE);
  esp_mn_iface_t* mn = esp_mn_handle_from_name(mn_name);
  model_iface_data_t* mn_data = mn->create(mn_name, 6000);  // 唤醒后 6 秒没听到命令就回到等待唤醒
  esp_mn_commands_alloc(mn, mn_data);
  for (size_t i = 0; i < sizeof(kPhrases) / sizeof(kPhrases[0]); i++) {
    if (esp_mn_commands_add(kPhrases[i].id, kPhrases[i].pinyin) != ESP_OK)
      ESP_LOGW(TAG, "命令词添加失败：%s", kPhrases[i].pinyin);
  }
  esp_mn_error_t* err = esp_mn_commands_update();
  if (err) {
    for (int i = 0; i < err->num; i++) ESP_LOGE(TAG, "命令词无效，id %d", err->phrases[i]->command_id);
  }
  mn->print_active_speech_commands(mn_data);
  ESP_LOGI(TAG, "就绪：说“你好小智”唤醒");

  bool awake = false;
  for (;;) {
    afe_fetch_result_t* res = s_afe->fetch(afe);
    if (!res || res->ret_value == ESP_FAIL) continue;
    if (res->wakeup_state == WAKENET_DETECTED) {
      ESP_LOGI(TAG, "唤醒，请说命令");
      mn->clean(mn_data);
      awake = true;
      continue;
    }
    if (!awake) continue;
    esp_mn_state_t st = mn->detect(mn_data, res->data);
    if (st == ESP_MN_STATE_DETECTED) {
      esp_mn_results_t* r = mn->get_results(mn_data);
      int id = r->command_id[0];
      if (id >= 0 && id < CMD_COUNT) {
        ESP_LOGI(TAG, "命令：%s（%s，置信度 %.2f）", kNames[id], r->string, r->prob[0]);
        xQueueSend(s_cmds, &id, 0);
      }
    } else if (st == ESP_MN_STATE_TIMEOUT) {
      ESP_LOGI(TAG, "超时，回到等待唤醒");
      s_afe->enable_wakenet(afe);
      awake = false;
    }
  }
}

void app_main(void) {
  esp_err_t err = nvs_flash_init();
  if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
    ESP_ERROR_CHECK(nvs_flash_erase());
    err = nvs_flash_init();
  }
  ESP_ERROR_CHECK(err);
  wifi_start();
  s_cmds = xQueueCreate(4, sizeof(int));
  ESP_ERROR_CHECK(mic_init(CONFIG_WYVERN_MIC_BCK, CONFIG_WYVERN_MIC_WS, CONFIG_WYVERN_MIC_DIN));

  // 模型在 model 分区里，编译时由 esp-sr 按 sdkconfig 选好并随固件一起烧录
  s_models = esp_srmodel_init("model");
  afe_config_t* cfg = afe_config_init("M", s_models, AFE_TYPE_SR, AFE_MODE_LOW_COST);  // 单麦克风，无回采
  s_afe = esp_afe_handle_from_config(cfg);
  esp_afe_sr_data_t* afe = s_afe->create_from_config(cfg);
  afe_config_free(cfg);

  xTaskCreatePinnedToCore(detect_task, "detect", 8 * 1024, afe, 5, NULL, 1);
  xTaskCreatePinnedToCore(feed_task, "feed", 8 * 1024, afe, 5, NULL, 0);
  xTaskCreate(car_task, "car", 6 * 1024, NULL, 4, NULL);
}
