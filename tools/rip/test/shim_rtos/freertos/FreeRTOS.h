// SPDX-License-Identifier: GPL-3.0-or-later
// Host stand-in for FreeRTOS.h with tasks that really run (rtos.c): 100 ticks a second, as the
// board runs, on a clock that moves only when every task waits. test/shim has the one for a
// component that makes no task.
#pragma once
#include <stddef.h>
#include <stdint.h>
typedef uint32_t     TickType_t;
typedef int          BaseType_t;
typedef unsigned int UBaseType_t;
#define pdFALSE 0
#define pdTRUE  1
#define pdPASS  1
#define portMAX_DELAY ((TickType_t)0xFFFFFFFFu)
#define pdMS_TO_TICKS(ms) ((TickType_t)(((uint64_t)(ms)) * 100u / 1000u))
