// SPDX-License-Identifier: GPL-3.0-or-later
// W-1102: the board's side of a Personal LaserWriter 300 (qdlaser.h).
#include "qdlaser.h"
#include "qd_link.h"
#include "qd_page.h"
#include "qd_testpage.h"
#include "serial_out.h"
#include "job_pipe.h"

#include <stdlib.h>
#include <string.h>
#include "sdkconfig.h"
#include "esp_log.h"
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif

static const char *TAG = "qdlaser";

static qdlaser_cfg_t s_cfg;
static volatile int  s_cancel;
static qd_ops_t      s_ops;      // the link's, with this module's cancelled and state

static int ops_cancelled(void *ctx)
{
    (void)ctx;
    return s_cancel || (s_cfg.cancelled && s_cfg.cancelled());
}

static void ops_state(void *ctx, qd_state_t st)
{
    (void)ctx;
    if (s_cfg.state) s_cfg.state(st);
}

// W-1144: when each page's print went, its done, and what held it, for the log. On whichever
// task runs the session.
static void ops_event(void *ctx, qd_event_t ev, int page, uint32_t ms)
{
    (void)ctx; (void)page; (void)ms;        // (the log's alone)
    switch (ev) {
    case QD_EV_PRINT:
        ESP_LOGI(TAG, "page %d: printing", page);
        break;
    case QD_EV_DONE:
        ESP_LOGI(TAG, "page %d: done, read %u ms after its print", page, (unsigned)ms);
        break;
    case QD_EV_ROOM:
        ESP_LOGI(TAG, "page %d waited %u ms for room in the printer", page, (unsigned)ms);
        break;
    case QD_EV_REPRINT:
        ESP_LOGW(TAG, "page %d: stopped by a jam or the cover; the printer prints it again", page);
        break;
    case QD_EV_RESENT:
        ESP_LOGW(TAG, "page %d sent again after a jam", page);
        break;
    case QD_EV_LOST:
        ESP_LOGE(TAG, "page %d: lost to a jam or the cover, and the printer can't print it again; "
                      "the job stops", page);
        break;
    }
}

void qdlaser_start(const qdlaser_cfg_t *cfg)
{
    s_cfg = *cfg;
}

const qd_ops_t *qdlaser_ops(void)
{
    s_ops = *qd_link_ops();
    s_ops.cancelled = ops_cancelled;
    s_ops.state = ops_state;
    s_ops.event = ops_event;
    return &s_ops;
}

void qdlaser_cancel(void)
{
    s_cancel = 1;
}

// ---------------------------------------------------------------- the port's questions

int qdlaser_identity(int hz, uint8_t *engine)
{
    if (qd_link_open(hz, 0)) return QD_E_NOMEM;
    uint8_t ctrl = 0;
    int rc = qd_ask_identity(qd_link_ops(), engine, &ctrl);
    qd_link_close();
    return rc;
}

int qdlaser_status(int hz, qd_model_t m, qd_state_t *st, qd_raw_t *raw)
{
    if (qd_link_open(hz, 0)) return QD_E_NOMEM;
    int rc = qd_ask_status(qd_link_ops(), m, 0, st, raw);
    qd_link_close();
    return rc;
}

// ---------------------------------------------------------------- the test page

typedef struct {
    qd_session_t *s;
    int           err;           // the session's first error
    int           too_big;
} tp_ctx_t;

static int tp_open(void *ctx, int page, const qd_media_t *md)
{
    tp_ctx_t *c = ctx;
    if (!c->err) c->err = qd_session_open(c->s, page + 1, md);
    return c->err;
}

static int tp_row(void *ctx, const uint8_t *codes, size_t n)
{
    tp_ctx_t *c = ctx;
    if (!c->err) c->err = qd_session_row(c->s, codes, n);
    return c->err;
}

static int tp_print(void *ctx)
{
    tp_ctx_t *c = ctx;
    if (!c->err) c->err = qd_session_print(c->s);
    return c->err;
}

static void tp_note(void *ctx, int page, int apple, uint32_t bytes, int too_big)
{
    (void)page; (void)apple; (void)bytes;   // (bytes: the log's alone)
    tp_ctx_t *c = ctx;
    c->too_big = too_big;
    if (too_big) ESP_LOGW(TAG, "test page: didn't fit in the printer's memory");
    else ESP_LOGI(TAG, "test page: %u bytes of codes", (unsigned)bytes);
}

// The page is not drawn any further once the session has failed or been asked to stop.
static int tp_stop(void *ctx)
{
    tp_ctx_t *c = ctx;
    return c->err || ops_cancelled(NULL);
}

