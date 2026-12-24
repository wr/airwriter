// SPDX-License-Identifier: GPL-3.0-or-later
//
// The board's AppleTalk printers (laser.c) on the host: the real file with its own task, against
// stand-ins for FreeRTOS and ESP-IDF (test/shim_rtos, test/shim), over two LocalTalk cables the
// test plays with the real nodes, PAP client and relay:
//
//   port 2: the board, two ImageWriters with the LocalTalk Option Card ("Able" and "Baker"), a
//           LaserWriter ("Office") and a Mac
//   port 1: the board, which offers Able there, and a Mac that prints to it
//
// What it holds is an ImageWriter's stream after one that was cut short. The card keeps no jobs
// apart: a strip cut partway leaves the printer counting the rest of its dots, and it takes the
// next connection's bytes for them, then prints what follows as text. So a card here is one
// printer across its connections, and:
//   - however a job is cut (the test button, a phone's cancel, a dropped upload, an aborted rip,
//     a printer gone silent, a cancel the printer never asks past), that printer's next one is a
//     resync, a form feed and then the page, and prints no text;
//   - a job after a whole one is the page alone, and a LaserWriter's never changes;
//   - so is the next one after a page whose end never got there, its cable pulled under the last
//     answer, though the job counts as printed; and a page the printer has whole leaves nothing
//     owed, its EOF heard or not;
//   - what is owed is each printer's own, and is kept through a job that sent nothing, through
//     the printer list being given again, and until a resync has gone whole;
//   - a printer switched off and on owes no form feed, and still gets the resync; a Mac asking
//     after its name is not that;
//   - a Mac's job relayed to it is led the same way, and leaves the same behind it;
//   - a Mac that closes with no EOF, as Apple's ImageWriter driver does, gets every byte it handed
//     over to the printer, and one that vanishes mid-job ends the job there.
// It all runs twice, the second time with tasks changing places at every give.
#include "test_util.h"
#include "laser.h"
#include "localtalk.h"
#include "ethertalk.h"
#include "lt_node.h"
#include "lt_proto.h"
#include "pap_client.h"
#include "iw_stage.h"
#include "imagewriter.h"
#include "tp_iw.h"
#include "rtos.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <stdlib.h>

enum { BOARD1, MAC1, BOARD2, ABLE, BAKER, OFFICE, MAC2, NODES };
enum { ID_ABLE = 1, ID_BAKER, ID_OFFICE };
static const uint8_t HINT[NODES]    = { 140, 131, 140, 160, 170, 180, 132 };
static const int     SOCK_OF[NODES] = { 0, 0, 1, 1, 1, 1, 1 };      // ports.h: 0 port 1, 1 port 2

static lt_node_t         node[NODES];
static lt_reg_t          regs[NODES][LT_REG_MAX];
static int               off[NODES], said[NODES];    // switched off; has checked its name since on
static SemaphoreHandle_t link_mx[2];

// ------------------------------------------------------------- the printers

#define GOT (1024 * 1024)
typedef struct {
    uint8_t   got[GOT];             // the bytes since the job looked at began
    size_t    n;
    size_t    hold_at;              // asks for nothing more once the job has brought this much (0: never)
    iw_scan_t paper;                // an ImageWriter, reading every job's as one stream
    int       text;                 // characters it printed as text
    int       line;                 // those of its current line, which CTRL-X erases
    int       opens;
} prn_t;
static prn_t prn[NODES];            // ABLE, BAKER and OFFICE

static void paper_new(prn_t *p) { iw_scan_init(&p->paper); }

static void p_data(void *ctx, const uint8_t *d, size_t n)
{
    prn_t *p = &prn[(int)(intptr_t)ctx];
    for (size_t k = 0; k < n; k++) {
        if (iw_scan_between(&p->paper)) {
            if ((d[k] & 0x7F) >= 0x20) { p->text++; p->line++; }
            if (d[k] == 0x18) p->text -= p->line;
            if (d[k] == 0x18 || d[k] == '\r' || d[k] == '\n' || d[k] == 0x0C) p->line = 0;
        }
        iw_scan(&p->paper, d + k, 1);
        if (p->n < GOT) p->got[p->n++] = d[k];
    }
}
static size_t p_room(void *ctx)
{
    prn_t *p = &prn[(int)(intptr_t)ctx];
    return p->hold_at && p->n >= p->hold_at ? 0 : (size_t)-1;
}
static int p_begin(void *ctx) { prn[(int)(intptr_t)ctx].opens++; return 0; }

// The LaserWriter: one registration, a status line, and its EOF after each job's.
static int lw_eof;
static int    lw_open(void *ctx, int reg, uint64_t now) { (void)reg; (void)now; lw_eof = 0; return p_begin(ctx); }
static void   lw_end(void *ctx, int normal) { (void)ctx; if (normal == LT_JOB_EOF) lw_eof = 1; }
static size_t lw_status(void *ctx, int reg, uint8_t *s, size_t cap)
{
    (void)ctx; (void)reg; (void)cap;
    nbp_name(s, "status: idle");
    return 1 + (size_t)s[0];
}
static size_t lw_output(void *ctx, int reg, uint8_t *b, size_t max, int *eof, int again)
{
    (void)ctx; (void)reg; (void)b; (void)max;
    *eof = again || lw_eof;
    lw_eof = 0;
    return 0;
}

