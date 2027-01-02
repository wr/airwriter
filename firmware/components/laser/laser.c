// SPDX-License-Identifier: GPL-3.0-or-later
// The AppleTalk printers (W-1082, W-1088); see laser.h.
//
// Locks, in the only order they are taken: s_client_mx (who uses the PAP
// client, and which link it rides), then a link's own lock (localtalk_locked,
// ethertalk_locked), then s_mu (everything else here). The client's callbacks
// run on a link's task under that link's lock, so they take s_mu alone and
// never call out: what they learn the laser task acts on. The printer list's
// callbacks (laser_cfg_t) are called with none of these held; it may call in
// here holding its own lock, never the other way round.
#include "laser.h"
#include "lw_core.h"
#include "lw_query.h"
#include "lw_caps.h"
#include "ps_page.h"
#include "iw_stage.h"
#include "localtalk.h"
#include "ethertalk.h"
#include "pap_client.h"
#include "pap_relay.h"
#include "sdkconfig.h"

#include <stdio.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"
#include "nvs.h"

static const char *TAG = "laser";

#define STALL_MS   (CONFIG_AIRWRITER_STALL_ABORT * 1000u)
#define SPOOL      (16 * 1024)       // between the rip and the client: 4 SendData answers
#define QUERY_BUSY_MS 60000          // a query waits out a busy printer this long
#define SP_BUSY_MS 8000              // W-1099: the start page job, while the page waits
#define SP_WAIT_MS 25000             // the page's request, for the printer's answer
#define INFO_VER   1
// The first look waits (laser_cfg_t's first_look_ms) for Wi-Fi and Infinite
// Mac's TLS handshake to settle: lookups and their answers take Wi-Fi buffers
// from internal RAM, which the handshake's AES needs too (board 1, W-1088: it
// failed once at boot). Each look sends its three types this far apart, and
// all of them again LOOK_AGAIN_MS later: a lookup is one broadcast, and a
// cable can lose it. The cables' own looks (lwc_want_t's look_cable), every
// LW_CABLE_LOOK_MS, send the three once: the next is seconds away.
#define LOOK_STEP_MS  300
#define LOOK_AGAIN_MS 1500

enum { USE_NONE, USE_QUERY, USE_JOB, USE_RELAY };
#define RELAY_BUF  (16 * 1024)       // each way, in PSRAM

static laser_cfg_t       s_cfg;
static SemaphoreHandle_t s_mu, s_client_mx, s_ended_sem;
static TaskHandle_t      s_task;
static int               s_started;

// A target as the board keeps it, beside lw_core's t[] of the same index.
typedef struct {
    uint8_t     id, kind;
    int8_t      where, slot;
    uint8_t     name[NBP_NAME_MAX + 1];
    char        name_utf8[3 * NBP_NAME_MAX + 1];
    char        dither[12];
    uint8_t     gain, dark, have_info;
    lw_info_t   info;
    lw_caps_t   caps;
    uint8_t     raw_status[256];    // its last status as it sent it (Pascal, MacRoman)
    iw_link_t   iw;                 // an ImageWriter's: what its last stream left it owed
    // What its slot was last told (the laser task's). W-1090: an ImageWriter's ribbon, -1
    // unknown, 0 black, 1 colour.
    int8_t      pushed_slot, pushed_state, pushed_busy, pushed_ribbon;
    const char *pushed_reason;
    char        pushed_msg[240];
} tgt_t;

// The bulk of this file's state lives in PSRAM (laser_start allocates it):
// Wi-Fi and lwIP take their buffers from internal RAM, and with ~20 KB more
// of it used every TCP reply over one segment stalled on board 1 (W-1082
// bench, 2026-10-22), as with the relay's TLS buffers (docs/traps.md).
typedef struct {
    lwc_t      core;                                // under s_mu
    tgt_t     *tg[LWC_TARGETS];                     // under s_mu: made as printers come (1 KB each)
    int        n_tg;
    // laser_set_targets' scratch, under s_mu: 1.3 KB at 32 printers, too much for the stacks it
    // runs on (an AirPrint worker's, when a job is refused).
    lwc_target_in_t set_in[LWC_TARGETS];
    tgt_t     *set_old[LWC_TARGETS];
    lw_caps_t  job_caps;                            // the job's, steady while it prints
    pap_relay_t relay;                              // W-1088: a Mac's job for another link's printer
    lw_parse_t parse;                               // the query's answers (link task, then ours)
    uint8_t    query[4096];                         // the query job, probe and padding
    iw_link_t  iw;                                  // under s_mu: the job's copy (iw_take)
    iw_scan_t  iw_scan;                             // a relayed Mac's stream (its link's task)
} big_t;
static big_t *s_big;
#define s_core  (s_big->core)
#define s_tg    (s_big->tg)
#define s_parse (s_big->parse)

// Under s_mu.
static char      s_ps_error[128];
static char      s_last[48] = "";                   // the last job's end
// Where the last job's time went (W-1082 bench): the rip waiting on a full
// spool is the link; the printer waiting on us is the rip or the upload.
typedef struct {
    uint32_t ms, rip_wait_ms, printer_wait_ms, reads, resends, ram_low;
} job_stats_t;
static job_stats_t s_stats;
static uint64_t    s_job_t0;
static int       s_status_id = -1;                  // whose status was asked last
static int       s_open_id = -1;                    // whom an OpenConn is for
static int       s_job_id = -1, s_job_slot = -1;    // the job's target and slot
static int       s_look_now;
static volatile int s_iw_id = -1;                   // whose s_big->iw is, -1 for none
static volatile int s_iw_fresh;                     // none of its stream's bytes yet

// The relay (W-1088); whose printer, the Mac's link and its node are the relay's own.
static SemaphoreHandle_t s_relay_mx;
static volatile int s_relay_jobs, s_relay_answered, s_relay_gone;  // the jobs the relay's last
                                        // connection carried, those the printer answered, and
                                        // the last one's Mac vanished (W-1161)
static volatile int s_relay_iw;         // it is for an ImageWriter
static volatile int s_relay_end;        // papc_end_t of its printer's connection
static int       s_relay_locked;

// W-1099: the start page, asked for from the web server's task (under
// s_sp_mx, one at a time) and taken by the laser task (under s_mu). Each
// request has its number, so an answer that comes after its request gave up
// is not the next one's.
static SemaphoreHandle_t s_sp_mx, s_sp_sem;
static int       s_sp_id = -1, s_sp_on;
static uint32_t  s_sp_seq;
static volatile uint32_t s_sp_done;                 // the request answered last
static volatile int s_sp_rc;

// The laser task's.
static int       s_pc_link = -1;
static int       s_query_id = -1;                   // whom the query in flight asked (review M12)
static laser_at_t s_query_at;                       // and where (W-1098)
static int       s_ask_sp = -1;                     // the aw: job in flight sets the start page (0, 1)
static uint32_t  s_ask_seq;                         // and answers this request
// A job's OpenConn, run on the laser task (its stack is sized for the send
// path; an IPP worker's is not: review I5).
static volatile int s_open_req, s_open_rc;
static lt_route_t s_open_route;
static SemaphoreHandle_t s_open_sem;
static int       s_ready = -2;
static int       s_links[3] = { -1, -1, -1 };

// The client and its connection.
static pap_client_t *s_pc;
static StreamBufferHandle_t s_spool;
static StaticStreamBuffer_t s_spool_cb;
static volatile int s_use = USE_NONE;
static volatile int s_ended = -1;                   // papc_end_t of the connection
static volatile int s_spool_eof, s_job_abort, s_job_failed, s_cancel_req;
static volatile uint32_t s_sent;
static char      s_line[160];                       // a job's output, a line at a time
static size_t    s_line_n;
static ps_t     *s_ps;
static rip_stage_t s_stage;

static uint64_t now_ms(void) { return (uint64_t)(esp_timer_get_time() / 1000); }

static const char *link_name(int link)
{
    switch (link) {
    case AT_LINK_CABLE:
    case AT_LINK_CABLE_P1: return "cable";
    case AT_LINK_TUNNEL: return "tunnel";
    case AT_LINK_ZONE:   return "zone";
    case AT_LINK_RADIO:  return "radio";
    default:             return "";
    }
}

static void lock(void)   { xSemaphoreTake(s_mu, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_mu); }

// The t[] index of target id, or -1. Under s_mu.
static int ti_of(int id) { return id < 0 ? -1 : lwc_target(&s_core, id); }

// ------------------------------------------------------------- an ImageWriter's stream
// A stream cut short leaves an ImageWriter counting the rest of a strip, and its Option Card
// passes the next connection's bytes on into it: without a resync the next job's start is
// taken as dots and its strips print as text. So each ImageWriter of the list's keeps what
// the printer port's does (iw_link_t, main.c's printer_out). A job, a test page or a relayed
// Mac's connection works on a copy, put back once it is over and only if any of its bytes
// went to the printer: one that never opened, or was stopped first, leaves things as they were.

