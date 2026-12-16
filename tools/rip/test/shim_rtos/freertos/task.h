// SPDX-License-Identifier: GPL-3.0-or-later
// Host stand-in for FreeRTOS task.h (rtos.c).
#pragma once
#include "FreeRTOS.h"
typedef struct rt_task *TaskHandle_t;
BaseType_t  xTaskCreate(void (*fn)(void *), const char *name, uint32_t stack, void *arg,
                        UBaseType_t prio, TaskHandle_t *out);
void        vTaskDelay(TickType_t ticks);
BaseType_t  xTaskNotifyGive(TaskHandle_t t);
uint32_t    ulTaskNotifyTake(BaseType_t clear, TickType_t ticks);
UBaseType_t uxTaskGetStackHighWaterMark(TaskHandle_t t);