int qdlaser_test_page(int hz, qd_model_t m, const tp_info_t *info)
{
    tp_geom_t g;
    static uint8_t toner[256];
    if (!info || qd_tp_geom(m, &g, toner)) return QD_E_MODEL;
    s_cancel = 0;                    // a cancel a job left behind is not this page's
    if (qd_link_open(hz, 1)) {
        ESP_LOGE(TAG, "test page: no memory for the link");
        return QD_E_NOMEM;
    }
    const qd_job_cfg_t jc = { .model = m, .stall_ms = CONFIG_AIRWRITER_STALL_ABORT * 1000u };
    tp_ctx_t c = { .s = qd_session_new(qdlaser_ops(), &jc) };
    qd_page_t *pg = NULL;
    int rc = c.s ? qd_session_begin(c.s) : QD_E_NOMEM;
    if (!rc) {
        qd_page_cfg_t pc = { .model = m, .screen = info->screen, .gain = info->gain,
                             .sink = { tp_open, tp_row, tp_print, tp_note, &c } };
        pg = qd_page_new(&pc);
        if (!pg) {
            rc = QD_E_NOMEM;
        } else {
            rip_stage_t st;
            qd_page_stage(pg, &st);
            tp_info_t ti = *info;
            ti.geom = &g;
            ti.stop = tp_stop;
            ti.stop_ctx = &c;
            int drawn = tp_page(&ti, &st);
            rc = c.err ? c.err
               : drawn == TP_NOMEM ? QD_E_NOMEM
               : drawn == TP_STOPPED ? QD_E_CANCEL
               : drawn == TP_STAGE || c.too_big ? QD_E_FAULT
               : qd_session_end(c.s);
        }
    }
    if (rc && c.s) qd_session_abort(c.s);      // 8A 00, 81 00, Ready on: once, if it wrote
    ESP_LOGI(TAG, "test page: %s (%d)", rc ? "not printed" : "printed", rc);
    qd_page_free(pg);                          // both take NULL
    qd_session_free(c.s);
    qd_link_close();
    s_cancel = 0;
    return rc;
}

// ---------------------------------------------------------------- a job

typedef struct {
    qd_session_t *s;
    qd_page_t    *page;
    uint8_t      *copy;          // the session's copy of what the printer holds (W-1144)
    rip_stage_t   stage;         // the target's by pointer; filled in when the rip begins
    qd_model_t    model;
    ht_algo_t     screen;
    int           gain;
    int           keep;          // the record's screen is not Apple's: keep an Apple page
    int           linked;        // the link is open for the job
    int           began;         // qd_session_begin returned QD_OK
    volatile int  err;           // the first session error
} job_t;

static job_t s_job;