// Under s_mu.
static void iw_take(int ti)
{
    s_big->iw = s_tg[ti]->iw;
    iw_link_job_start(&s_big->iw);
    iw_scan_init(&s_big->iw_scan);
    s_iw_fresh = 1;
    s_iw_id = s_tg[ti]->id;
}

// Before each write of the stream: what goes ahead of its first byte. out takes the bytes.
static void iw_first(iw_out_fn out, void *ctx)
{
    if (!s_iw_fresh) return;
    s_iw_fresh = 0;
    lock();
    int lead = iw_link_lead(&s_big->iw);
    unlock();
    if (lead)
        ESP_LOGW(TAG, "printer %d: %s first, for where its last job stopped", s_iw_id,
                 lead & IW_LEAD_RESYNC ? lead & IW_LEAD_FF ? "a resync and a form feed"
                                                           : "a resync" : "a form feed");
    iw_lead(lead, out, ctx);
}

// The stream is over: clean, all of it went to the printer. Under s_mu.
static void iw_give(int clean, int at_tof)
{
    int ti = ti_of(s_iw_id);
    s_iw_id = -1;
    iw_link_job_end_at(&s_big->iw, clean, at_tof);
    if (ti >= 0 && s_pc->sent_bytes) s_tg[ti]->iw = s_big->iw;
}

// A printer switched on takes where its paper is for top of form: no form feed is owed
// (iw_link_power_lost). The resync still goes, which a fresh printer ignores. Under s_mu.
static void iw_powered_up(void)
{
    for (int k = 0; k < s_big->n_tg; k++) {
        if (!lwc_powered_up(&s_core, k) || s_tg[k]->kind != LASER_KIND_IW) continue;
        iw_link_power_lost(&s_tg[k]->iw);
        if (s_iw_id == s_tg[k]->id) iw_link_power_lost(&s_big->iw);
    }
}

// ------------------------------------------------------------- the client's links

typedef struct { int op; lt_route_t r; uint32_t busy; int rc; } call_t;
enum { OP_OPEN, OP_OPEN_MULTI, OP_STATUS, OP_CANCEL, OP_CLOSE, OP_FINISH, OP_DOWN };

static void do_call(void *arg)
{
    call_t *c = arg;
    uint64_t now = now_ms();
    switch (c->op) {
    case OP_OPEN:   c->rc = papc_open(s_pc, &c->r, c->busy, now); break;
    case OP_OPEN_MULTI: c->rc = papc_open_multi(s_pc, &c->r, c->busy, now); break;
    case OP_STATUS: papc_status(s_pc, &c->r, now); break;
    case OP_CANCEL: papc_cancel(s_pc, now); break;
    case OP_CLOSE:  papc_close(s_pc, now); break;
    case OP_FINISH: papc_finish(s_pc, now); break;
    case OP_DOWN:   papc_link_down(s_pc, now); break;
    }
}

// Runs a client call on the link it rides. Holds s_client_mx.
static int call(int op, const lt_route_t *r, uint32_t busy)
{
    call_t c = { .op = op, .busy = busy, .rc = -1 };
    if (r) c.r = *r;
    if (s_pc_link < 0) return -1;
    int sock = at_link_cable_sock(s_pc_link);
    int ran = sock >= 0 ? localtalk_locked(sock, do_call, &c) : ethertalk_locked(do_call, &c);
    return ran < 0 ? -1 : op == OP_OPEN || op == OP_OPEN_MULTI ? c.rc : 0;
}

// The client rides `link` from now: only while it has no connection. Holds s_client_mx.
static void ride(int link)
{
    if (link == s_pc_link) return;
    if (at_link_cable_sock(s_pc_link) >= 0) localtalk_attach(at_link_cable_sock(s_pc_link), NULL);
    else if (s_pc_link >= 0) ethertalk_attach(s_pc_link, NULL);
    if (at_link_cable_sock(link) >= 0) localtalk_attach(at_link_cable_sock(link), s_pc);
    else if (link >= 0) ethertalk_attach(link, s_pc);
    s_pc_link = link;
}

// Empties the spool. Only while no connection reads it (it has one reader).
static void spool_reset(void)
{
    uint8_t junk[64];
    while (xStreamBufferReceive(s_spool, junk, sizeof junk, 0) > 0) {}
    s_spool_eof = 0;
}

// ------------------------------------------------------------- client callbacks
// On a link's task, its lock held.

static size_t pc_read(void *ctx, uint8_t *buf, size_t max, int *eof)
{
    (void)ctx;
    if (s_use == USE_RELAY) return pap_relay_prn_read(&s_big->relay, buf, max, eof);
    if (s_use == USE_NONE) {
        *eof = 1;
        return 0;
    }
    size_t n = xStreamBufferReceive(s_spool, buf, max, 0);
    s_sent += (uint32_t)n;
    *eof = s_spool_eof && xStreamBufferIsEmpty(s_spool);
    return n;
}

static void pc_output(void *ctx, const uint8_t *d, size_t n)
{
    (void)ctx;
    if (s_use == USE_RELAY) {
        pap_relay_prn_output(&s_big->relay, d, n);
        return;
    }
    if (s_use == USE_QUERY) {
        lw_parse_feed(&s_parse, d, n);
        return;
    }
    for (size_t k = 0; k < n; k++) {
        if (d[k] != '\r' && d[k] != '\n') {
            if (s_line_n < sizeof s_line - 1) s_line[s_line_n++] = (char)d[k];
            continue;
        }
        if (!s_line_n) continue;
        s_line[s_line_n] = '\0';
        s_line_n = 0;
        ESP_LOGI(TAG, "printer: %s", s_line);
        char msg[sizeof s_ps_error];
        if (lw_ps_error(s_line, msg, sizeof msg)) {
            lock();
            if (!s_ps_error[0]) memcpy(s_ps_error, msg, sizeof s_ps_error);
            unlock();
        }
    }
}

static void pc_status(void *ctx, const uint8_t *pstr)
{
    (void)ctx;
    lock();
    // A busy OpenConn's status is its printer's; a SendStatus answer is for
    // whichever printer was asked last.
    int id = s_pc->phase == PAPC_OPENING ? s_open_id : s_status_id;
    int ti = ti_of(id);
    lwc_status(&s_core, ti, pstr, now_ms());
    if (ti >= 0) memcpy(s_tg[ti]->raw_status, pstr, 1 + (size_t)pstr[0]);
    unlock();
    if (s_use == USE_RELAY && id == s_big->relay.to) pap_relay_prn_status(&s_big->relay, pstr);
}

static void pc_opened(void *ctx)
{
    (void)ctx;
    if (s_use == USE_RELAY) pap_relay_prn_opened(&s_big->relay);
}

// The printer's EOF for one of a relayed connection's jobs (W-1095).
static void pc_job_eof(void *ctx)
{
    (void)ctx;
    if (s_use == USE_RELAY) pap_relay_prn_eof(&s_big->relay);
}

static void pc_ended(void *ctx, papc_end_t how)
{
    (void)ctx;
    if (s_use == USE_RELAY) {
        s_relay_end = (int)how;
        pap_relay_prn_ended(&s_big->relay, how);
        if (s_task) xTaskNotifyGive(s_task);
        return;
    }
    s_ended = (int)how;
    xSemaphoreGive(s_ended_sem);
    if (s_task) xTaskNotifyGive(s_task);
}

static void pc_log(void *ctx, const char *line)
{
    (void)ctx;
    ESP_LOGI(TAG, "%s", line);
}

static void found(int link, const nbp_tuple_t *t, const lt_route_t *r)
{
    lock();
    lwc_found(&s_core, t, (uint8_t)link, r, now_ms());
    iw_powered_up();
    unlock();
}

// W-1098: a printer switched on checks its name is free: look a moment after.
// On the link's task.
static void name_check(int link, const nbp_tuple_t *t)
{
    lock();
    uint64_t was = s_core.check_look_at;
    lwc_name_check(&s_core, t, (uint8_t)link, now_ms());
    iw_powered_up();
    int armed = s_core.check_look_at != was;
    unlock();
    if (!armed) return;
    char ty[3 * NBP_NAME_MAX + 1];
    nbp_utf8(ty, sizeof ty, t->type);
    ESP_LOGI(TAG, "a %s checks its name on the %s: looking in %d s", ty, link_name(link),
             LW_CHECK_SETTLE_MS / 1000);
}

// ------------------------------------------------------------- targets