// ------------------------------------------------------------- the cables

#define QMAX 256
static uint8_t q[2][QMAX][LLAP_MAX];
static size_t  q_len[2][QMAX];
static int     q_from[2][QMAX], q_n[2];
static int     lose_end;                // Able's cable comes out as the board's last answer goes
static int     no_eof;                  // Able never answers the board's reads, so never says EOF
static int     eof_again;               // 1: Able says EOF, then (2) again at the read after it
static int     its_reads(const uint8_t *f, int to)      // a Data answer, in a short datagram
{
    return f[2] == 1 && f[0] == HINT[to] && f[7] == DDP_ATP && (f[8] & ATP_FN_MASK) == ATP_TRESP &&
           f[13] == PAP_DATA;
}

static void w_send(void *ctx, const uint8_t *f, size_t n)
{
    int who = (int)(intptr_t)ctx, w = SOCK_OF[who];
    if (off[who]) return;
    if (lose_end && who == BOARD2 && its_reads(f, ABLE) && f[14]) {
        lose_end = 0;
        off[ABLE] = 1;
        return;
    }
    if (no_eof && who == ABLE && its_reads(f, BOARD2)) return;
    if (eof_again == 1 && who == ABLE && its_reads(f, BOARD2) && f[14]) eof_again = 2;
    else if (eof_again == 2 && who == BOARD2 && f[2] == 1 && f[0] == HINT[ABLE] && f[7] == DDP_ATP &&
             (f[8] & ATP_FN_MASK) == ATP_TREQ && f[13] == PAP_SEND_DATA) {
        eof_again = 0;
        lt_route_t to = { { 0, HINT[BOARD2], f[6] }, HINT[BOARD2], 0 };
        uint8_t user[4] = { f[12], PAP_DATA, 1, 0 };
        lt_node_send_atp(&node[ABLE], &to, f[5], ATP_TRESP | ATP_EOM, 0, (uint16_t)(f[10] << 8 | f[11]),
                         user, NULL, 0);
    }
    CHECK(q_n[w] < QMAX);
    uint8_t *o = q[w][q_n[w]];
    memcpy(o, f, n);
    // A real Option Card asks for one packet at a time, where lt_node asks for eight: the
    // bitmap of its SendData, in a short datagram.
    if ((who == ABLE || who == BAKER) && f[2] == 1 && f[7] == DDP_ATP && (f[8] & ATP_FN_MASK) == ATP_TREQ &&
        f[13] == PAP_SEND_DATA)
        o[9] = 0x01;
    q_len[w][q_n[w]] = n;
    q_from[w][q_n[w]++] = who;
}
static void w_claim(void *ctx, uint8_t n) { (void)ctx; (void)n; }
static void w_log(void *ctx, const char *line)
{
    if (getenv("VERBOSE")) fprintf(stderr, "%8llu %d %s\n", (unsigned long long)rt_ms(), (int)(intptr_t)ctx, line);
}

// What an ImageWriter asks as it is switched on, from its own address; and a Mac about to
// print to it, from the Mac's.
static void ask_name(int who, const char *name)
{
    nbp_tuple_t t = { .addr = { 0, node[who].node, 2 } };
    nbp_name(t.obj, name);
    nbp_name(t.type, "ImageWriter");
    nbp_name(t.zone, "*");
    uint8_t d[128];
    size_t n = nbp_build(d, sizeof d, NBP_LKUP, 7, &t);
    lt_route_t all = { { 0, 0xFF, 2 }, 0xFF, 0 };
    lt_node_send_ddp(&node[who], &all, 2, DDP_NBP, d, n);
}

// A cable's task: the timers, then what was sent since the last time round. So an answer takes
// a round each way, and a card takes a packet every 20 ms, about what LocalTalk gives it.
static void link_task(void *arg)
{
    int w = (int)(intptr_t)arg;
    static uint8_t f[2][LLAP_MAX];
    for (;;) {
        xSemaphoreTake(link_mx[w], portMAX_DELAY);
        uint64_t now = rt_ms();
        for (int i = 0; i < NODES; i++) {
            if (SOCK_OF[i] != w || off[i]) continue;
            lt_node_tick(&node[i], now);
            if ((i == ABLE || i == BAKER) && !said[i] && node[i].phase == LT_ONLINE) {
                said[i] = 1;
                ask_name(i, i == ABLE ? "Able" : "Baker");
            }
        }
        for (int k = q_n[w]; k > 0; k--) {
            size_t n = q_len[w][0];
            int from = q_from[w][0];
            memcpy(f[w], q[w][0], n);
            q_n[w]--;
            memmove(q[w][0], q[w][1], (size_t)q_n[w] * LLAP_MAX);
            memmove(&q_len[w][0], &q_len[w][1], (size_t)q_n[w] * sizeof q_len[w][0]);
            memmove(&q_from[w][0], &q_from[w][1], (size_t)q_n[w] * sizeof q_from[w][0]);
            for (int i = 0; i < NODES; i++)
                if (i != from && SOCK_OF[i] == w && !off[i]) lt_node_rx(&node[i], f[w], n, now);
        }
        xSemaphoreGive(link_mx[w]);
        vTaskDelay(1);
    }
}

// ---- localtalk.h, as laser.c calls it

