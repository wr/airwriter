// SPDX-License-Identifier: GPL-3.0-or-later
// Host stand-in for FreeRTOS stream_buffer.h (rtos.c).
#pragma once
#include "FreeRTOS.h"
typedef struct { uint8_t *buf; size_t cap, head, tail; } StaticStreamBuffer_t;
typedef StaticStreamBuffer_t *StreamBufferHandle_t;
StreamBufferHandle_t xStreamBufferCreateStatic(size_t size, size_t trigger, uint8_t *buf,
                                               StaticStreamBuffer_t *sb);
size_t     xStreamBufferSend(StreamBufferHandle_t sb, const void *d, size_t n, TickType_t ticks);
size_t     xStreamBufferReceive(StreamBufferHandle_t sb, void *d, size_t max, TickType_t ticks);
BaseType_t xStreamBufferIsEmpty(StreamBufferHandle_t sb);