// PSRAM free, for the log; 0 on a host.
static unsigned psram_free(void)
{
#ifdef ESP_PLATFORM
    return (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
#else
    return 0;
#endif
}

// The copy is PSRAM's or nothing: it never comes out of internal RAM. *cap its bytes, 0 none.
static uint8_t *copy_alloc(size_t *cap)
{
#ifdef ESP_PLATFORM
    const uint32_t caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
    *cap = qd_copy_size(heap_caps_get_free_size(caps), heap_caps_get_largest_free_block(caps));
    uint8_t *p = *cap ? heap_caps_malloc(*cap, caps) : NULL;
#else
    *cap = QD_COPY_CAP;
    uint8_t *p = malloc(*cap);
#endif
    if (!p) *cap = 0;
    return p;
}

static void job_free(void)
{
    qd_page_free(s_job.page);        // both take NULL
    qd_session_free(s_job.s);
    free(s_job.copy);
    if (s_job.linked) qd_link_close();
    memset(&s_job, 0, sizeof s_job);
    s_cancel = 0;                    // a cancel is the job's: it ends with it
}

// The job cannot go on: the first error is kept, the printer is told (8A 00, 81 00, 84 01:
// once, and only if the session wrote; qd_session_abort), and the job pipeline is released. On
// the rip task.
static void job_failed(int rc)
{
    if (s_job.err) return;
    s_job.err = rc;
    if (s_job.s) qd_session_abort(s_job.s);
    job_pipe_abort();
}

// The page stage's sink is the session.
static int sk_open(void *ctx, int page, const qd_media_t *md)
{
    (void)ctx;
    int rc = s_job.err ? s_job.err : qd_session_open(s_job.s, page + 1, md);
    if (rc) job_failed(rc);
    return rc;
}

static int sk_row(void *ctx, const uint8_t *codes, size_t n)
{
    (void)ctx;
    int rc = s_job.err ? s_job.err : qd_session_row(s_job.s, codes, n);
    if (rc) job_failed(rc);
    return rc;
}

static int sk_print(void *ctx)
{
    (void)ctx;
    int rc = s_job.err ? s_job.err : qd_session_print(s_job.s);
    if (rc) job_failed(rc);
    return rc;
}

static void sk_note(void *ctx, int page, int apple, uint32_t bytes, int too_big)
{
    (void)ctx;
    if (s_cfg.page) s_cfg.page(page, apple, bytes, too_big);
}

// What the stage is until the rip begins has made it: a page it is offered is refused.
static int stage_refuse(void *ctx, int index, uint32_t w, uint32_t h)
{
    (void)ctx; (void)index; (void)w; (void)h;
    return -1;
}

// The rip begins (job_pipe_target_t.colour_ok), on the rip task under the job lock and before
// its first row: the link opens for pages, the session begins (the identity must be the
// model's), and the page stage is made, with the pool's second half to keep a page in.
static int job_rip_begin(void *ctx)
{
    (void)ctx;
    int hz = 0;
    if (!serial_out_clock(&hz)) { job_failed(QD_E_OFFLINE); return 0; }
    if (qd_link_open(hz, 1)) {
        ESP_LOGE(TAG, "no memory for the link");
        job_failed(QD_E_NOMEM);
        return 0;
    }
    s_job.linked = 1;
    int rc = qd_session_begin(s_job.s);
    if (rc) {
        ESP_LOGE(TAG, "the printer would not start the job: %d", rc);
        job_failed(rc);
        return 0;
    }
    s_job.began = 1;
    size_t cap = 0;
    uint8_t *keep = s_job.keep ? job_pipe_keep(&cap) : NULL;
    const int again = s_job.keep && job_pipe_again();
    if (s_job.keep && !keep && !again)
        ESP_LOGW(TAG, "no room to keep a page: one too big for the printer will fail");
    qd_page_cfg_t pc = {
        .model = s_job.model, .screen = s_job.screen, .gain = s_job.gain,
        .keep = keep, .keep_cap = cap, .again = again,
        .sink = { .open = sk_open, .row = sk_row, .print = sk_print, .note = sk_note },
    };
    s_job.page = qd_page_new(&pc);
    if (!s_job.page) {
        ESP_LOGE(TAG, "no memory for the page");
        job_failed(QD_E_NOMEM);
        return 0;
    }
    qd_page_stage(s_job.page, &s_job.stage);
    return 0;                        // gray: the printer is black only
}

int qdlaser_job_begin(qd_model_t m, ht_algo_t screen, int gain, int manual, job_pipe_target_t *t)
{
    const printer_caps_t *caps = qd_caps(m);
    if (!caps || !t) return -1;
    job_free();                      // nothing should be held; belt and braces
    if (!serial_out_clock(NULL)) return -1;
    // W-1144: a copy of what the printer holds, to send again after a jam. Without it a jam
    // has the printer's own recovery, which prints again only the first page it was sent.
    const unsigned before = psram_free();
    (void)before;                    // (the log's alone)
    size_t cap;
    s_job.copy = copy_alloc(&cap);
    if (s_job.copy)
        ESP_LOGI(TAG, "copy of the printer's pages: %u bytes; PSRAM free %u, then %u",
                 (unsigned)cap, before, psram_free());
    else
        ESP_LOGW(TAG, "no memory for a copy of the printer's pages (PSRAM free %u): a jam "
                      "after the first page will stop the job", before);
    const qd_job_cfg_t jc = { .model = m, .manual = manual,
                              .stall_ms = CONFIG_AIRWRITER_STALL_ABORT * 1000u,
                              .copy = s_job.copy, .copy_cap = cap };
    s_job.s = qd_session_new(qdlaser_ops(), &jc);
    if (!s_job.s) {
        ESP_LOGE(TAG, "no memory for the session");
        job_free();
        return -1;
    }
    const int apple = screen == HT_APPLE || screen == HT_APPLE_LW;
    s_job.model = m;
    s_job.screen = screen;
    s_job.gain = gain;
    s_job.keep = !apple;
    s_job.stage.page_begin = stage_refuse;
    // W-1174: the toner curve and crisp text and lines, as qd_rip_cfg gives the host's.
    static uint8_t toner[256];
    qd_toner_curve(toner);
    *t = (job_pipe_target_t){
        .caps = caps, .stage = &s_job.stage, .dither = apple ? HT_APPLE_LW : screen,
        .gain = gain, .keep = !apple, .colour_ok = job_rip_begin, .tone = qd_tone_for(screen, toner), .lineart = 1,
    };
    return 0;
}

int qdlaser_job_error(void)
{
    return s_job.err;
}

int qdlaser_job_failed_pages(void)
{
    return s_job.page ? qd_page_failed(s_job.page) : 0;
}

int qdlaser_job_end(int aborted)
{
    int rc = s_job.err;
    const int failed = qdlaser_job_failed_pages();
    if (!rc && !aborted && s_job.began) {
        rc = qd_session_end(s_job.s);
        if (rc) s_job.err = rc;
    } else if (!rc) {
        rc = aborted ? QD_E_CANCEL : QD_E_FAULT;   // ended short with no error of its own
    }
    if (rc && s_job.s) qd_session_abort(s_job.s);
    if (!rc && failed) rc = QD_E_FAULT;              // a page that didn't fit in its memory
    if (s_job.s) ESP_LOGI(TAG, "job over: %s (%d)", rc ? "not printed" : "printed", rc);
    job_free();
    return rc;
}
