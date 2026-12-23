// SPDX-License-Identifier: GPL-3.0-or-later
#include "jobs.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static jobs_t *s_j;
static SemaphoreHandle_t s_mx;

static uint32_t now_s(void) { return (uint32_t)(esp_timer_get_time() / 1000000); }

static int lock(void) { return s_j && xSemaphoreTake(s_mx, portMAX_DELAY) == pdTRUE; }
static void unlock(void) { xSemaphoreGive(s_mx); }

void jobs_init(void)
{
    if (s_j) return;
    s_mx = xSemaphoreCreateMutex();
    jobs_t *j = heap_caps_calloc(1, sizeof *j, MALLOC_CAP_SPIRAM);
    if (s_mx) s_j = j;                        // without both there is no list
}

void jobs_start(int printer, const char *pname, const char *name, const char *from)
{
    if (!lock()) return;
    jobs_core_start(s_j, printer, pname, name, from);
    unlock();
}

void jobs_pages(int pages)
{
    if (!lock()) return;
    jobs_core_pages(s_j, pages);
    unlock();
}

void jobs_end(jobs_state_t state, int pages, const char *why)
{
    if (!lock()) return;
    jobs_core_end(s_j, state, pages, why, now_s());
    unlock();
}

void jobs_drop(void)
{
    if (!lock()) return;
    jobs_core_drop(s_j);
    unlock();
}

int jobs_cancel(uint32_t id)
{
    if (!lock()) return 0;
    int r = jobs_core_cancel(s_j, id);
    unlock();
    return r;
}

void jobs_clear(void)
{
    if (!lock()) return;
    jobs_core_clear(s_j);
    unlock();
}

void jobs_web_json(char *out, size_t cap)
{
    if (cap) out[0] = '\0';
    if (!lock()) return;
    jobs_json(s_j, now_s(), out, cap);
    unlock();
}