static void (*g_found)(int, const nbp_tuple_t *, const lt_route_t *);
static void (*g_check)(int, const nbp_tuple_t *);
static const at_relay_t *g_relay;

static int link_of(void *ctx) { return at_link_of_sock(SOCK_OF[(int)(intptr_t)ctx]); }
static void b_found(void *ctx, const nbp_tuple_t *t, const lt_route_t *r) { if (g_found) g_found(link_of(ctx), t, r); }
static void b_check(void *ctx, const nbp_tuple_t *t) { if (g_check) g_check(link_of(ctx), t); }
static int  b_open(void *ctx, int reg, uint64_t now) { return g_relay->open(link_of(ctx), &node[(int)(intptr_t)ctx], reg, now); }
static void   b_data(void *ctx, const uint8_t *d, size_t n) { (void)ctx; g_relay->data(d, n); }
static size_t b_room(void *ctx) { (void)ctx; return g_relay->room(); }
static void   b_end(void *ctx, int normal) { (void)ctx; g_relay->end(normal); }
static size_t b_status(void *ctx, int reg, uint8_t *p, size_t cap)
{
    return g_relay->status(link_of(ctx), &node[(int)(intptr_t)ctx], reg, p, cap);
}
static size_t b_output(void *ctx, int reg, uint8_t *b, size_t max, int *eof, int again)
{
    (void)ctx; (void)reg;
    return g_relay->output(b, max, eof, again);
}

void at_relay_set(const at_relay_t *r) { g_relay = r; }
void localtalk_set_found(void (*f)(int, const nbp_tuple_t *, const lt_route_t *)) { g_found = f; }
void localtalk_set_name_check(void (*f)(int, const nbp_tuple_t *)) { g_check = f; }
int  localtalk_offer_id(int sock, int reg) { return sock == 0 && reg == 1 ? ID_ABLE : 0; }
int  localtalk_locked(int sock, void (*fn)(void *), void *arg)
{
    xSemaphoreTake(link_mx[sock], portMAX_DELAY);
    fn(arg);
    xSemaphoreGive(link_mx[sock]);
    return 0;
}
void localtalk_lookup(const char *type)
{
    for (int s = 0; s < 2; s++) {
        xSemaphoreTake(link_mx[s], portMAX_DELAY);
        lt_node_lookup(&node[s ? BOARD2 : BOARD1], type, rt_ms());
        xSemaphoreGive(link_mx[s]);
    }
}
void localtalk_attach(int sock, pap_client_t *c)
{
    xSemaphoreTake(link_mx[sock], portMAX_DELAY);
    lt_node_attach(&node[sock ? BOARD2 : BOARD1], c);
    xSemaphoreGive(link_mx[sock]);
}

// ---- and the rest: no EtherTalk, and nobody listening

void ethertalk_set_found(void (*f)(int, const nbp_tuple_t *, const lt_route_t *)) { (void)f; }
void ethertalk_set_name_check(void (*f)(int, const nbp_tuple_t *)) { (void)f; }
int  ethertalk_offer_id(int link, int reg) { (void)link; (void)reg; return 0; }
int  ethertalk_locked(void (*fn)(void *), void *arg) { (void)fn; (void)arg; return -1; }
void ethertalk_lookup(const char *type) { (void)type; }
void ethertalk_attach(int link, pap_client_t *c) { (void)link; (void)c; }
void ipp_server_set_colour_for(int idx, int on) { (void)idx; (void)on; }
void ipp_server_set_supply_for(int idx, ipp_supply_t s) { (void)idx; (void)s; }
void ipp_server_set_state_for(int idx, const char *r, const char *m, int stopped, int busy)
{
    (void)idx; (void)r; (void)m; (void)stopped; (void)busy;
}
void ipp_server_job_message_for(int idx, const char *m) { (void)idx; (void)m; }
static volatile int pipe_aborts;
void job_pipe_abort(void) { pipe_aborts++; }

// ------------------------------------------------------------- the page

static uint8_t page[GOT];           // the test page as the strips make it, with no printer
static size_t  page_n;
static void page_put(void *ctx, const uint8_t *d, size_t n) { (void)ctx; memcpy(page + page_n, d, n); page_n += n; }
static tp_geom_t geom;
static tp_info_t info = { .printer = "ImageWriter II", .board = "v0.9.0 at 10.0.0.1",
                          .settings = "http://airwriter.local", .screen = HT_ATKINSON, .geom = &geom };

static void make_page(void)
{
    CHECK_EQ_INT(tp_iw_geom("ImageWriter II", "imagewriter-ii", IW_RIBBON_COLOUR, &geom), 0);
    iw_stage_t s;
    rip_stage_t st;
    iw_stage_init(&s, page_put, NULL, 1, -144, 1);       // the color ribbon, and Dark
    iw_stage(&s, &st);
    CHECK_EQ_INT(tp_page(&info, &st), TP_DONE);
    iw_stage_free(&s);
    CHECK(page_n > 40 * 1024);      // more than the spool and the client hold: a cut finds it unfinished
}

// ------------------------------------------------------------- the jobs

// On a task of their own, as the board's are: the test button's page (TP), a phone's, whose
// bytes the pipe's printer task writes (PHONE), and a LaserWriter's test page (LW).
enum { TP, PHONE, LW };
static struct {
    int           kind, id;
    size_t        rip_fails_at;     // PHONE: the rip gives up after this much (0: never)
    volatile int  stop;             // PHONE: the pipe was told to stop
    volatile int  running, printed;
} J;
static TaskHandle_t job_task;

