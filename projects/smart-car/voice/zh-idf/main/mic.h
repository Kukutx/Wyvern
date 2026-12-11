#pragma once
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

// INMP441：I2S 标准模式，16kHz，左声道（L/R 脚接 GND）
esp_err_t mic_init(int bck, int ws, int din);
// 读 samples 个 16 位采样，阻塞直到读满
esp_err_t mic_read(int16_t* out, size_t samples);
