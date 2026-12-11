#include "car_client.h"

#include <stdio.h>
#include <string.h>

#include "esp_http_client.h"
#include "esp_log.h"
#include "sdkconfig.h"

static const char* TAG = "car";

int car_get(const char* path, char* body, size_t body_len) {
  char url[160];
  snprintf(url, sizeof(url), "%s%s", CONFIG_WYVERN_CAR_URL, path);
  esp_http_client_config_t cfg = {
      .url = url,
      .timeout_ms = 1000,
      .disable_auto_redirect = true,
  };
  esp_http_client_handle_t client = esp_http_client_init(&cfg);
  if (!client) return -1;
  esp_http_client_set_header(client, "X-Wyvern", "1");
  if (strlen(CONFIG_WYVERN_API_TOKEN)) esp_http_client_set_header(client, "X-Token", CONFIG_WYVERN_API_TOKEN);
  int status = -1;
  if (esp_http_client_open(client, 0) == ESP_OK) {
    esp_http_client_fetch_headers(client);
    status = esp_http_client_get_status_code(client);
    if (body && body_len) {
      int n = esp_http_client_read_response(client, body, (int)body_len - 1);
      body[n > 0 ? n : 0] = '\0';
    }
  } else {
    ESP_LOGW(TAG, "连不上 %s", url);
  }
  esp_http_client_close(client);
  esp_http_client_cleanup(client);
  return status;
}