static void jobs(void *arg)
{
    (void)arg;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        if (J.kind == TP) J.printed = laser_iw_test_page(J.id, &info, -144);
        else if (J.kind == LW) J.printed = laser_test_page(J.id, &info, "laserwriter");
        else {
            job_pipe_target_t t;
            memset(&t, 0, sizeof t);
            int ok = !laser_job_begin(J.id, "a page", &t);
            size_t end = J.rip_fails_at ? J.rip_fails_at : page_n;
            pipe_aborts = 0;
            for (size_t k = 0; ok && k < end && !J.stop && !pipe_aborts; ) {
                size_t n = end - k < 700 ? end - k : 700;
                t.prn(t.prn_ctx, page + k, n);
                k += n;
            }
            J.printed = ok ? laser_job_end(end == page_n && !J.stop && !pipe_aborts) : 0;
        }
        J.running = 0;
    }
}

static void wait_ms(uint32_t ms) { vTaskDelay(pdMS_TO_TICKS(ms)); }

static int at_of(int id) { return id == ID_ABLE ? ABLE : id == ID_BAKER ? BAKER : OFFICE; }

static void start(int kind, int id)
{
    prn[at_of(id)].n = 0;
    J.kind = kind;
    J.id = id;
    J.stop = 0;
    J.printed = -1;
    J.running = 1;
    xTaskNotifyGive(job_task);
}

static void finish(void)
{
    for (int k = 0; J.running && k < 100000; k++) wait_ms(10);
    CHECK_EQ_INT(J.running, 0);
    J.rip_fails_at = 0;
}

static int came(int id, size_t n)
{
    prn_t *p = &prn[at_of(id)];
    for (int k = 0; p->n < n && k < 2000; k++) wait_ms(10);
    return p->n >= n;
}

// The whole job: what goes ahead of the page, then the page, and nothing printed as text.
enum { NOTHING = 0, RESYNC = IW_LEAD_RESYNC, FEED = IW_LEAD_FF, BOTH = IW_LEAD_RESYNC | IW_LEAD_FF };
static uint8_t want[IW_LEAD_BYTES];
static size_t  want_n;
static void want_put(void *ctx, const uint8_t *d, size_t n) { (void)ctx; memcpy(want + want_n, d, n); want_n += n; }

static void check_stream(int id, int lead, int line)
{
    prn_t *p = &prn[at_of(id)];
    const uint8_t *b = p->got;
    size_t n = p->n;
    want_n = 0;
    if (lead & RESYNC) {                          // 1280 NULs, a period and CTRL-X, spelled out
        memset(want, 0, 1280);
        want[1280] = '.';
        want[1281] = 0x18;
        want_n = 1282;
    }
    if (lead & FEED) want_put(NULL, (const uint8_t *)"\x0C", 1);
    int ok = n == want_n + page_n && !memcmp(b, want, want_n) && !memcmp(b + want_n, page, page_n);
    if (!ok) fprintf(stderr, "line %d: %zu bytes, not %zu and the page's %zu\n", line, n, want_n, page_n);
    CHECK(ok);
    if (p->text) fprintf(stderr, "line %d: %d characters printed as text\n", line, p->text);
    CHECK_EQ_INT(p->text, 0);
    p->text = 0;
    CHECK(iw_scan_between(&p->paper));
}

static void whole(int kind, int id, int lead, int line)
{
    start(kind, id);
    finish();
    CHECK_EQ_INT(J.printed, 1);
    check_stream(id, lead, line);
}
#define WHOLE(kind, id, lead) whole(kind, id, lead, __LINE__)

// A job stopped once the printer has `n` of it, by cancel (the test button, or a phone) or by
// the rip.
enum { BUTTON, CANCEL, DROPPED, RIP };
static void cut(int how, int id, size_t n)
{
    prn_t *p = &prn[at_of(id)];
    if (how == RIP) J.rip_fails_at = n;
    start(how == BUTTON ? TP : PHONE, id);
    if (how != RIP) {
        CHECK(came(id, n));
        if (how != BUTTON) J.stop = 1;
        if (how != DROPPED) laser_job_cancel();
    }
    finish();
    CHECK_EQ_INT(J.printed, 0);
    CHECK(p->n > 0 && p->n < page_n);
}

// It stopped inside a strip, or the case it is in tests nothing.
#define MID_STRIP(i) CHECK(!iw_scan_between(&prn[i].paper))

// ------------------------------------------------------------- the printer list

static laser_target_t tgt[3];
static void list(int able_slot, int with_able)
{
    memset(tgt, 0, sizeof tgt);
    static const char *const names[3] = { "Able", "Baker", "Office" };
    for (int k = 0; k < 3; k++) {
        tgt[k] = (laser_target_t){ .id = (uint8_t)(k + 1), .kind = k == 2 ? LASER_KIND_LW : LASER_KIND_IW,
                                   .where = AT_LINK_CABLE, .slot = (int8_t)(k + 1), .dither = "atkinson",
                                   .dark = k != 2 };
        nbp_name(tgt[k].name, names[k]);
        tgt[k].have_info = k == 2;
        lw_info_default(&tgt[k].info);
        tgt[k].info.complete = 1;
    }
    tgt[0].slot = (int8_t)able_slot;
    laser_set_targets(with_able ? tgt : tgt + 1, with_able ? 3 : 2);
}

