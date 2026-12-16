// SPDX-License-Identifier: GPL-3.0-or-later
// Host stand-in for FreeRTOS semphr.h (rtos.c).
#pragma once
#include "FreeRTOS.h"
typedef struct rt_sem *SemaphoreHandle_t;
SemaphoreHandle_t xSemaphoreCreateMutex(void);
SemaphoreHandle_t xSemaphoreCreateBinary(void);
BaseType_t        xSemaphoreTake(SemaphoreHandle_t s, TickType_t ticks);
BaseType_t        xSemaphoreGive(SemaphoreHandle_t s);
