// SPDX-License-Identifier: GPL-3.0-or-later
// What a test has beside FreeRTOS's own calls (rtos.c).
#pragma once
#include <stdint.h>
void     rt_init(void);           // first: the caller becomes a task
uint64_t rt_ms(void);             // the clock, which esp_timer_get_time reads too
// Tasks normally change places only where one waits. With this set they also do at every give,
// send and receive, so a wake-up or a byte is acted on before its giver goes on.
extern int rt_eager;
