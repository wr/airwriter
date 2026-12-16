// SPDX-License-Identifier: GPL-3.0-or-later
//
// A little of FreeRTOS on the host, for a test that runs a component's own tasks: each is a
// thread, but only one runs at a time, and it runs until it waits. When all of them wait, the
// clock jumps to the first one's time. So a run is the same every time, and ten minutes of a
// stalled printer pass at once. Nothing here is fast, fair or complete.
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "rtos.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"

#define NEVER UINT64_MAX

struct rt_task {
    void         (*fn)(void *);
    void          *arg;
    const char    *name;
    pthread_cond_t go;
    int            ready;
    const void    *on;        // what it waits for, when not ready
    uint64_t       until;
    int            woken;     // by a give, not by its time
    uint32_t       notes;
};
struct rt_sem { int count, max; };

#define TASKS 16
static struct rt_task  g_task[TASKS];
static int             g_n, g_cur;
static pthread_mutex_t g_mx = PTHREAD_MUTEX_INITIALIZER;   // held by the one that runs
static uint64_t        g_ms = 1000;
int rt_eager;

uint64_t rt_ms(void) { return g_ms; }
int64_t  esp_timer_get_time(void);
int64_t  esp_timer_get_time(void) { return (int64_t)g_ms * 1000; }

void rt_log(char level, const char *tag, const char *fmt, ...)
{
    if (!getenv("VERBOSE")) return;
    va_list a;
    va_start(a, fmt);
    fprintf(stderr, "%c (%llu) %s: ", level, (unsigned long long)g_ms, tag);
    vfprintf(stderr, fmt, a);
    fprintf(stderr, "\n");
    va_end(a);
}

// Gives the floor to the next ready task and waits for it back.
static void pass(void)
{
    int me = g_cur, next = -1;
    while (next < 0) {
        for (int k = 1; k <= g_n && next < 0; k++)
            if (g_task[(me + k) % g_n].ready) next = (me + k) % g_n;
        if (next >= 0) break;
        uint64_t t = NEVER;
        for (int k = 0; k < g_n; k++) if (g_task[k].until < t) t = g_task[k].until;
        if (t == NEVER) {
            fprintf(stderr, "every task waits, and for nothing:");
            for (int k = 0; k < g_n; k++) fprintf(stderr, " %s", g_task[k].name);
            fprintf(stderr, "\n");
            abort();
        }
        if (t > g_ms) g_ms = t;
        for (int k = 0; k < g_n; k++) if (g_task[k].until <= g_ms) g_task[k].ready = 1;
    }
    if (next == me) return;
    g_cur = next;
    pthread_cond_signal(&g_task[next].go);
    while (g_cur != me) pthread_cond_wait(&g_task[me].go, &g_mx);
}

// Waits for a give of `on`, or until the time: 1 for a give.
static int wait_on(const void *on, uint64_t until)
{
    struct rt_task *t = &g_task[g_cur];
    t->on = on;
    t->until = until;
    t->woken = t->ready = 0;
    pass();
    t->on = NULL;
    t->until = NEVER;
    return t->woken;
}

static void wake(const void *on)
{
    for (int k = 0; k < g_n; k++)
        if (!g_task[k].ready && g_task[k].on == on) {
            g_task[k].ready = g_task[k].woken = 1;
            g_task[k].until = NEVER;
        }
    if (rt_eager) pass();
}

static uint64_t until(TickType_t ticks) { return ticks == portMAX_DELAY ? NEVER : g_ms + ticks * 10ull; }

// ---- tasks

static void *thread(void *arg)
{
    struct rt_task *t = arg;
    pthread_mutex_lock(&g_mx);
    while (&g_task[g_cur] != t) pthread_cond_wait(&t->go, &g_mx);
    t->fn(t->arg);
    fprintf(stderr, "task %s returned\n", t->name);
    abort();
}

