// SPDX-License-Identifier: GPL-3.0-or-later
// Host stand-in for ESP-IDF's nvs.h: nothing is stored.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
typedef uint32_t nvs_handle_t;
#define NVS_READONLY 0
static inline esp_err_t nvs_open(const char *ns, int mode, nvs_handle_t *h) { (void)ns; (void)mode; *h = 0; return ESP_FAIL; }
static inline esp_err_t nvs_get_u8(nvs_handle_t h, const char *k, uint8_t *v) { (void)h; (void)k; (void)v; return ESP_FAIL; }
static inline esp_err_t nvs_get_blob(nvs_handle_t h, const char *k, void *v, size_t *n) { (void)h; (void)k; (void)v; (void)n; return ESP_FAIL; }
static inline esp_err_t nvs_get_str(nvs_handle_t h, const char *k, char *v, size_t *n) { (void)h; (void)k; (void)v; (void)n; return ESP_FAIL; }
static inline void nvs_close(nvs_handle_t h) { (void)h; }