void laser_set_targets(const laser_target_t *in, int n)
{
    if (!s_started) return;
    if (n > LWC_TARGETS) n = LWC_TARGETS;
    lock();
    lwc_target_in_t *ci = s_big->set_in;
    // Each printer keeps its block as the list moves; the others' are for the new ones, and wait
    // past n_tg when there are too many. None is freed: the laser task may be reading one.
    tgt_t **old = s_big->set_old;
    const int old_n = s_big->n_tg;
    memcpy(old, s_tg, sizeof s_big->tg);
    memset(s_tg, 0, sizeof s_big->tg);
    for (int k = 0; k < n; k++)
        for (int j = 0; j < old_n && !s_tg[k]; j++)
            if (old[j] && old[j]->id == in[k].id) {
                s_tg[k] = old[j];
                old[j] = NULL;
            }
    for (int k = 0, j = 0; k < LWC_TARGETS; k++) {
        if (s_tg[k]) continue;
        while (j < LWC_TARGETS && !old[j]) j++;
        if (j < LWC_TARGETS) {
            s_tg[k] = old[j++];
            s_tg[k]->id = 0;                       // nobody's now
        } else if (k < n) {
            s_tg[k] = heap_caps_calloc(1, sizeof(tgt_t), MALLOC_CAP_SPIRAM);
            if (!s_tg[k]) s_tg[k] = calloc(1, sizeof(tgt_t));
            if (s_tg[k]) continue;
            ESP_LOGE(TAG, "no memory for AppleTalk printer %d of %d", k + 1, n);
            n = k;
        }
    }
    for (int k = 0; k < n; k++) {
        ci[k] = (lwc_target_in_t){ .id = in[k].id, .kind = in[k].kind,
                                   .cable = in[k].any_cable ? LWC_ANY
                                          : in[k].where == AT_LINK_CABLE ? LWC_ON_CABLE
                                          : in[k].where == AT_LINK_CABLE_P1 ? LWC_ON_CABLE_P1 : LWC_ANY };
        memcpy(ci[k].name, in[k].name, sizeof ci[k].name);
        tgt_t *g = s_tg[k];
        // A cut stream is owed its resync, shared or not; what its slot was told holds while it
        // keeps the slot, and else its slot hears the whole state again.
        const int known = g->id == in[k].id;
        if (!known) memset(g, 0, sizeof *g);
        if (!known || g->slot != in[k].slot || g->slot <= 0) g->pushed_slot = -1;
        g->id = in[k].id;
        g->kind = in[k].kind;
        g->where = in[k].where;
        g->slot = in[k].slot;
        memcpy(g->name, in[k].name, sizeof g->name);
        nbp_utf8(g->name_utf8, sizeof g->name_utf8, g->name);
        snprintf(g->dither, sizeof g->dither, "%s", in[k].dither[0] ? in[k].dither : "atkinson");
        g->gain = in[k].gain;
        g->dark = in[k].dark;
        g->have_info = in[k].have_info;
        g->info = in[k].info;
        if (g->have_info) lw_caps_fill(&g->caps, &g->info);
        g->raw_status[0] = 0;
    }
    s_big->n_tg = n;
    lwc_targets(&s_core, ci, n, now_ms());
    unlock();
    if (s_task) xTaskNotifyGive(s_task);
}

void laser_look_now(void)
{
    if (!s_started) return;
    lock();
    lwc_look_now(&s_core, now_ms());
    s_look_now = 1;
    unlock();
    if (s_task) xTaskNotifyGive(s_task);
}

// ------------------------------------------------------------- the query

// Sends s_big->query's n bytes, a job that prints nothing and answers in aw:
// lines (the query, or W-1099's start page), its answers into s_parse; the
// laser task's query_done reads them once the connection ends. 0, 1 with the
// client taken (nothing sent), or -1 when the open failed.
static int ask(int id, int link, const lt_route_t *r, size_t n, uint32_t busy_ms)
{
    xSemaphoreTake(s_client_mx, portMAX_DELAY);
    if (s_use != USE_NONE) {
        xSemaphoreGive(s_client_mx);
        return 1;
    }
    ride(link);
    spool_reset();
    xStreamBufferSend(s_spool, s_big->query, n, 0);
    s_spool_eof = 1;
    lw_parse_init(&s_parse);
    s_ended = -1;
    xSemaphoreTake(s_ended_sem, 0);
    s_use = USE_QUERY;
    s_query_id = id;
    s_query_at = (laser_at_t){ .link = link, .net = r->addr.net, .node = r->addr.node, .pages = -1 };
    lock();
    s_status_id = s_open_id = id;
    unlock();
    int rc = call(OP_OPEN, r, busy_ms);
    xSemaphoreGive(s_client_mx);
    if (rc) s_use = USE_NONE;
    return rc ? -1 : 0;
}

static void query_start(int id, int link, const lt_route_t *r)
{
    int rc = ask(id, link, r, lw_query_job(s_big->query, sizeof s_big->query), QUERY_BUSY_MS);
    if (rc > 0) return;
    if (rc) {
        lock();
        lwc_queried(&s_core, ti_of(id), 0, now_ms());
        unlock();
        if (s_cfg.queried) s_cfg.queried(id, 0, NULL, NULL);
        return;
    }
    ESP_LOGI(TAG, "asking printer %d what it is", id);
}

// ------------------------------------------------------------- the start page
// W-1099. On the laser task.

static void sp_answer(uint32_t seq, int rc)
{
    s_sp_rc = rc;
    s_sp_done = seq;
    xSemaphoreGive(s_sp_sem);
}

// The request the page made, if any, once the client is free of queries.
static void start_page_start(void)
{
    lock();
    int id = s_sp_id, on = s_sp_on;
    uint32_t seq = s_sp_seq;
    s_sp_id = -1;
    int ti = id >= 0 ? ti_of(id) : -1;
    lwc_view_t v = lwc_view(&s_core, ti, now_ms());
    lt_route_t r = v.idx >= 0 ? s_core.heard[v.idx].route : (lt_route_t){ 0 };
    int link = v.idx >= 0 ? s_core.heard[v.idx].link : -1;
    int ok = ti >= 0 && s_tg[ti]->kind == LASER_KIND_LW && s_tg[ti]->have_info && link >= 0;
    unlock();
    if (id < 0) return;
    if (!ok) {
        sp_answer(seq, LASER_SP_NOT_HEARD);
        return;
    }
    int rc = ask(id, link, &r, lw_start_page_job(s_big->query, sizeof s_big->query, on), SP_BUSY_MS);
    if (rc) {
        sp_answer(seq, rc > 0 ? LASER_SP_BUSY : LASER_SP_NO_ANSWER);
        return;
    }
    // Only once it is this job's: a query's end is told apart by it, on this
    // task, which reads the end later.
    s_ask_sp = on;
    s_ask_seq = seq;
    ESP_LOGI(TAG, "turning printer %d's start page %s", id, on ? "on" : "off");
}

static void start_page_done(void)
{
    int id = s_query_id, got = s_parse.info.start_page;
    int want = s_ask_sp ? LW_START_ON : LW_START_OFF;
    int rc = s_ended == PAPC_END_BUSY ? LASER_SP_BUSY
           : got == want ? LASER_SP_OK
           : s_parse.refused ? LASER_SP_REFUSED : LASER_SP_NO_ANSWER;
    lw_info_t info;
    int tell = 0;
    lock();
    int ti = ti_of(id);
    if (ti >= 0 && got && s_tg[ti]->have_info) {
        s_tg[ti]->info.start_page = (uint8_t)got;
        info = s_tg[ti]->info;
        tell = 1;
    }
    unlock();
    static const char *const why[] = { "done", "printer busy", "password refused", "no answer", "" };
    ESP_LOGI(TAG, "start page for printer %d: %s, %s", id,
             got == LW_START_ON ? "on" : got == LW_START_OFF ? "off" : "unknown", why[rc]);
    s_ask_sp = -1;
    s_use = USE_NONE;
    if (tell && s_cfg.queried) s_cfg.queried(id, 1, &info, NULL);   // no new address: no rename
    sp_answer(s_ask_seq, rc);
}

int laser_set_start_page(int id, int on)
{
    if (!s_started) return LASER_SP_NOT_HEARD;
    xSemaphoreTake(s_sp_mx, portMAX_DELAY);
    lock();
    uint32_t me = ++s_sp_seq;
    s_sp_id = id;
    s_sp_on = on ? 1 : 0;
    unlock();
    xTaskNotifyGive(s_task);
    int rc = LASER_SP_NO_ANSWER;
    uint64_t until = now_ms() + SP_WAIT_MS;
    for (uint64_t t; (t = now_ms()) < until;) {
        if (xSemaphoreTake(s_sp_sem, pdMS_TO_TICKS(until - t)) != pdTRUE) break;
        if (s_sp_done == me) {
            rc = s_sp_rc;
            break;
        }
    }
    lock();
    s_sp_id = -1;                                   // not taken yet: never sent
    unlock();
    xSemaphoreGive(s_sp_mx);
    return rc;
}