static void heard(int id, int on)
{
    laser_state_t s;
    for (int k = 0; k < 20000; k++) {
        if (!laser_state(id, &s) && s.online == on) return;
        wait_ms(10);
    }
    CHECK(0);
}

static void init_node(int i);
static void switch_off(int i)
{
    xSemaphoreTake(link_mx[SOCK_OF[i]], portMAX_DELAY);
    off[i] = 1;
    xSemaphoreGive(link_mx[SOCK_OF[i]]);
}
static void switch_on(int i)            // it has forgotten the strip, and its paper is at its top
{
    xSemaphoreTake(link_mx[SOCK_OF[i]], portMAX_DELAY);
    init_node(i);
    paper_new(&prn[i]);
    off[i] = said[i] = 0;
    xSemaphoreGive(link_mx[SOCK_OF[i]]);
    wait_ms(3000);
}
static void pull_cable(int i, int out)
{
    xSemaphoreTake(link_mx[SOCK_OF[i]], portMAX_DELAY);
    off[i] = out;
    xSemaphoreGive(link_mx[SOCK_OF[i]]);
}

// ------------------------------------------------------------- port 1's Mac

static pap_client_t *mc;
static size_t m_len, m_pos;             // what it sends of the page, and how far it is
static const uint8_t *m_src = page;
static int    m_eof, m_ended;           // it ends with EOF; how its connection ended, -1 not yet
static size_t m_read(void *ctx, uint8_t *b, size_t max, int *eof)
{
    (void)ctx;
    size_t n = m_len - m_pos < max ? m_len - m_pos : max;
    memcpy(b, m_src + m_pos, n);
    m_pos += n;
    *eof = m_eof && m_pos == m_len;
    return n;
}
static void m_end(void *ctx, papc_end_t how) { (void)ctx; m_ended = (int)how; }

static void mac_open(size_t len, int eof)
{
    prn[ABLE].n = 0;
    m_len = len;
    m_pos = 0;
    m_eof = eof;
    m_ended = -1;
    lt_route_t to = { { 0, node[BOARD1].node, LT_SOCK_REG(1) }, node[BOARD1].node, 0 };
    xSemaphoreTake(link_mx[0], portMAX_DELAY);
    CHECK_EQ_INT(papc_open(mc, &to, 60000, rt_ms()), 0);
    xSemaphoreGive(link_mx[0]);
}
static void mac_close(void)             // CloseConn, which is how the ImageWriter driver ends a job
{
    xSemaphoreTake(link_mx[0], portMAX_DELAY);
    papc_close(mc, rt_ms());
    xSemaphoreGive(link_mx[0]);
}
static void mac_done(void)
{
    for (int k = 0; m_ended < 0 && k < 30000; k++) wait_ms(10);
    CHECK(m_ended >= 0);
    wait_ms(15000);                     // the printer's side ends on its own time
}

// ------------------------------------------------------------- the cases

static const struct { int how; size_t n; const char *what; } CUTS[] = {
    { BUTTON,  1024, "the test button" },   // where board 1's was cut, 2026-12-15
    { BUTTON,  9000, "the test button, further on" },
    { CANCEL,  3000, "a phone's cancel" },
    { DROPPED, 5000, "a dropped upload" },
    { RIP,    20000, "an aborted rip" },
};

static void test_cut_then_page(int id)
{
    WHOLE(TP, id, NOTHING);
    WHOLE(PHONE, id, NOTHING);
    for (size_t k = 0; k < sizeof CUTS / sizeof CUTS[0]; k++) {
        cut(CUTS[k].how, id, CUTS[k].n);
        MID_STRIP(at_of(id));
        WHOLE(k & 1 ? PHONE : TP, id, BOTH);
        WHOLE(k & 1 ? TP : PHONE, id, NOTHING);   // and the one after it as ever
    }
    cut(BUTTON, id, 1024);                        // twice running, as on board 1
    cut(BUTTON, id, 2048);
    MID_STRIP(at_of(id));
    WHOLE(TP, id, BOTH);
}

// The second stop in board 1's log: the printer asks for nothing after the cancel, and the
// connection is closed with no EOF 10 s later.
static void test_never_asks_again(int id)
{
    prn_t *p = &prn[at_of(id)];
    p->hold_at = 1024;
    uint64_t t = rt_ms();
    cut(BUTTON, id, 1024);
    CHECK(rt_ms() - t >= PAPC_CANCEL_WAIT_MS);
    CHECK_EQ_INT(p->n, 1024);
    MID_STRIP(at_of(id));

    // And again, inside the resync itself.
    p->hold_at = 512;
    cut(BUTTON, id, 512);
    CHECK_EQ_INT(p->n, 512);
    CHECK_EQ_INT(p->got[p->n - 1], 0);

    // A job stopped before its first byte settles nothing.
    p->hold_at = 0;
    start(PHONE, id);
    J.stop = 1;
    finish();
    CHECK_EQ_INT(J.printed, 0);
    CHECK_EQ_INT(p->n, 0);
    WHOLE(PHONE, id, BOTH);
    WHOLE(TP, id, NOTHING);
}

