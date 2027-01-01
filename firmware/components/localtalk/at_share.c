// SPDX-License-Identifier: GPL-3.0-or-later
// A Mac's LaserWriter 300 job, as every AppleTalk link shares it; see at_share.h.
#include "at_share.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "qdpict.h"

static const char *TAG = "at";

#define JOB_STACK 5120

static at_lws_port_t s_port;
static int           s_inited;
// One job on the board, from a claim that held to the job task's last line. The receiver is the
// link's task's until s_ended, and the job task's after.
static qdp_recv_t   *s_recv;                        // in PSRAM, made at the first job
static const at_lws_owner_t *volatile s_owner;
static volatile int  s_active, s_ended, s_ok;
static volatile int  s_stop;
static TaskHandle_t  s_task;

void at_lws_init(const at_lws_port_t *port)
{
    if (s_inited) return;
    s_port = *port;
    s_inited = 1;
}

static void job_task(void *arg)
{
    (void)arg;
    const at_lws_owner_t *o = s_owner;
    while (!s_ended) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(100));
        // Under its link's lock, from here and never from that link's own task: t_end follows.
        if (s_stop && !s_ended) o->stop(o->ctx);
    }
    at_lws_end_t e = { .ok = s_ok && !s_stop, .stopped = s_stop, .full = s_recv->full, .held = s_recv->used };
    e.spool = qdp_recv_file(s_recv, 0, &e.spool_len);
    e.fonts = qdp_recv_file(s_recv, 1, &e.fonts_len);
    ESP_LOGI(TAG, "shared LaserWriter: %u bytes of pages, %u of fonts, %u sent twice and "
             "%u of hints not kept, %d of color", (unsigned)e.spool_len, (unsigned)e.fonts_len,
             (unsigned)(s_recv->dropped - s_recv->slimmed), (unsigned)s_recv->slimmed, (int)s_recv->grayed);
    // Of a job that did not fit, as much as was kept.
    size_t at = 0, held = e.spool ? e.spool_len : s_recv->used;
    char line[112];
    for (int i = 0; i < 6 && s_recv->buf && qdp_pics(s_recv->buf, held, &at, line, sizeof line); i++)
        ESP_LOGI(TAG, "%s", line);
    s_port.done(s_port.ctx, &e);
    ESP_LOGI(TAG, "shared LaserWriter's task: %u bytes of stack to spare",
             (unsigned)uxTaskGetStackHighWaterMark(NULL));
    s_owner = NULL;
    s_active = 0;
    vTaskDelete(NULL);
}

// ------------------------------------------------------------- lw_share.h's ops
// On its link's task with that link's lock held (lws_stop and lws_offer from other tasks too,
// under the same lock); ctx is its owner.

static int mine(const void *ctx) { return s_active && !s_ended && s_owner == ctx; }

static void t_send(void *ctx, const lt_route_t *to, uint8_t src_sock, const uint8_t *p, size_t n)
{
    const at_lws_owner_t *o = ctx;
    o->send(o->ctx, to, src_sock, p, n);
}

static void t_log(void *ctx, const char *line)
{
    const at_lws_owner_t *o = ctx;
    if (o->log) o->log(o->ctx, line);
}

static int t_begin(void *ctx, uint8_t id, const lt_route_t *from)
{
    const at_lws_owner_t *o = ctx;
    if (!s_inited || s_active) return 1;
    if (s_port.claim(s_port.ctx, o->link, id)) return 1;
    // The job lock is ours from here, so no other link is past this line.
    if (!s_active && !s_recv)
        s_recv = heap_caps_calloc(1, sizeof *s_recv, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (s_active || !s_recv) {              // the last job's task is at its last lines, or no memory
        s_port.unclaim(s_port.ctx);
        return 1;
    }
    if (o->asks) o->asks(o->ctx, from);
    size_t cap = 0;
    uint8_t *buf = s_port.room(s_port.ctx, &cap);
    qdp_recv_init(s_recv, buf, buf ? cap : 0);
    s_stop = s_ended = s_ok = 0;
    s_owner = o;
    s_active = 1;
    // With internal RAM short a task cannot be made (docs/traps.md): the Mac waits as for a busy
    // printer, and it is tried again.
    if (xTaskCreate(job_task, "lw_share", JOB_STACK, NULL, 3, &s_task) != pdPASS) {
        s_owner = NULL;
        s_active = 0;
        s_port.unclaim(s_port.ctx);
        ESP_LOGW(TAG, "shared LaserWriter: no memory for the job's task; busy");
        return 1;
    }
    s_port.begin(s_port.ctx);
    return 0;
}

static void t_file(void *ctx, int which, uint32_t len)
{
    if (mine(ctx)) qdp_recv_begin(s_recv, which, len);
}

static void t_data(void *ctx, const uint8_t *d, size_t n)
{
    if (mine(ctx)) qdp_recv_data(s_recv, d, n);
}

static int t_filed(void *ctx) { return mine(ctx) ? qdp_recv_end(s_recv) : -1; }

static void t_end(void *ctx, int ok)
{
    if (!mine(ctx)) return;
    s_ok = ok;
    s_ended = 1;
    xTaskNotifyGive(s_task);
}

lw_share_t *at_lws_make(const at_lws_owner_t *o, uint32_t seed)
{
    lw_share_t *s = heap_caps_calloc(1, sizeof *s, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s) return NULL;
    const lws_ops_t ops = {
        .ctx = (void *)o, .send = t_send, .log = t_log, .job_begin = t_begin, .job_file = t_file,
        .job_data = t_data, .job_filed = t_filed, .job_end = t_end,
    };
    lws_init(s, &ops, seed);
    return s;
}

int at_lws_stop(void)
{
    if (!s_active || s_ended) return 0;
    s_stop = 1;
    return 1;
}