// ------------------------------------------------------------- the query's end

static void query_done(void)
{
    if (s_ask_sp >= 0) {
        start_page_done();
        return;
    }
    int ok = s_ended == PAPC_END_OK && s_parse.info.complete;
    int id = s_query_id;
    lock();
    int ti = ti_of(id);
    // Taken off the list since it was asked: its answers go nowhere (review M12).
    if (ti < 0) {
        unlock();
        ESP_LOGW(TAG, "query: answered for printer %d, no longer in the list; dropped", id);
        s_use = USE_NONE;
        return;
    }
    if (ok) {
        tgt_t *g = s_tg[ti];
        g->info = s_parse.info;
        g->have_info = 1;
        lw_caps_fill(&g->caps, &g->info);
    }
    lwc_queried(&s_core, ti, ok, now_ms());
    unlock();
    if (ok) {
        ESP_LOGI(TAG, "query: %s, PostScript %s level %u, %s, %u dpi, %s, %ld pages", s_parse.info.product,
                 s_parse.info.version, s_parse.info.level, s_parse.info.binary ? "binary" : "hex",
                 s_parse.info.dpi, lw_page_name(s_parse.info.page), (long)s_parse.pages);
    } else {
        ESP_LOGW(TAG, "query: no answer (%d)", s_ended);
    }
    ESP_LOGI(TAG, "laser task: %u bytes of stack to spare", (unsigned)uxTaskGetStackHighWaterMark(NULL));
    s_use = USE_NONE;
    s_query_at.pages = s_parse.pages;
    if (s_cfg.queried) s_cfg.queried(id, ok, ok ? &s_parse.info : NULL, ok ? &s_query_at : NULL);
}

// ------------------------------------------------------------- the relay
// W-1088: a Mac on one link prints to a printer on another. The Mac's node
// calls these on its link's task (at_relay_t); the laser task opens the
// client and acts on pap_relay_tick.

static void relay_lock(void *ctx)   { (void)ctx; xSemaphoreTake(s_relay_mx, portMAX_DELAY); }
static void relay_unlock(void *ctx) { (void)ctx; xSemaphoreGive(s_relay_mx); }

// The target a node's registration offers: its NBP name, of its kind. W-1186: two targets may
// have one name, one on each cable; a Mac on `link` is offered the other cable's (its own
// cable's speaks for itself there), so that one first. Under s_mu.
static int target_of_reg(int link, const lt_node_t *node, int reg)
{
    if (reg < 1 || reg >= LT_REG_MAX || !node->reg) return -1;
    // Whose the registration is, as the list offered it: its name there may not be the
    // printer's own (two of one name).
    int sock = at_link_cable_sock(link);
    int id = sock >= 0 ? localtalk_offer_id(sock, reg) : ethertalk_offer_id(link, reg);
    for (int k = 0; id > 0 && k < s_big->n_tg; k++)
        if (s_tg[k]->id == id) return k;
    const uint8_t *obj = node->reg[reg].obj, *type = node->reg[reg].type;
    uint8_t lw[NBP_NAME_MAX + 1], iw[NBP_NAME_MAX + 1];
    nbp_name(lw, "LaserWriter");
    nbp_name(iw, "ImageWriter");
    int kind = nbp_match(lw, type) ? LASER_KIND_LW : nbp_match(iw, type) ? LASER_KIND_IW : 0;
    int same = -1;
    for (int k = 0; kind && k < s_big->n_tg; k++) {
        if (s_tg[k]->kind != kind || s_tg[k]->name[0] != obj[0] ||
            memcmp(s_tg[k]->name + 1, obj + 1, obj[0]))
            continue;
        if (s_tg[k]->where != link) return k;
        if (same < 0) same = k;
    }
    return same;
}

static int r_open(int link, const lt_node_t *node, int reg, uint64_t now)
{
    if (!s_started) return 1;
    // Which printer it is for, should the relay be free. The relay alone knows whether it is,
    // and keeps that and the link as it takes the Mac: looked at here first, it could come free
    // in between, and the Mac go to the last one's printer.
    int id = -1;
    if (s_use == USE_NONE) {                        // else the relay, a job or a query has the client
        lock();
        int k = target_of_reg(link, node, reg);     // -1: not in the list; nor is it any use unheard
        if (k >= 0 && lwc_view(&s_core, k, now_ms()).idx >= 0) id = s_tg[k]->id;
        unlock();
    }
    int busy = pap_relay_mac_open(&s_big->relay, node, reg, link, id, now);
    if (id >= 0 && s_task) xTaskNotifyGive(s_task);
    return busy;
}

static void relay_put(void *ctx, const uint8_t *d, size_t n)
{
    (void)ctx;
    pap_relay_mac_data(&s_big->relay, d, n);
}

static void r_data(const uint8_t *d, size_t n)
{
    if (s_relay_iw && n) {
        iw_first(relay_put, NULL);
        iw_scan(&s_big->iw_scan, d, n);
    }
    relay_put(NULL, d, n);
}

static size_t r_room(void)
{
    size_t n = pap_relay_mac_room(&s_big->relay);
    if (!s_relay_iw || !s_iw_fresh) return n;
    return n > IW_LEAD_BYTES ? n - IW_LEAD_BYTES : 0;      // what may go ahead of its first
}

static void r_end(int normal)
{
    if (normal == LT_JOB_EOF) pap_relay_mac_eof(&s_big->relay);   // one job's end (W-1095)
    else pap_relay_mac_end(&s_big->relay, normal);
}
static size_t r_output(uint8_t *buf, size_t max, int *eof, int again)
{
    return pap_relay_mac_output(&s_big->relay, buf, max, eof, again);
}

// SendStatus on a registration: the printer's own words, as it last said them.
static size_t r_status(int link, const lt_node_t *node, int reg, uint8_t *pstr, size_t cap)
{
    if (!s_started) return 0;
    lock();
    int k = target_of_reg(link, node, reg);
    size_t n = k >= 0 && s_tg[k]->raw_status[0] ? 1 + (size_t)s_tg[k]->raw_status[0] : 0;
    if (n > cap) n = 0;
    if (n) memcpy(pstr, s_tg[k]->raw_status, n);
    unlock();
    return n;
}

static const at_relay_t RELAY = { r_open, r_data, r_room, r_end, r_output, r_status };

static void abort_mac(void *arg) { lt_node_pap_abort((lt_node_t *)arg, now_ms()); }