// The connection dies under the job: the printer is silent for two minutes.
static void test_connection_dies(void)
{
    start(PHONE, ID_ABLE);
    CHECK(came(ID_ABLE, 3000));
    pull_cable(ABLE, 1);
    finish();
    CHECK_EQ_INT(J.printed, 0);
    MID_STRIP(ABLE);
    pull_cable(ABLE, 0);                          // the cable, not the switch: it still counts dots
    heard(ID_ABLE, 1);
    wait_ms(130000);                              // its own side of the dead connection goes
    WHOLE(TP, ID_ABLE, BOTH);
    WHOLE(TP, ID_ABLE, NOTHING);
}

// The cable comes out under the page's last bytes. The board hears nothing more, and 30 s on the
// job counts as printed, as it must for a printer that never says EOF; but this one is short of
// its end. And that other printer, which has it all, is owed nothing.
static void test_end_lost(void)
{
    lose_end = 1;
    start(PHONE, ID_ABLE);
    finish();
    CHECK_EQ_INT(J.printed, 1);
    CHECK(!lose_end && prn[ABLE].n < page_n);
    pull_cable(ABLE, 0);
    heard(ID_ABLE, 1);
    wait_ms(130000);                              // its own side of the dead connection goes
    WHOLE(TP, ID_ABLE, BOTH);

    no_eof = 1;
    uint64_t t = rt_ms();
    WHOLE(PHONE, ID_ABLE, NOTHING);
    CHECK(rt_ms() - t > PAPC_EOF_WAIT_MS);
    WHOLE(TP, ID_ABLE, NOTHING);
    no_eof = 0;
    WHOLE(TP, ID_ABLE, NOTHING);
}

static void test_each_its_own(void)
{
    cut(BUTTON, ID_ABLE, 1024);
    WHOLE(TP, ID_BAKER, NOTHING);
    cut(CANCEL, ID_BAKER, 3000);
    WHOLE(PHONE, ID_ABLE, BOTH);
    WHOLE(PHONE, ID_ABLE, NOTHING);
    WHOLE(TP, ID_BAKER, BOTH);
}

static void test_list_given_again(void)
{
    cut(BUTTON, ID_ABLE, 1024);
    list(4, 1);                                   // another slot
    list(-1, 1);                                  // not shared, and shared again
    list(1, 1);
    heard(ID_ABLE, 1);
    WHOLE(TP, ID_ABLE, BOTH);
    cut(BUTTON, ID_ABLE, 1024);                   // during a job, too
    start(TP, ID_ABLE);
    CHECK(came(ID_ABLE, 4000));
    list(1, 1);
    finish();
    CHECK_EQ_INT(J.printed, 1);
    check_stream(ID_ABLE, BOTH, __LINE__);
    WHOLE(TP, ID_ABLE, NOTHING);
}

static void test_switched_off_and_on(void)
{
    cut(BUTTON, ID_ABLE, 1024);
    switch_off(ABLE);
    wait_ms(5000);
    switch_on(ABLE);
    heard(ID_ABLE, 1);
    WHOLE(TP, ID_ABLE, RESYNC);                   // the resync does a fresh printer no harm
    WHOLE(TP, ID_ABLE, NOTHING);

    // Long enough off to be told as gone.
    cut(BUTTON, ID_ABLE, 1024);
    switch_off(ABLE);
    heard(ID_ABLE, 0);
    switch_on(ABLE);
    heard(ID_ABLE, 1);
    WHOLE(PHONE, ID_ABLE, RESYNC);

    // Switched off under the job, and on before the board has given up on it.
    start(PHONE, ID_ABLE);
    CHECK(came(ID_ABLE, 3000));
    switch_off(ABLE);
    wait_ms(5000);
    switch_on(ABLE);
    finish();
    CHECK_EQ_INT(J.printed, 0);
    heard(ID_ABLE, 1);
    WHOLE(TP, ID_ABLE, RESYNC);

    // Another printer's switch, a cable pulled and put back, and a Mac that looks the printer
    // up to print to it say nothing about this one's paper.
    cut(BUTTON, ID_ABLE, 1024);
    switch_off(BAKER);
    wait_ms(2000);
    switch_on(BAKER);
    pull_cable(ABLE, 1);
    heard(ID_ABLE, 0);
    pull_cable(ABLE, 0);
    heard(ID_ABLE, 1);
    xSemaphoreTake(link_mx[1], portMAX_DELAY);
    ask_name(MAC2, "Able");
    xSemaphoreGive(link_mx[1]);
    wait_ms(6000);
    WHOLE(TP, ID_ABLE, BOTH);

    // After a whole job there is nothing to settle, switched off or not.
    switch_off(ABLE);
    wait_ms(5000);
    switch_on(ABLE);
    heard(ID_ABLE, 1);
    WHOLE(TP, ID_ABLE, NOTHING);
}

static void test_laserwriter(void)
{
    prn_t *p = &prn[OFFICE];
    static uint8_t first[GOT];
    start(LW, ID_OFFICE);
    finish();
    CHECK_EQ_INT(J.printed, 1);
    size_t n = p->n;
    CHECK(n > 20 * 1024 && n < GOT && !memcmp(p->got, "%!PS", 4));
    memcpy(first, p->got, n);
    if (getenv("LW_OUT")) {                       // to hold against another build's
        FILE *f = fopen(getenv("LW_OUT"), "wb");
        if (f) { fwrite(first, 1, n, f); fclose(f); }
    }
    start(LW, ID_OFFICE);
    CHECK(came(ID_OFFICE, 4096));
    laser_job_cancel();
    finish();
    CHECK_EQ_INT(J.printed, 0);
    CHECK(p->n < n);
    cut(BUTTON, ID_ABLE, 1024);                   // an ImageWriter's is no business of its
    start(LW, ID_OFFICE);
    finish();
    CHECK_EQ_INT(J.printed, 1);
    CHECK(p->n == n && !memcmp(p->got, first, n));
    WHOLE(TP, ID_ABLE, BOTH);
}

