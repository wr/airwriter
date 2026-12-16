// SPDX-License-Identifier: GPL-3.0-or-later
// Host stand-in for ESP-IDF's esp_heap_caps.h: one kind of memory.
#pragma once
#include <stddef.h>
#include <stdlib.h>
#define MALLOC_CAP_SPIRAM   1
#define MALLOC_CAP_INTERNAL 2
#define MALLOC_CAP_8BIT     4
#define heap_caps_malloc(n, caps)             malloc(n)
#define heap_caps_calloc(k, n, caps)          calloc(k, n)
#define heap_caps_get_minimum_free_size(caps) ((size_t)0)
#define heap_caps_monitor_local_minimum_free_size_start() ((void)0)
#define heap_caps_monitor_local_minimum_free_size_stop()  ((void)0)