// pap_relay_tick's asks, on the laser task.
static void relay_act(uint64_t now)
{
    pap_relay_t *r = &s_big->relay;
    int act = pap_relay_tick(r, now);
    if (act & PR_RELAY_DO_OPEN) {
        lock();
        int k = ti_of(r->to);
        lwc_view_t v = lwc_view(&s_core, k, now);
        lt_route_t route = v.idx >= 0 ? s_core.heard[v.idx].route : (lt_route_t){ 0 };
        int link = v.idx >= 0 ? s_core.heard[v.idx].link : -1;
        unlock();
        xSemaphoreTake(s_client_mx, portMAX_DELAY);
        int ok = k >= 0 && link >= 0 && s_use == USE_NONE && s_cfg.relay && !s_cfg.relay(1);
        if (ok) {
            s_relay_locked = 1;
            s_use = USE_RELAY;
            ride(link);
            lock();
            s_status_id = s_open_id = r->to;
            k = ti_of(r->to);
            lwc_job(&s_core, k, 1);
            s_relay_iw = k >= 0 && s_tg[k]->kind == LASER_KIND_IW;
            if (s_relay_iw) iw_take(k);
            s_relay_end = -1;
            unlock();
            // As many jobs as the Mac sends on its connection (W-1095).
            if (call(OP_OPEN_MULTI, &route, QUERY_BUSY_MS)) pap_relay_prn_ended(r, PAPC_END_DEAD);
            else ESP_LOGI(TAG, "relay: a Mac's job on the %s for printer %d on the %s",
                          link_name(r->link), r->to, link_name(link));
        } else {
            pap_relay_prn_ended(r, PAPC_END_BUSY);  // the Mac hears busy and asks again
        }
        xSemaphoreGive(s_client_mx);
    }
    if (act & PR_RELAY_DO_CANCEL) {
        xSemaphoreTake(s_client_mx, portMAX_DELAY);
        if (s_use == USE_RELAY) call(OP_CANCEL, NULL, 0);
        xSemaphoreGive(s_client_mx);
    }
    if (act & PR_RELAY_DO_CLOSE) {
        xSemaphoreTake(s_client_mx, portMAX_DELAY);
        if (s_use == USE_RELAY) call(OP_CLOSE, NULL, 0);
        xSemaphoreGive(s_client_mx);
    }
    if (act & PR_RELAY_DO_FINISH) {
        xSemaphoreTake(s_client_mx, portMAX_DELAY);
        if (s_use == USE_RELAY) call(OP_FINISH, NULL, 0);
        xSemaphoreGive(s_client_mx);
    }
    if (act & PR_RELAY_DO_ABORT_MAC) {
        lt_node_t *node = (lt_node_t *)r->mac;
        int sock = at_link_cable_sock(r->link);
        if (sock >= 0) localtalk_locked(sock, abort_mac, node);
        else ethertalk_locked(abort_mac, node);
    }
    if (act & PR_RELAY_DO_DONE) {
        ESP_LOGI(TAG, "relay: done, %lu job%s, %lu bytes to the printer, %lu back to the Mac",
                 (unsigned long)r->jobs, r->jobs == 1 ? "" : "s", (unsigned long)r->to_printer,
                 (unsigned long)r->to_mac);
        lock();
        if (s_relay_iw) {
            // Whole: every byte the Mac sent went out in an answer and the printer has the last
            // of them, however the connection ended: its CloseConn finishes the job, and a Mac
            // that vanished or the test button cancels it, perhaps with nothing left to drop.
            // Where its stream stopped is read off the stream.
            int whole = (s_relay_end == PAPC_END_OK || s_relay_end == PAPC_END_CANCELED) &&
                        s_pc->sent_bytes == r->to_printer && papc_taken(s_pc);
            s_relay_iw = 0;
            iw_give(whole && iw_scan_between(&s_big->iw_scan), iw_scan_at_tof(&s_big->iw_scan));
        }
        lwc_job(&s_core, ti_of(r->to), 0);
        snprintf(s_last, sizeof s_last, "relayed, %lu job%s, %lu bytes", (unsigned long)r->jobs,
                 r->jobs == 1 ? "" : "s", (unsigned long)r->to_printer);
        unlock();
        // The next job may have the client. The next Mac may not until the relay's next tick
        // (PR_RELAY_OVER), so the counts here and r->to are still this one's.
        if (s_use == USE_RELAY) s_use = USE_NONE;
        if (s_relay_locked) {
            s_relay_locked = 0;
            s_relay_jobs = (int)r->jobs;
            s_relay_answered = (int)r->answered;
            s_relay_gone = r->gone;
            if (s_cfg.relay) s_cfg.relay(0);
        }
    }
}

// ------------------------------------------------------------- the task

// The cable always, for the lookups: W-1082 ran it while its card was open,
// and now every look runs on it (review I2); main.c starts it only where U7
// runs TashTalk. The tunnel and the radio where a target lives; otherwise
// they run as their ways in say.
static void links(void)
{
    int want[3] = { 1, 0, 0 };
    lock();
    for (int k = 0; k < s_big->n_tg; k++) {
        int w = s_tg[k]->where;
        want[0] |= at_link_cable_sock(w) >= 0;
        want[1] |= w == AT_LINK_TUNNEL;
        want[2] |= w == AT_LINK_RADIO;
    }
    unlock();
    if (!memcmp(want, s_links, sizeof want)) return;
    memcpy(s_links, want, sizeof want);
    if (s_cfg.links) s_cfg.links(want[0], want[1], want[2]);
}

// Each shared target's slot hears its whole state: a fault, a warning, busy
// (review I3). The laser task's.
static void push_states(uint64_t now)
{
    int ready = -1;
    for (int k = 0; k < LWC_TARGETS; k++) {
        lock();
        if (k >= s_big->n_tg) { unlock(); break; }
        tgt_t *g = s_tg[k];
        lwc_view_t v = lwc_view(&s_core, k, now);
        int slot = g->slot;
        // The panel's line: the first shared printer's, or (W-1090) while a job holds one, that
        // printer's, so a job's printer out of paper shows and another one offline does not.
        if (s_job_id >= 0 ? g->id == s_job_id : slot > 0 && ready < 0)
            ready = v.online && v.ipp_state != LWC_STOPPED;
        // W-1090: an ImageWriter's ribbon, from its card's words once settled: its slot offers
        // colour with the colour ribbon in, and a Mac's Supply Levels shows which.
        int ribbon = g->kind == LASER_KIND_IW ? lwc_iw_ribbon(&s_core, k) : -1;
        int push_ribbon = slot > 0 && g->kind == LASER_KIND_IW &&
                          (g->pushed_slot != slot || ribbon != g->pushed_ribbon);
        if (push_ribbon) g->pushed_ribbon = (int8_t)ribbon;
        int push = slot > 0 && (g->pushed_slot != slot || v.ipp_state != g->pushed_state ||
                                v.reason != g->pushed_reason || v.busy != g->pushed_busy ||
                                strcmp(v.message, g->pushed_msg));
        char msg[sizeof g->pushed_msg];
        if (push) {
            g->pushed_slot = (int8_t)slot;
            g->pushed_state = (int8_t)v.ipp_state;
            g->pushed_reason = v.reason;
            g->pushed_busy = (int8_t)v.busy;
            snprintf(g->pushed_msg, sizeof g->pushed_msg, "%s", v.message);
            memcpy(msg, g->pushed_msg, sizeof msg);
        }
        unlock();
        if (push_ribbon) {
            ipp_server_set_colour_for(slot, ribbon == 1);
            ipp_server_set_supply_for(slot, ribbon < 0 ? IPP_SUPPLY_NONE : ribbon
                                            ? IPP_SUPPLY_COLOUR_RIBBON : IPP_SUPPLY_BLACK_RIBBON);
        }
        if (push) ipp_server_set_state_for(slot, v.reason, msg, v.ipp_state == LWC_STOPPED, v.busy);
    }
    if (ready != s_ready) {
        s_ready = ready;
        if (s_cfg.changed) s_cfg.changed();
    }
}

// A look's lookups, one type at a time (the laser task's); cable_only, the
// cables' own look: on the cables alone, and the three once.
static void look_step(int *step, uint64_t *at, int cable_only, uint64_t now)
{
    static const char *const types[] = { "AirWriter", "LaserWriter", "ImageWriter" };
    if (!*step || now < *at) return;
    // AirWriters first: a printer another AirWriter relays answers from its node.
    localtalk_lookup(types[(*step - 1) % 3]);
    if (!cable_only) ethertalk_lookup(types[(*step - 1) % 3]);
    *at = now + (*step == 3 ? LOOK_AGAIN_MS : LOOK_STEP_MS);
    *step = *step < (cable_only ? 3 : 6) ? *step + 1 : 0;
}