// The job the relay carried last, as main.c counts it: one, whether the printer answered it, and
// whether its Mac vanished.
static void counted_gone(int answered, int gone, int line)
{
    int id = -1, ok = -1, went = -1, jobs = laser_relay_last(&id, &ok, &went);
    if (jobs != 1 || ok != answered || went != gone)
        fprintf(stderr, "line %d: %d jobs, %d answered, gone %d\n", line, jobs, ok, went);
    CHECK_EQ_INT(jobs, 1);
    CHECK_EQ_INT(ok, answered);
    CHECK_EQ_INT(went, gone);
    CHECK_EQ_INT(id, ID_ABLE);
}
static void counted(int answered, int line) { counted_gone(answered, 0, line); }

// The Mac has given up every byte it had.
static void mac_sent(void)
{
    for (int k = 0; (m_pos < m_len || mc->staged) && k < 30000; k++) wait_ms(10);
    CHECK(m_pos == m_len && !mc->staged);
}

// With tasks changing places at every give, the laser task's tick lands each time between the
// relay's yes to the Mac's OpenConn and its node calling the connection open.
static void test_relayed(void)
{
    prn_t *p = &prn[ABLE];
    mac_open(page_n, 1);                          // a whole one, with nothing owed: as it came
    mac_done();
    check_stream(ID_ABLE, NOTHING, __LINE__);
    counted(1, __LINE__);
    WHOLE(TP, ID_ABLE, NOTHING);

    // A card that says EOF again, for a next job, before the Mac closes: the job is over all the
    // same, where the board once waited for that next job and called itself busy for good.
    eof_again = 1;
    mac_open(page_n, 1);
    mac_done();
    wait_ms(1000);
    CHECK_EQ_INT(eof_again, 0);
    check_stream(ID_ABLE, NOTHING, __LINE__);
    counted(1, __LINE__);
    WHOLE(TP, ID_ABLE, NOTHING);

    cut(BUTTON, ID_ABLE, 1024);                   // ours cut, then the Mac's
    mac_open(page_n, 1);
    mac_done();
    check_stream(ID_ABLE, BOTH, __LINE__);
    WHOLE(TP, ID_ABLE, NOTHING);

    mac_open(3000, 0);                            // the Mac's cut, then ours
    CHECK(came(ID_ABLE, 3000));
    mac_close();
    mac_done();
    MID_STRIP(ABLE);
    WHOLE(TP, ID_ABLE, BOTH);

    mac_open(page_n, 0);                          // the test button stops the Mac's
    CHECK(came(ID_ABLE, 2048));
    CHECK_EQ_INT(laser_relay_stop(), 1);
    mac_done();
    counted(0, __LINE__);
    MID_STRIP(ABLE);
    mac_open(page_n, 1);                          // and the Mac prints again
    mac_done();
    check_stream(ID_ABLE, BOTH, __LINE__);

    // Apple's driver ends a job with CloseConn and no EOF: once every byte is at the printer
    // that was a whole job.
    mac_open(page_n, 0);
    CHECK(came(ID_ABLE, page_n));
    wait_ms(1000);
    mac_close();
    mac_done();
    check_stream(ID_ABLE, NOTHING, __LINE__);
    WHOLE(TP, ID_ABLE, NOTHING);

    // The same, closed the moment its last byte is away, with the end of the page still on the
    // board.
    mac_open(page_n, 0);
    mac_sent();
    CHECK(p->n < page_n);
    mac_close();
    mac_done();
    if (getenv("VERBOSE")) fprintf(stderr, "closed at once: %zu of %zu reached the printer\n", p->n, page_n);
    check_stream(ID_ABLE, NOTHING, __LINE__);
    counted(1, __LINE__);
    WHOLE(TP, ID_ABLE, NOTHING);

    // And with the printer out of paper for a minute after it.
    p->hold_at = page_n - 12000;
    mac_open(page_n, 0);
    mac_sent();
    mac_close();
    wait_ms(60000);
    CHECK(m_ended == PAPC_END_OK && p->n < page_n);
    p->hold_at = 0;
    CHECK(came(ID_ABLE, page_n));
    wait_ms(15000);
    check_stream(ID_ABLE, NOTHING, __LINE__);
    WHOLE(TP, ID_ABLE, NOTHING);

    // A Mac that vanishes mid-job, its link dropped or its cable pulled: the job ends there, and
    // what the board holds of it is dropped.
    for (int pulled = 0; pulled < 2; pulled++) {
        p->hold_at = 20000;
        mac_open(page_n, 0);
        CHECK(came(ID_ABLE, 20000));
        wait_ms(5000);
        size_t took = m_pos - mc->staged;
        CHECK(took > p->n + 8192);
        pull_cable(MAC1, 1);
        if (!pulled) {
            xSemaphoreTake(link_mx[0], portMAX_DELAY);
            lt_node_pap_abort(&node[BOARD1], rt_ms());
            xSemaphoreGive(link_mx[0]);
        } else {
            wait_ms(LT_PAP_CONN_TIMEOUT_MS + 1000);
        }
        wait_ms(1000);
        p->hold_at = 0;
        wait_ms(20000);
        CHECK(p->n < took);
        counted_gone(0, 1, __LINE__);
        MID_STRIP(ABLE);
        WHOLE(TP, ID_ABLE, BOTH);
        pull_cable(MAC1, 0);
        mac_done();
    }

    // The Mac stops inside a list of tab stops, which takes everything up to a period: the resync
    // has one, and it doesn't print.
    static const uint8_t tabs[] = "\x1B" "c\x1B(010,020,0";
    m_src = tabs;
    mac_open(sizeof tabs - 1, 0);
    CHECK(came(ID_ABLE, sizeof tabs - 1));
    mac_close();
    mac_done();
    m_src = page;
    CHECK_EQ_INT(p->n, sizeof tabs - 1);
    MID_STRIP(ABLE);
    WHOLE(TP, ID_ABLE, BOTH);
    WHOLE(TP, ID_ABLE, NOTHING);

    // The cable pulled under a Mac's last bytes, as under a phone's.
    lose_end = 1;
    mac_open(page_n, 1);
    for (int k = 0; lose_end && k < 30000; k++) wait_ms(10);
    CHECK(!lose_end);
    wait_ms(PAPC_EOF_WAIT_MS + 130000);
    CHECK(p->n < page_n);
    xSemaphoreTake(link_mx[0], portMAX_DELAY);
    papc_close(mc, rt_ms());
    xSemaphoreGive(link_mx[0]);
    mac_done();
    pull_cable(ABLE, 0);
    heard(ID_ABLE, 1);
    wait_ms(130000);
    WHOLE(TP, ID_ABLE, BOTH);

    // A connection that brings nothing settles nothing.
    cut(BUTTON, ID_ABLE, 1024);
    mac_open(0, 0);
    wait_ms(5000);
    mac_close();
    mac_done();
    CHECK_EQ_INT(p->n, 0);
    WHOLE(TP, ID_ABLE, BOTH);
}

