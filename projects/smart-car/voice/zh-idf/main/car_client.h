#pragma once
#include <stdbool.h>
#include <stddef.h>

// 调小车固件的 /api/*：带 X-Wyvern 头和可选 X-Token 头。返回 HTTP 状态码，失败返回 -1。
int car_get(const char* path, char* body, size_t body_len);
