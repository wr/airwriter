// SPDX-License-Identifier: GPL-3.0-or-later
// Host stand-in for ESP-IDF's esp_log.h: the board's log on stderr when VERBOSE is set (rtos.c).
#pragma once
void rt_log(char level, const char *tag, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
#define ESP_LOGE(tag, ...) rt_log('E', tag, __VA_ARGS__)
#define ESP_LOGW(tag, ...) rt_log('W', tag, __VA_ARGS__)
#define ESP_LOGI(tag, ...) rt_log('I', tag, __VA_ARGS__)
#define ESP_LOGD(tag, ...) rt_log('D', tag, __VA_ARGS__)