// ------------------------------------------------------------- the run

static void init_node(int i)
{
    lt_ops_t ops = { .ctx = (void *)(intptr_t)i, .send = w_send, .claim = w_claim, .log = w_log };
    if (i == BOARD1 || i == BOARD2) {
        ops.found = b_found;
        ops.name_check = b_check;
        ops.pap_open = b_open;
        ops.job_data = b_data;
        ops.job_room = b_room;
        ops.job_end = b_end;
        ops.reg_status = b_status;
        ops.reg_output = b_output;
    } else if (i == ABLE || i == BAKER) {
        ops.job_begin = p_begin;
        ops.job_data = p_data;
        ops.job_room = p_room;
    } else if (i == OFFICE) {
        ops.pap_open = lw_open;
        ops.job_data = p_data;
        ops.job_room = p_room;
        ops.job_end = lw_end;
        ops.reg_status = lw_status;
        ops.reg_output = lw_output;
    }
    lt_cfg_t cfg = { i == ABLE ? "Able" : i == BAKER ? "Baker" : "", "ImageWriter", 0, HINT[i],
                     (uint32_t)(i + 1), NULL, regs[i], NULL, 0 };
    lt_node_init(&node[i], &cfg, &ops, rt_ms());
    lt_offer_t o = { { 0 }, { 0 } };
    nbp_name(o.obj, i == OFFICE ? "Office" : "Able");
    nbp_name(o.type, i == OFFICE ? "LaserWriter" : "ImageWriter");
    if (i == OFFICE || i == BOARD1) lt_node_offer(&node[i], NULL, &o, 1, NULL);
}

static int relay_lock(int take) { (void)take; return 0; }

int main(void)
{
    rt_init();
    make_page();
    for (int s = 0; s < 2; s++) link_mx[s] = xSemaphoreCreateMutex();
    for (int i = 0; i < NODES; i++) {
        init_node(i);
        paper_new(&prn[i]);
    }
    mc = calloc(1, sizeof *mc);
    papc_ops_t mo = { .read = m_read, .ended = m_end };
    papc_init(mc, &mo, 5);
    lt_node_attach(&node[MAC1], mc);
    for (int s = 0; s < 2; s++) xTaskCreate(link_task, s ? "port 2" : "port 1", 0, (void *)(intptr_t)s, 5, NULL);
    xTaskCreate(jobs, "jobs", 0, NULL, 4, &job_task);
    laser_cfg_t cfg = { .version = "v1", .relay = relay_lock };
    CHECK_EQ_INT(laser_start(&cfg), ESP_OK);
    list(1, 1);
    for (int id = ID_ABLE; id <= ID_OFFICE; id++) heard(id, 1);

    for (rt_eager = 0; rt_eager < 2; rt_eager++) {
        test_cut_then_page(ID_ABLE);
        test_never_asks_again(ID_BAKER);
        test_connection_dies();
        test_end_lost();
        test_each_its_own();
        test_list_given_again();
        test_switched_off_and_on();
        test_laserwriter();
        test_relayed();
    }
    TEST_END;
}