static void laser_task(void *arg)
{
    (void)arg;
    int step = 0, cable_only = 0;
    uint64_t step_at = 0;
    if (s_cfg.first_look_ms) vTaskDelay(pdMS_TO_TICKS(s_cfg.first_look_ms));
    for (;;) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(100));
        uint64_t now = now_ms();

        if (s_open_req) {                          // a job's OpenConn (laser_job_begin)
            s_open_req = 0;
            xSemaphoreTake(s_client_mx, portMAX_DELAY);
            s_open_rc = call(OP_OPEN, &s_open_route, STALL_MS);
            xSemaphoreGive(s_client_mx);
            xSemaphoreGive(s_open_sem);
            ESP_LOGI(TAG, "laser task: %u bytes of stack to spare",
                     (unsigned)uxTaskGetStackHighWaterMark(NULL));
        }
        if (s_cancel_req) {
            s_cancel_req = 0;
            xSemaphoreTake(s_client_mx, portMAX_DELAY);
            call(OP_CANCEL, NULL, 0);
            xSemaphoreGive(s_client_mx);
        }
        if (s_use == USE_QUERY && s_ended >= 0) query_done();
        // W-1099: after a query in flight, which is short; a job or a relay is busy.
        if (s_sp_id >= 0 && s_use != USE_QUERY) start_page_start();

        lock();
        lwc_want_t w = lwc_tick(&s_core, now);
        lt_route_t status_r = { 0 }, query_r = { 0 };
        int status_link = -1, query_link = -1, query_id = -1, job_link = -1;
        if (w.status_ti != LWC_NONE) {
            int h = lwc_view(&s_core, w.status_ti, now).idx;
            if (h >= 0) {
                status_r = s_core.heard[h].route;
                status_link = s_core.heard[h].link;
                s_status_id = s_core.t[w.status_ti].id;
            }
        }
        if (w.query_ti != LWC_NONE) {
            int h = lwc_view(&s_core, w.query_ti, now).idx;
            if (h >= 0) {
                query_r = s_core.heard[h].route;
                query_link = s_core.heard[h].link;
                query_id = s_core.t[w.query_ti].id;
            }
        }
        if (s_job_id >= 0) {
            int h = lwc_view(&s_core, ti_of(s_job_id), now).idx;
            if (h >= 0) job_link = s_core.heard[h].link;
        }
        uint8_t tell_link = 0, tell_name[NBP_NAME_MAX + 1], tell_type[NBP_NAME_MAX + 1];
        int tell = w.tell != LWC_NONE, tell_twin = w.tell_twin;
        if (tell) {
            const lw_heard_t *h = &s_core.heard[w.tell];
            tell_link = h->link;
            memcpy(tell_name, h->name, sizeof tell_name);
            nbp_name(tell_type, h->kind == LWC_KIND_IW ? "ImageWriter" : "LaserWriter");
        }
        unlock();

        links();
        if (w.look || (w.look_cable && !step)) {   // a cable look never cuts a whole one short
            step = 1;
            step_at = now;
            cable_only = !w.look;
        }
        look_step(&step, &step_at, cable_only, now);
        if (tell) {
            ESP_LOGI(TAG, "found a %s on the %s",
                     tell_type[1] == 'I' ? "ImageWriter" : "LaserWriter", link_name(tell_link));
            if (s_cfg.found) s_cfg.found(tell_link, tell_name, tell_type, tell_twin);
        }
        if (status_link >= 0) {
            xSemaphoreTake(s_client_mx, portMAX_DELAY);
            // The client moves to ask another only while it has no connection.
            if (s_use == USE_NONE) ride(status_link);
            int sent = status_link == s_pc_link && !call(OP_STATUS, &status_r, 0);
            int counts = sent && s_use == USE_NONE;  // a query open may keep its printer quiet
            xSemaphoreGive(s_client_mx);
            if (!counts) {
                lock();
                lwc_not_asked(&s_core, w.status_ti);
                unlock();
            }
        }
        if (s_use == USE_NONE && job_link >= 0) {
            xSemaphoreTake(s_client_mx, portMAX_DELAY);
            if (s_use == USE_NONE) ride(job_link);
            xSemaphoreGive(s_client_mx);
        }
        if (query_link >= 0) query_start(query_id, query_link, &query_r);
        relay_act(now);
        push_states(now);
    }
}

esp_err_t laser_start(const laser_cfg_t *cfg)
{
    if (s_started) return ESP_OK;
    s_cfg = *cfg;
    s_mu = xSemaphoreCreateMutex();
    s_client_mx = xSemaphoreCreateMutex();
    s_ended_sem = xSemaphoreCreateBinary();
    s_open_sem = xSemaphoreCreateBinary();
    s_relay_mx = xSemaphoreCreateMutex();
    s_sp_mx = xSemaphoreCreateMutex();
    s_sp_sem = xSemaphoreCreateBinary();
    s_pc = heap_caps_calloc(1, sizeof *s_pc, MALLOC_CAP_SPIRAM);
    if (!s_pc) s_pc = calloc(1, sizeof *s_pc);
    s_big = heap_caps_calloc(1, sizeof *s_big, MALLOC_CAP_SPIRAM);
    if (!s_big) s_big = calloc(1, sizeof *s_big);
    uint8_t *spool = heap_caps_malloc(SPOOL + 1, MALLOC_CAP_SPIRAM);
    uint8_t *m2p = heap_caps_malloc(RELAY_BUF, MALLOC_CAP_SPIRAM);
    uint8_t *p2m = heap_caps_malloc(RELAY_BUF, MALLOC_CAP_SPIRAM);
    if (!s_mu || !s_client_mx || !s_ended_sem || !s_open_sem || !s_relay_mx || !s_sp_mx || !s_sp_sem ||
        !s_pc || !s_big || !spool || !m2p || !p2m)
        return ESP_ERR_NO_MEM;
    pap_relay_init(&s_big->relay, m2p, p2m, RELAY_BUF);
    s_big->relay.lock = relay_lock;
    s_big->relay.unlock = relay_unlock;
    s_spool = xStreamBufferCreateStatic(SPOOL, 1, spool, &s_spool_cb);

    papc_ops_t po = { .read = pc_read, .output = pc_output, .status = pc_status,
                      .opened = pc_opened, .ended = pc_ended, .log = pc_log,
                      .job_eof = pc_job_eof };
    papc_init(s_pc, &po, (uint32_t)esp_timer_get_time() | 1);

    lwc_init(&s_core, now_ms());
    localtalk_set_found(found);
    ethertalk_set_found(found);
    localtalk_set_name_check(name_check);
    ethertalk_set_name_check(name_check);
    at_relay_set(&RELAY);

    // 6 KB: the PAP send path (frames built on the stack, full printf in the
    // log) and mDNS state pushes run here (review I5).
    if (xTaskCreate(laser_task, "laser", 6144, NULL, 3, &s_task) != pdPASS) return ESP_ERR_NO_MEM;
    s_started = 1;
    return ESP_OK;
}

int laser_shared(void)
{
    if (!s_started) return 0;
    int any = 0;
    lock();
    for (int k = 0; k < s_big->n_tg; k++) any |= s_tg[k]->slot > 0;
    unlock();
    return any;
}

int laser_ready(void) { return s_started ? s_ready : -1; }

int laser_ready_for(int id)
{
    if (!s_started) return -1;
    lock();
    int ti = ti_of(id), r = -1;
    if (ti >= 0) {
        lwc_view_t v = lwc_view(&s_core, ti, now_ms());
        r = v.online && v.ipp_state != LWC_STOPPED;
    }
    unlock();
    return r;
}

int laser_job_active(void) { return s_use == USE_JOB; }

int laser_job_ps_error(void)
{
    lock();
    int e = s_use == USE_JOB && s_ps_error[0];
    unlock();
    return e;
}

int laser_state(int id, laser_state_t *out)
{
    memset(out, 0, sizeof *out);
    if (!s_started) return -1;
    lock();
    int ti = ti_of(id);
    if (ti >= 0) {
        lwc_view_t v = lwc_view(&s_core, ti, now_ms());
        out->online = (uint8_t)v.online;
        out->ready = v.online && v.ipp_state != LWC_STOPPED;
        out->stopped = v.online && v.ipp_state == LWC_STOPPED;
        out->busy = v.busy;
        out->printing = s_core.t[ti].printing;
    }
    unlock();
    return ti >= 0 ? 0 : -1;
}

// ------------------------------------------------------------- jobs

// The rip's PostScript into the spool, on the pipeline task. Blocks while the
// printer is not pulling (a paused LaserWriter holds the rip, as a paused
// ImageWriter does); gives up at the stall limit, or when the connection is
// gone or the job canceled.
static void spool_write(void *ctx, const uint8_t *b, size_t n)
{
    (void)ctx;
    uint32_t waited = 0;
    while (n && !s_job_failed) {
        if (s_job_abort || s_ended >= 0) {
            s_job_failed = 1;
            break;
        }
        int64_t t = esp_timer_get_time();
        size_t k = xStreamBufferSend(s_spool, b, n, pdMS_TO_TICKS(500));
        if (k < n) s_stats.rip_wait_ms += (uint32_t)((esp_timer_get_time() - t) / 1000);
        b += k;
        n -= k;
        if (k) waited = 0;
        else if ((waited += 500) >= STALL_MS) {
            ESP_LOGE(TAG, "the printer took nothing for %u s; giving up", (unsigned)(STALL_MS / 1000));
            s_job_failed = 1;
        }
    }
    if (s_job_failed) job_pipe_abort();
}

// W-1090: an ImageWriter's printer bytes, from the pipe's printer task or the test page, into
// the spool, as the PostScript stage's are.
static void iw_out(void *ctx, const uint8_t *b, size_t n)
{
    iw_first(spool_write, ctx);
    spool_write(ctx, b, n);
}