static struct rt_task *add(const char *name)
{
    if (g_n == TASKS) abort();
    struct rt_task *t = &g_task[g_n];
    memset(t, 0, sizeof *t);
    pthread_cond_init(&t->go, NULL);
    t->name = name;
    t->ready = 1;
    t->until = NEVER;
    g_n++;
    return t;
}

void rt_init(void)
{
    pthread_mutex_lock(&g_mx);
    add("test");
}

BaseType_t xTaskCreate(void (*fn)(void *), const char *name, uint32_t stack, void *arg,
                       UBaseType_t prio, TaskHandle_t *out)
{
    (void)stack;
    (void)prio;
    struct rt_task *t = add(name);
    t->fn = fn;
    t->arg = arg;
    if (out) *out = t;
    pthread_t th;
    if (pthread_create(&th, NULL, thread, t)) abort();
    pthread_detach(th);
    return pdPASS;
}

void vTaskDelay(TickType_t ticks) { wait_on(NULL, g_ms + ticks * 10ull); }

BaseType_t xTaskNotifyGive(TaskHandle_t t)
{
    t->notes++;
    wake(&t->notes);
    return pdPASS;
}

uint32_t ulTaskNotifyTake(BaseType_t clear, TickType_t ticks)
{
    struct rt_task *t = &g_task[g_cur];
    if (!t->notes && ticks) wait_on(&t->notes, until(ticks));
    uint32_t n = t->notes;
    if (n) t->notes = clear ? 0 : n - 1;
    return n;
}

UBaseType_t uxTaskGetStackHighWaterMark(TaskHandle_t t) { (void)t; return 0; }

// ---- semaphores

static SemaphoreHandle_t sem(int count)
{
    struct rt_sem *s = calloc(1, sizeof *s);
    s->count = count;
    s->max = 1;
    return s;
}
SemaphoreHandle_t xSemaphoreCreateMutex(void)  { return sem(1); }
SemaphoreHandle_t xSemaphoreCreateBinary(void) { return sem(0); }

BaseType_t xSemaphoreTake(SemaphoreHandle_t s, TickType_t ticks)
{
    uint64_t end = until(ticks);
    while (!s->count) {
        if (g_ms >= end) return pdFALSE;
        wait_on(s, end);
    }
    s->count--;
    return pdTRUE;
}

BaseType_t xSemaphoreGive(SemaphoreHandle_t s)
{
    if (s->count == s->max) return pdFALSE;
    s->count++;
    wake(s);
    return pdTRUE;
}

// ---- stream buffers

StreamBufferHandle_t xStreamBufferCreateStatic(size_t size, size_t trigger, uint8_t *buf,
                                               StaticStreamBuffer_t *sb)
{
    (void)trigger;
    *sb = (StaticStreamBuffer_t){ buf, size + 1, 0, 0 };
    return sb;
}

static size_t held(const StaticStreamBuffer_t *b) { return (b->head + b->cap - b->tail) % b->cap; }

// What fits, waiting for room for all of it as FreeRTOS does.
size_t xStreamBufferSend(StreamBufferHandle_t b, const void *d, size_t n, TickType_t ticks)
{
    uint64_t end = until(ticks);
    size_t want = n < b->cap - 1 ? n : b->cap - 1, k = 0;
    while (b->cap - 1 - held(b) < want && g_ms < end) wait_on(b, end);
    for (; k < n && held(b) < b->cap - 1; k++) {
        b->buf[b->head] = ((const uint8_t *)d)[k];
        b->head = (b->head + 1) % b->cap;
    }
    if (k) wake(b);
    return k;
}

size_t xStreamBufferReceive(StreamBufferHandle_t b, void *d, size_t max, TickType_t ticks)
{
    uint64_t end = until(ticks);
    while (!held(b) && g_ms < end) wait_on(b, end);
    size_t k = 0;
    for (; k < max && held(b); k++) {
        ((uint8_t *)d)[k] = b->buf[b->tail];
        b->tail = (b->tail + 1) % b->cap;
    }
    if (k) wake(b);
    return k;
}

BaseType_t xStreamBufferIsEmpty(StreamBufferHandle_t b) { return !held(b); }
