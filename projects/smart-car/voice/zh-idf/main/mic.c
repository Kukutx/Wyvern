#include "mic.h"

#include <stdlib.h>

#include "driver/i2s_std.h"
#include "freertos/FreeRTOS.h"

static i2s_chan_handle_t s_rx;
static int32_t* s_raw;
static size_t s_raw_len;

esp_err_t mic_init(int bck, int ws, int din) {
  i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
  esp_err_t err = i2s_new_channel(&chan_cfg, NULL, &s_rx);
  if (err != ESP_OK) return err;
  i2s_std_config_t std_cfg = {
      .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(16000),
      // INMP441 输出 24 位数据，放在 32 位槽里
      .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_MONO),
      .gpio_cfg =
          {
              .mclk = I2S_GPIO_UNUSED,
              .bclk = bck,
              .ws = ws,
              .dout = I2S_GPIO_UNUSED,
              .din = din,
              .invert_flags = {.mclk_inv = false, .bclk_inv = false, .ws_inv = false},
          },
  };
  err = i2s_channel_init_std_mode(s_rx, &std_cfg);
  if (err != ESP_OK) return err;
  return i2s_channel_enable(s_rx);
}

esp_err_t mic_read(int16_t* out, size_t samples) {
  if (s_raw_len < samples) {
    free(s_raw);
    s_raw = malloc(samples * sizeof(int32_t));
    s_raw_len = s_raw ? samples : 0;
    if (!s_raw) return ESP_ERR_NO_MEM;
  }
  size_t got = 0;
  esp_err_t err = i2s_channel_read(s_rx, s_raw, samples * sizeof(int32_t), &got, portMAX_DELAY);
  if (err != ESP_OK) return err;
  // 取高位转成 16 位，右移 14 位相当于放大 4 倍（INMP441 输出偏小）
  for (size_t i = 0; i < samples; i++) {
    int32_t v = s_raw[i] >> 14;
    out[i] = (int16_t)(v > 32767 ? 32767 : (v < -32768 ? -32768 : v));
  }
  return ESP_OK;
}