// A job's connection to target id: the PostScript header from the rip's
// writer, or nothing (raw: the caller writes the whole job with spool_write).
// An AirPrint job goes only to a shared printer; the test page (test) to
// any of the list's. W-1090: an ImageWriter's job is the ImageWriter's own
// rip, its bytes through iw_out (job_pipe_target_t.iw).
static int begin(int id, const char *name, job_pipe_target_t *t, int raw, int test)
{
    if (!s_started) return -1;
    // A query in flight is short: wait for it, as a second job would.
    for (int i = 0; i < 600 && s_use != USE_NONE; i++) vTaskDelay(pdMS_TO_TICKS(100));

    xSemaphoreTake(s_client_mx, portMAX_DELAY);
    lock();
    int ti = ti_of(id);
    tgt_t *g = ti >= 0 ? s_tg[ti] : NULL;
    lwc_view_t v = lwc_view(&s_core, ti, now_ms());
    lt_route_t r = v.idx >= 0 ? s_core.heard[v.idx].route : (lt_route_t){ 0 };
    int link = v.idx >= 0 ? s_core.heard[v.idx].link : -1;
    // An AirPrint job comes through a slot; the test page goes to any
    // printer of the list's, shared or not (review I3).
    int iw = g && g->kind == LASER_KIND_IW;
    int ok = g && (raw || test || g->slot > 0) && link >= 0 &&
             (iw || (g->kind == LASER_KIND_LW && g->have_info));
    ps_cfg_t pc = { .out = spool_write };
    ht_algo_t algo = HT_ATKINSON;
    int gain = 0, dark = 0;
    int ribbon = iw ? lwc_iw_ribbon(&s_core, ti) : -1;
    if (ok) {
        if (!iw) {
            lw_caps_fill(&s_big->job_caps, &g->info);
            pc.binary = g->info.binary;
            pc.paper_h_pt = lw_paper_h_pt(g->info.page);
        }
        if (ht_algo_from_name(g->dither, &algo)) algo = HT_ATKINSON;
        gain = g->gain;
        dark = g->dark;
        s_job_id = id;
        s_job_slot = g->slot;
        s_status_id = s_open_id = id;
    }
    s_ps_error[0] = '\0';
    unlock();
    pc.title = name;
    if (!ok || s_use != USE_NONE) {
        ESP_LOGW(TAG, "job for printer %d: %s", id,
                 !g ? "not in the list" : link < 0 ? "not found" : !ok ? "not shared" : "busy");
        if (ok) {
            lock();
            s_job_id = s_job_slot = -1;
            unlock();
        }
        xSemaphoreGive(s_client_mx);
        return -1;
    }

    ride(link);
    spool_reset();
    s_job_abort = s_job_failed = s_cancel_req = 0;
    s_ended = -1;
    s_sent = 0;
    s_line_n = 0;
    xSemaphoreTake(s_ended_sem, 0);
    char creator[48];
    snprintf(creator, sizeof creator, "AirWriter %s", s_cfg.version ? s_cfg.version : "");
    pc.creator = creator;
    s_ps = raw || iw ? NULL : ps_new(&pc);
    if (!raw && !iw && !s_ps) {
        lock();
        s_job_id = s_job_slot = -1;
        unlock();
        xSemaphoreGive(s_client_mx);
        return -1;
    }
    s_use = USE_JOB;
    memset(&s_stats, 0, sizeof s_stats);
    s_job_t0 = now_ms();
    heap_caps_monitor_local_minimum_free_size_start();
    if (s_ps) {
        ps_stage(s_ps, &s_stage);
        ps_job_begin(s_ps);                        // the header, into the empty spool
    }
    lock();
    ti = ti_of(id);
    lwc_job(&s_core, ti, 1);
    if (iw && ti >= 0) iw_take(ti);
    unlock();
    xSemaphoreGive(s_client_mx);
    // OpenConn on the laser task, which owns the client's sends.
    xSemaphoreTake(s_open_sem, 0);
    s_open_route = r;
    s_open_rc = -1;
    s_open_req = 1;
    xTaskNotifyGive(s_task);
    int rc = xSemaphoreTake(s_open_sem, pdMS_TO_TICKS(10000)) == pdTRUE ? s_open_rc : -1;
    if (rc) {
        ESP_LOGE(TAG, "job for printer %d: no connection", id);
        heap_caps_monitor_local_minimum_free_size_stop();
        ps_free(s_ps);
        s_ps = NULL;
        s_use = USE_NONE;
        lock();
        lwc_job(&s_core, ti_of(id), 0);
        s_job_id = s_job_slot = s_iw_id = -1;
        unlock();
        return -1;
    }
    ESP_LOGI(TAG, "job for printer %d, %s", id,
             raw ? "as it is" : iw ? "an ImageWriter's" : pc.binary ? "binary" : "hex");
    if (raw) return 0;
    if (iw) {
        *t = (job_pipe_target_t){ .iw = 1, .dither = algo, .gain = gain, .dark = dark,
                                  .colour = ribbon == 1, .prn = iw_out };
        return 0;
    }
    // Its own copy, made above: the list may give the targets again while the rip runs.
    *t = (job_pipe_target_t){ .caps = &s_big->job_caps.caps, .stage = &s_stage,
                              .dither = algo, .gain = gain };
    return 0;
}

int laser_job_begin(int id, const char *name, job_pipe_target_t *t)
{
    return begin(id, name, t, 0, 0);
}

// The test page stops drawing once the job has failed or been cancelled.
static int tp_stop(void *ctx)
{
    (void)ctx;
    return s_job_failed || s_job_abort || s_cancel_req;
}

int laser_test_page(int id, const tp_info_t *info, const char *icon)
{
    job_pipe_target_t tg;
    if (!info || begin(id, "AirWriter test page", &tg, 0, 1)) return 0;
    lw_info_t li;
    lock();
    int ti = ti_of(id);
    if (ti >= 0) li = s_tg[ti]->info;
    unlock();
    if (ti < 0) return laser_job_end(0);
    // W-1140: the page every printer prints, in this printer's screen and gain, through the
    // PostScript stage a phone's page goes through.
    tp_geom_t geom;
    lw_tp_geom(&li, icon, &geom);
    tp_info_t tpi = *info;
    tpi.geom = &geom;
    tpi.screen = tg.dither;
    tpi.gain = tg.gain;
    tpi.stop = tp_stop;
    tpi.stop_ctx = NULL;
    int rc = tp_page(&tpi, tg.stage);
    if (rc != TP_DONE) ESP_LOGW(TAG, "test page: %s", rc == TP_STOPPED ? "stopped" : "not drawn");
    return laser_job_end(rc == TP_DONE);
}

int laser_iw_test_page(int id, const tp_info_t *info, int top_margin)
{
    job_pipe_target_t tg;
    if (!info || !info->geom || begin(id, "AirWriter test page", &tg, 0, 1)) return 0;
    if (!tg.iw) return laser_job_end(0);
    // W-1090: the page every printer prints, through the strips a phone's page goes through,
    // as the port's ImageWriter prints it (main.c's test_page_task).
    iw_stage_t ist;
    iw_stage_init(&ist, iw_out, NULL, info->geom->colour, top_margin, tg.dark);
    rip_stage_t st;
    iw_stage(&ist, &st);
    tp_info_t tpi = *info;
    tpi.screen = tg.dither;
    tpi.gain = tg.gain;
    tpi.stop = tp_stop;
    tpi.stop_ctx = NULL;
    int rc = tp_page(&tpi, &st);
    iw_stage_free(&ist);
    if (rc != TP_DONE) ESP_LOGW(TAG, "test page: %s", rc == TP_STOPPED ? "stopped" : "not drawn");
    return laser_job_end(rc == TP_DONE);
}

int laser_iw_ribbon(int id)
{
    if (!s_started) return -1;
    lock();
    int r = lwc_iw_ribbon(&s_core, ti_of(id));
    unlock();
    return r;
}

int laser_job_end(int ok)
{
    if (s_use != USE_JOB) return 0;
    if (ok && !s_job_failed && !s_job_abort) {
        if (s_ps) ps_job_end(s_ps);                // a raw job wrote its own end
    } else {
        s_cancel_req = 1;                          // EOF now: the printer flushes the page
    }
    s_spool_eof = 1;
    if (s_task) xTaskNotifyGive(s_task);
    // The printer prints what is left, paper-out pauses included.
    if (xSemaphoreTake(s_ended_sem, pdMS_TO_TICKS(STALL_MS + 60000)) != pdTRUE) {
        ESP_LOGE(TAG, "the LaserWriter never finished; ending the connection");
        xSemaphoreTake(s_client_mx, portMAX_DELAY);
        call(OP_DOWN, NULL, 0);
        xSemaphoreGive(s_client_mx);
        xSemaphoreTake(s_ended_sem, pdMS_TO_TICKS(1000));
    }
    s_stats.ms = (uint32_t)(now_ms() - s_job_t0);
    s_stats.printer_wait_ms = s_pc->wait_ms;
    s_stats.reads = s_pc->n_reads;
    s_stats.resends = s_pc->n_resends;
    s_stats.ram_low = (uint32_t)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
    heap_caps_monitor_local_minimum_free_size_stop();
    lock();
    char err[sizeof s_ps_error];
    memcpy(err, s_ps_error, sizeof err);
    int printed = ok && !s_job_failed && s_ended == PAPC_END_OK && !err[0];
    snprintf(s_last, sizeof s_last, "%s, %lu bytes",
             printed ? "printed" : err[0] ? "PostScript error" : s_ended == PAPC_END_CANCELED
             ? "canceled" : "not printed", (unsigned long)s_sent);
    // Ours ends with its form feed, if the printer has the end of it: one whose cable was
    // pulled under our last answer counts as printed 30 s later, its EOF being no sure thing.
    int whole = printed && papc_taken(s_pc);
    if (s_iw_id >= 0) iw_give(whole, whole);
    lwc_job(&s_core, ti_of(s_job_id), 0);
    int slot = s_job_slot;
    s_job_id = s_job_slot = -1;
    unlock();
    if (err[0] && slot > 0) ipp_server_job_message_for(slot, err);
    ps_free(s_ps);
    s_ps = NULL;
    s_use = USE_NONE;
    ESP_LOGI(TAG, "job: %s", s_last);
    return printed;
}

void laser_job_cancel(void)
{
    if (s_use != USE_JOB) return;
    s_job_abort = 1;
    s_cancel_req = 1;
    if (s_task) xTaskNotifyGive(s_task);
}

int laser_relay_stop(void)
{
    if (!s_big || !pap_relay_stop(&s_big->relay)) return 0;
    if (s_task) xTaskNotifyGive(s_task);        // the laser task's tick acts on it now
    return 1;
}

// ------------------------------------------------------------- the web page

static size_t esc(char *out, size_t cap, const char *s)
{
    size_t k = 0;
    for (; *s && k + 7 < cap; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') { out[k++] = '\\'; out[k++] = (char)c; }
        else if (c < 0x20) k += (size_t)snprintf(out + k, cap - k, "\\u%04x", c);
        else out[k++] = (char)c;
    }
    out[k] = '\0';
    return k;
}

static const char *state_name(const lwc_view_t *v)
{
    return !v->online ? "offline" : v->ipp_state == LWC_STOPPED ? "stopped"
         : v->ipp_state == LWC_PROCESSING ? "printing" : "idle";
}

void laser_json(char *buf, size_t cap)
{
    if (!s_started) {
        snprintf(buf, cap, "{\"heard\":[],\"targets\":[]}");
        return;
    }
    uint64_t now = now_ms();
    lock();
    size_t k = (size_t)snprintf(buf, cap, "{\"heard\":[");
    int first = 1;
    for (int i = 0; i < LW_HEARD_MAX && k < cap; i++) {
        const lw_heard_t *h = &s_core.heard[i];
        if (!h->used) continue;
        char name[3 * NBP_NAME_MAX + 1], e_name[200];
        nbp_utf8(name, sizeof name, h->name);
        esc(e_name, sizeof e_name, name);
        k += (size_t)snprintf(buf + k, cap - k,
            "%s{\"name\":\"%s\",\"kind\":\"%s\",\"link\":\"%s\",\"ago_s\":%lu,\"airwriter\":%s}",
            first ? "" : ",", e_name, h->kind == LWC_KIND_IW ? "imagewriter" : "laserwriter",
            link_name(h->link), (unsigned long)((now - h->heard) / 1000), h->aw ? "true" : "false");
        first = 0;
    }
    if (k < cap) k += (size_t)snprintf(buf + k, cap - k, "],\"targets\":[");
    for (int i = 0; i < s_big->n_tg && k < cap; i++) {
        const tgt_t *g = s_tg[i];
        lwc_view_t v = lwc_view(&s_core, i, now);
        char e_name[200], e_msg[300], e_product[200];
        esc(e_name, sizeof e_name, g->name_utf8);
        esc(e_msg, sizeof e_msg, v.message);
        esc(e_product, sizeof e_product, g->have_info ? g->info.product : "");
        // W-1090: an ImageWriter's last status word as its card sent it (lt_node.h LT_IW_*),
        // for the bench; -1 before it has answered.
        char e_word[24] = "";
        if (g->kind == LASER_KIND_IW)
            snprintf(e_word, sizeof e_word, ",\"word\":%ld", (long)lwc_iw_word(&s_core, i));
        k += (size_t)snprintf(buf + k, cap - k,
            "%s{\"id\":%u,\"name\":\"%s\",\"slot\":%d,\"link\":\"%s\",\"state\":\"%s\","
            "\"reason\":\"%s\",\"message\":\"%s\",\"product\":\"%s\",\"queried\":%s%s}",
            i ? "," : "", g->id, e_name, g->slot,
            link_name(v.idx >= 0 ? s_core.heard[v.idx].link : g->where), state_name(&v),
            v.reason, e_msg, e_product, s_core.t[i].queried ? "true" : "false", e_word);
    }
    if (k < cap) {                               // W-1098: printers checking their names
        char name[3 * NBP_NAME_MAX + 1], e_name[200];
        nbp_utf8(name, sizeof name, s_core.checks.last);
        esc(e_name, sizeof e_name, name);
        uint64_t at = s_core.check_look_at;
        k += (size_t)snprintf(buf + k, cap - k,
            "],\"looks\":%lu,\"cable_looks\":%lu,\"checks\":{\"n\":%lu,\"looks\":%lu,"
            "\"dropped\":%lu,\"last\":\"%s\",\"link\":\"%s\",\"look_in_ms\":%ld",
            (unsigned long)s_core.looks, (unsigned long)s_core.cable_looks,
            (unsigned long)s_core.checks.n,
            (unsigned long)s_core.checks.looks, (unsigned long)s_core.checks.dropped, e_name,
            link_name(s_core.checks.link), at ? (long)(at > now ? at - now : 0) : -1L);
    }
    if (k < cap) {
        char e_last[100];
        esc(e_last, sizeof e_last, s_last);
        k += (size_t)snprintf(buf + k, cap - k,
            "},\"job\":{\"active\":%s,\"sent\":%lu,\"last\":\"%s\",\"ms\":%lu,"
            "\"rip_wait_ms\":%lu,\"printer_wait_ms\":%lu,\"reads\":%lu,\"resends\":%lu,"
            "\"ram_low\":%lu}}",
            s_use == USE_JOB ? "true" : "false", (unsigned long)s_sent, e_last,
            (unsigned long)s_stats.ms, (unsigned long)s_stats.rip_wait_ms,
            (unsigned long)s_stats.printer_wait_ms, (unsigned long)s_stats.reads,
            (unsigned long)s_stats.resends, (unsigned long)s_stats.ram_low);
    }
    unlock();
    if (k >= cap && cap > 2) snprintf(buf, cap, "{\"heard\":[],\"targets\":[],\"full\":true}");
}

void laser_status_json(char *buf, size_t cap)
{
    if (!s_started) {
        snprintf(buf, cap, "{\"targets\":0,\"online\":0,\"job\":false}");
        return;
    }
    uint64_t now = now_ms();
    lock();
    int online = 0;
    for (int i = 0; i < s_big->n_tg; i++) online += lwc_view(&s_core, i, now).online;
    snprintf(buf, cap, "{\"targets\":%d,\"online\":%d,\"job\":%s}", s_big->n_tg, online,
             s_use == USE_JOB ? "true" : "false");
    unlock();
}

// ------------------------------------------------------------- W-1082's NVS

int laser_saved(laser_saved_t *out)
{
    memset(out, 0, sizeof *out);
    out->link = -1;
    snprintf(out->dither, sizeof out->dither, "atkinson");
    nvs_handle_t h;
    if (nvs_open("laser", NVS_READONLY, &h) != ESP_OK) return -1;
    uint8_t v = 0, share = 0;
    nvs_get_u8(h, "share", &share);
    size_t n = sizeof out->name;
    if (nvs_get_blob(h, "name", out->name, &n) != ESP_OK || !n || out->name[0] + 1u != n) share = 0;
    if (nvs_get_u8(h, "link", &v) == ESP_OK) out->link = v == 0xFF ? -1 : v;
    struct { uint8_t ver; lw_info_t info; } b;
    n = sizeof b;
    if (nvs_get_blob(h, "info", &b, &n) == ESP_OK && n == sizeof b && b.ver == INFO_VER) {
        out->info = b.info;
        out->have_info = 1;
    }
    n = sizeof out->dither;
    nvs_get_str(h, "dither", out->dither, &n);
    if (nvs_get_u8(h, "gain", &v) == ESP_OK) out->gain = v;
    nvs_close(h);
    return share ? 0 : -1;
}

void laser_relay_job(int *link, int *id)
{
    *link = s_big->relay.link;
    *id = s_big->relay.to;
}

int laser_relay_last(int *id, int *answered, int *gone)
{
    if (id) *id = s_big->relay.to;
    if (answered) *answered = s_relay_answered;
    if (gone) *gone = s_relay_gone;
    return s_relay_jobs;
}
