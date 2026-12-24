// SPDX-License-Identifier: GPL-3.0-or-later
//
// The PAP relay (W-1088): a Mac on one LocalTalk wire prints to a printer on
// another through the board. Four nodes in one process, on a fake clock:
//
//   wire 1: the Mac (node 130, a PAP client as the Mac's driver is one) and the
//           board's Mac side (node 140, offering "Office":LaserWriter at 0x85)
//   wire 2: the board's printer side (node 150, its PAP client) and the
//           printer (node 160, "Office":LaserWriter at 0x85, a scripted
//           LaserWriter: it pulls each job and gives its own output back)
//
// The test plays the board's laser task: it acts on pap_relay_tick's asks.
#include "test_util.h"
#include "lt_proto.h"
#include "lt_node.h"
#include "pap_client.h"
#include "pap_relay.h"
#include <stdlib.h>

enum { MAC, BOARD_B, BOARD_A, PRN, NODES };
static uint8_t HINT[NODES] = { 130, 140, 150, 160 };         // server IDs: 128-254
static lt_node_t node[NODES];
static int       wire_of[NODES] = { 1, 1, 2, 2 };

// ------------------------------------------------------------- the wires

#define QMAX 512
static uint8_t q[QMAX][LLAP_MAX];
static size_t  q_len[QMAX];
static int     q_from[QMAX];
static int     q_n;

static int p_one;                           // the printer asks for a packet at a time, as a card does

static void w_send(void *ctx, const uint8_t *f, size_t n)
{
    int who = (int)(intptr_t)ctx;
    CHECK(q_n < QMAX);
    if (q_n >= QMAX) return;
    memcpy(q[q_n], f, n);
    if (p_one && who == PRN && f[2] == 1 && f[7] == DDP_ATP && (f[8] & ATP_FN_MASK) == ATP_TREQ &&
        f[13] == PAP_SEND_DATA)
        q[q_n][9] = 0x01;                   // its SendData's bitmap, in a short datagram
    q_len[q_n] = n;
    q_from[q_n] = who;
    q_n++;
}

// What is on the wires now: an answer to it goes the next time round, as on a real one. (The
// printer's and the board's empty reads of each other, idle, would never stop in one round.)
static void deliver(uint64_t now)
{
    int n = q_n;
    for (int k = 0; k < n; k++)
        for (int i = 0; i < NODES; i++)
            if (i != q_from[k] && wire_of[i] == wire_of[q_from[k]]) lt_node_rx(&node[i], q[k], q_len[k], now);
    q_n -= n;
    memmove(q[0], q[n], (size_t)q_n * LLAP_MAX);
    memmove(q_len, q_len + n, (size_t)q_n * sizeof q_len[0]);
    memmove(q_from, q_from + n, (size_t)q_n * sizeof q_from[0]);
}

static void w_claim(void *ctx, uint8_t n) { (void)ctx; (void)n; }
static void w_log(void *ctx, const char *line) { (void)ctx; (void)line; }

// ------------------------------------------------------------- the relay's two sides

static pap_relay_t relay;
static uint8_t     m2p[16384], p2m[16384];
static pap_client_t *bc, *mc;               // the board's client; the Mac

static int active(void) { return relay.state != PR_RELAY_IDLE; }

// gap: the laser task, on the other core, ticks between the relay's yes to the Mac and the
// node calling the connection open; gap_dead: and the printer's connection has just ended.
// What it asks waits for the link's lock, which the node holds: for the next step here.
static int gap, gap_dead, gap_n, gap_act;
static int b_pap_open(void *ctx, int reg, uint64_t now)
{
    (void)ctx;
    int busy = pap_relay_mac_open(&relay, &node[BOARD_B], reg, 5, 40 + reg, now);
    if (!busy && (gap || gap_dead)) {
        CHECK(!node[BOARD_B].pap.open);
        gap_n++;
        if (gap_dead) papc_link_down(node[BOARD_A].client, now);
        gap_act |= pap_relay_tick(&relay, now);
    }
    return busy;
}
static void   b_data(void *ctx, const uint8_t *d, size_t n) { (void)ctx; pap_relay_mac_data(&relay, d, n); }
static size_t b_room(void *ctx) { (void)ctx; return pap_relay_mac_room(&relay); }
static void   b_end(void *ctx, int normal)
{
    (void)ctx;
    if (normal == LT_JOB_EOF) pap_relay_mac_eof(&relay);   // one job's end, as laser.c's r_end
    else pap_relay_mac_end(&relay, normal);
}
static size_t b_status(void *ctx, int reg, uint8_t *p, size_t cap) { (void)ctx; (void)reg; return pap_relay_status(&relay, p, cap); }
static size_t b_output(void *ctx, int reg, uint8_t *buf, size_t max, int *eof, int again)
{
    (void)ctx; (void)reg;
    return pap_relay_mac_output(&relay, buf, max, eof, again);
}

static size_t bc_read(void *ctx, uint8_t *buf, size_t max, int *eof) { (void)ctx; return pap_relay_prn_read(&relay, buf, max, eof); }
static void   bc_output(void *ctx, const uint8_t *d, size_t n) { (void)ctx; pap_relay_prn_output(&relay, d, n); }
static void   bc_status(void *ctx, const uint8_t *p) { (void)ctx; pap_relay_prn_status(&relay, p); }
static void   bc_opened(void *ctx) { (void)ctx; pap_relay_prn_opened(&relay); }
static void   bc_job_eof(void *ctx) { (void)ctx; pap_relay_prn_eof(&relay); }
static int    bc_end = -1;
static void   bc_ended(void *ctx, papc_end_t how) { (void)ctx; bc_end = (int)how; pap_relay_prn_ended(&relay, how); }

// ------------------------------------------------------------- the printer

static uint8_t p_job[64 * 1024];
static size_t  p_job_n, p_job_at;           // every job's bytes; where this one began
static size_t  p_ends[4];                   // where each job's EOF came
static int     p_jobs, p_job_eof, p_busy_left, p_opens, p_hold;
static int     p_early;                     // its EOF comes as the job begins, before the Mac's
static uint8_t p_out[4096];
static size_t  p_out_len, p_out_pos;

static int p_pap_open(void *ctx, int reg, uint64_t now)
{
    (void)ctx; (void)reg; (void)now;
    p_opens++;
    if (p_busy_left > 0) { p_busy_left--; return 1; }
    p_job_n = p_job_at = 0; p_jobs = 0; p_job_eof = 0; p_out_pos = 0;
    return 0;
}
static void   p_data(void *ctx, const uint8_t *d, size_t n)
{
    (void)ctx;
    if (p_job_n + n <= sizeof p_job) { memcpy(p_job + p_job_n, d, n); p_job_n += n; }
}
// p_hold: a printer still imaging, asking for nothing more yet.
static size_t p_room(void *ctx) { (void)ctx; return p_hold ? 0 : (size_t)-1; }
// A job's EOF (W-1095: a LaserWriter's connection carries many); the
// connection's own end needs nothing.
static void   p_end(void *ctx, int normal)
{
    (void)ctx;
    if (normal != LT_JOB_EOF) return;
    if (p_jobs < 4) p_ends[p_jobs] = p_job_n;
    p_jobs++;
    p_job_eof = 1;
}
static size_t p_status(void *ctx, int reg, uint8_t *p, size_t cap)
{
    (void)ctx; (void)reg; (void)cap;
    static const char s[] = "status: idle";
    p[0] = (uint8_t)(sizeof s - 1);
    memcpy(p + 1, s, sizeof s - 1);
    return sizeof s;
}
// Its own output, for each job: some once the job has begun (a query's
// answers come as the job runs), the rest once the job's EOF is in; then its
// EOF, and the next job's output starts over.
static size_t p_output(void *ctx, int reg, uint8_t *buf, size_t max, int *eof, int again)
{
    (void)ctx; (void)reg; (void)again;
    if (p_early && p_job_n > p_job_at) {
        p_early = 0;
        *eof = 1;
        return 0;
    }
    size_t ready = p_job_eof ? p_out_len : p_job_n > p_job_at ? p_out_len / 2 : 0;
    size_t n = ready - p_out_pos < max ? ready - p_out_pos : max;
    memcpy(buf, p_out + p_out_pos, n);
    p_out_pos += n;
    *eof = p_job_eof && p_out_pos == p_out_len;
    if (*eof) {
        p_job_eof = 0;
        p_out_pos = 0;
        p_job_at = p_job_n;
    }
    return n;
}

// ------------------------------------------------------------- the Mac

static uint8_t m_src[48 * 1024];
static size_t  m_src_len, m_src_pos;
static size_t  m_ends[4];                   // where each of its jobs ends
static int     m_jobs, m_k, m_job_eofs;     // its jobs, the one it sends, the printer's EOFs heard
static int     m_no_eof;                    // its driver ends a job with CloseConn alone
static uint8_t m_out[4096];
static size_t  m_out_n;
static char    m_status[64];
static int     m_end = -1;

// Job k is m_src up to m_ends[k], then its EOF; after the last, nothing (it closes).
static size_t m_read(void *ctx, uint8_t *buf, size_t max, int *eof)
{
    (void)ctx;
    *eof = 0;
    if (m_k >= m_jobs) return 0;
    size_t end = m_ends[m_k];
    size_t n = end - m_src_pos < max ? end - m_src_pos : max;
    memcpy(buf, m_src + m_src_pos, n);
    m_src_pos += n;
    if (m_src_pos < end) return n;
    m_k++;
    *eof = !m_no_eof;
    return n;
}
static void m_output(void *ctx, const uint8_t *d, size_t n)
{
    (void)ctx;
    if (m_out_n + n <= sizeof m_out) { memcpy(m_out + m_out_n, d, n); m_out_n += n; }
}
static void m_stat(void *ctx, const uint8_t *p)
{
    (void)ctx;
    memcpy(m_status, p + 1, p[0]);
    m_status[p[0]] = '\0';
}
static void m_ended(void *ctx, papc_end_t how) { (void)ctx; m_end = (int)how; }
static void m_job_eof(void *ctx) { (void)ctx; m_job_eofs++; }

// ------------------------------------------------------------- the run

static const lt_route_t B_REG = { { 0, 140, LT_SOCK_REG(1) }, 140, 0 };
static lt_route_t P_REG = { { 0, 160, LT_SOCK_REG(1) }, 160, 0 };
static uint64_t T;
static int done_seen, acts;
static int barge;                           // another Mac's OpenConn as the board reads what DONE left

static void links_step(void)
{
    for (int i = 0; i < NODES; i++) lt_node_tick(&node[i], T);
    deliver(T);
}

static void act_on(int act)
{
    acts |= act;
    if (act & PR_RELAY_DO_OPEN) CHECK_EQ_INT(papc_open_multi(bc, &P_REG, 60000, T), 0);
    if (act & PR_RELAY_DO_CANCEL) papc_cancel(bc, T);
    if (act & PR_RELAY_DO_CLOSE) papc_close(bc, T);
    if (act & PR_RELAY_DO_FINISH) papc_finish(bc, T);
    if (act & PR_RELAY_DO_ABORT_MAC) lt_node_pap_abort(&node[BOARD_B], T);
    if (act & PR_RELAY_DO_DONE) {
        done_seen++;
        if (barge) {
            uint32_t jobs = relay.jobs, answered = relay.answered, sent = relay.to_printer;
            CHECK(jobs && sent);
            CHECK_EQ_INT(pap_relay_mac_open(&relay, &node[BOARD_B], 2, 5, 42, T), 1);
            CHECK(relay.jobs == jobs && relay.answered == answered && relay.to_printer == sent);
        }
    }
    deliver(T);
}

static void step(void)
{
    links_step();
    int act = pap_relay_tick(&relay, T) | gap_act;
    gap_act = 0;
    act_on(act);
    T += 10;
}

static void run_until(uint64_t until) { while (T < until) step(); }

static void setup(size_t job, size_t out)
{
    static const lt_ops_t base = { 0 };
    for (int i = 0; i < NODES; i++) {
        lt_ops_t ops = base;
        ops.ctx = (void *)(intptr_t)i;
        ops.send = w_send; ops.claim = w_claim; ops.log = w_log;
        if (i == BOARD_B) {
            ops.job_data = b_data; ops.job_room = b_room; ops.job_end = b_end;
            ops.pap_open = b_pap_open; ops.reg_status = b_status; ops.reg_output = b_output;
        } else if (i == PRN) {
            ops.job_data = p_data; ops.job_room = p_room; ops.job_end = p_end;
            ops.pap_open = p_pap_open; ops.reg_status = p_status; ops.reg_output = p_output;
        }
        static lt_reg_t regs[NODES][LT_REG_MAX];
        lt_cfg_t cfg = { "", "ImageWriter", 0, HINT[i], (uint32_t)(i + 1), NULL, regs[i], NULL, 0 };
        lt_node_init(&node[i], &cfg, &ops, 0);
    }
    q_n = 0;
    T = 0;
    run_until(2000);                              // every node has its ID
    for (int i = 0; i < NODES; i++) CHECK(node[i].phase == LT_ONLINE && node[i].node == HINT[i]);
    lt_offer_t off = { {0}, {0} };
    nbp_name(off.obj, "Office");
    nbp_name(off.type, "LaserWriter");
    lt_node_offer(&node[BOARD_B], NULL, &off, 1, NULL);
    lt_node_offer(&node[PRN], NULL, &off, 1, NULL);

    pap_relay_init(&relay, m2p, p2m, sizeof m2p);
    if (!bc) bc = malloc(sizeof *bc);
    if (!mc) mc = malloc(sizeof *mc);
    papc_ops_t bo = { NULL, bc_read, bc_output, bc_status, bc_opened, bc_ended, w_log, bc_job_eof };
    papc_ops_t mo = { NULL, m_read, m_output, m_stat, NULL, m_ended, w_log, m_job_eof };
    papc_init(bc, &bo, 3);
    papc_init(mc, &mo, 5);
    lt_node_attach(&node[BOARD_A], bc);
    lt_node_attach(&node[MAC], mc);

    m_src_len = job; m_src_pos = 0;
    m_jobs = 1; m_ends[0] = job; m_k = 0; m_job_eofs = 0; m_no_eof = 0;
    for (size_t i = 0; i < job; i++) m_src[i] = (uint8_t)(i * 7 + (i >> 9));
    p_out_len = out; p_out_pos = 0;
    for (size_t i = 0; i < out; i++) p_out[i] = (uint8_t)('A' + i % 26);
    p_job_n = p_job_at = 0; p_jobs = 0; p_job_eof = 0; p_busy_left = 0; p_opens = 0; p_hold = 0;
    p_one = p_early = barge = 0;
    m_out_n = 0; m_end = -1; bc_end = -1; done_seen = 0; acts = 0; m_status[0] = '\0';
    gap = gap_dead = gap_n = gap_act = 0;
}

static void test_relay_bytes(void)
{
    setup(40 * 1024, 3 * 1024);
    CHECK_EQ_INT(papc_open(mc, &B_REG, 60000, T), 0);
    run_until(T + 120000);
    CHECK_EQ_INT(m_end, PAPC_END_OK);
    CHECK_EQ_INT(bc_end, PAPC_END_OK);
    CHECK_EQ_INT((int)p_job_n, 40 * 1024);
    CHECK(p_job_n == m_src_len && !memcmp(p_job, m_src, p_job_n));
    CHECK_EQ_INT((int)m_out_n, 3 * 1024);
    CHECK(!memcmp(m_out, p_out, m_out_n));
    CHECK_EQ_INT(p_jobs, 1);
    CHECK_EQ_INT(done_seen, 1);
    // The Mac closed after both EOFs: nothing is left to send, and the printer's closes normally.
    CHECK(acts & PR_RELAY_DO_FINISH);
    CHECK(!(acts & (PR_RELAY_DO_CANCEL | PR_RELAY_DO_ABORT_MAC)));
    CHECK(!active());
    CHECK(!node[BOARD_B].pap.open);
    CHECK(!node[PRN].pap.open);
}

// W-1186: the two wires are two networks, as rev 2026.11's two LocalTalk ports are: the same
// node IDs on each (the board's two nodes share one, and the printer has the Mac's), and a
// lookup on one wire is answered on that wire alone, yet the job crosses whole.
static int found_n, found_node;
static void m_found(void *ctx, const nbp_tuple_t *t, const lt_route_t *r)
{
    (void)ctx;
    (void)t;
    found_n++;
    found_node = r->addr.node;
}

static void test_relay_same_ids(void)
{
    static const uint8_t two[NODES] = { 130, 140, 140, 130 }, was[NODES] = { 130, 140, 150, 160 };
    memcpy(HINT, two, sizeof HINT);
    P_REG.addr.node = P_REG.via = 130;
    setup(40 * 1024, 3 * 1024);
    CHECK_EQ_INT(node[BOARD_A].node, node[BOARD_B].node);
    CHECK_EQ_INT(node[PRN].node, node[MAC].node);
    // The Mac's wire has one "Office", the board's offer of the other wire's printer.
    found_n = found_node = 0;
    node[MAC].ops.found = m_found;
    lt_node_lookup(&node[MAC], "LaserWriter", T);
    run_until(T + 1000);
    CHECK_EQ_INT(found_n, 1);
    CHECK_EQ_INT(found_node, 140);
    CHECK_EQ_INT(papc_open(mc, &B_REG, 60000, T), 0);
    run_until(T + 120000);
    CHECK_EQ_INT(m_end, PAPC_END_OK);
    CHECK_EQ_INT(bc_end, PAPC_END_OK);
    CHECK(p_job_n == m_src_len && !memcmp(p_job, m_src, p_job_n));
    CHECK_EQ_INT((int)m_out_n, 3 * 1024);
    CHECK(!memcmp(m_out, p_out, m_out_n));
    CHECK_EQ_INT(done_seen, 1);
    CHECK(!active());
    memcpy(HINT, was, sizeof HINT);
    P_REG.addr.node = P_REG.via = 160;
}

// W-1095: the Mac's LaserWriter driver asks first (a query job), reads the
// answer to the printer's EOF, then sends the page as the next job on the
// same connection, and closes once that answer is in. Each EOF passes
// through; the printer's connection carries both and closes normally.
static void test_relay_jobs(void)
{
    setup(600 + 20 * 1024, 300);
    m_jobs = 2;
    m_ends[0] = 600;
    m_ends[1] = 600 + 20 * 1024;
    CHECK_EQ_INT(papc_open_multi(mc, &B_REG, 60000, T), 0);
    while (T < 200000 && m_job_eofs < 2) step();
    CHECK_EQ_INT(m_job_eofs, 2);
    CHECK_EQ_INT(p_jobs, 2);
    CHECK_EQ_INT((int)p_ends[0], 600);
    CHECK_EQ_INT((int)p_job_n, 600 + 20 * 1024);
    CHECK(!memcmp(p_job, m_src, p_job_n));
    CHECK_EQ_INT((int)m_out_n, 2 * 300);
    CHECK(!memcmp(m_out, p_out, 300) && !memcmp(m_out + 300, p_out, 300));
    CHECK_EQ_INT(p_opens, 1);                      // one connection to the printer for both
    CHECK(node[BOARD_B].pap.open && node[PRN].pap.open);
    CHECK_EQ_INT(done_seen, 0);
    CHECK_EQ_INT((int)relay.jobs, 2);

    papc_close(mc, T);                             // the Mac is done
    run_until(T + 20000);
    CHECK_EQ_INT(m_end, PAPC_END_OK);
    CHECK_EQ_INT(bc_end, PAPC_END_OK);
    CHECK(acts & PR_RELAY_DO_FINISH);
    CHECK(!(acts & (PR_RELAY_DO_CANCEL | PR_RELAY_DO_ABORT_MAC)));
    CHECK_EQ_INT(done_seen, 1);
    CHECK_EQ_INT(p_jobs, 2);                       // no empty third job on the way out
    CHECK(!active());
    CHECK(!node[BOARD_B].pap.open);
    CHECK(!node[PRN].pap.open);
}

// The Mac closes with no EOF, as Apple's ImageWriter driver ends every job: CloseConn ends the
// job as its EOF would. Every byte taken from the Mac still goes to the printer, then the EOF,
// and the connection ends normally, however long the printer had been holding it.
static void test_relay_close_no_eof(void)
{
    for (int held = 0; held < 2; held++) {
        setup(40 * 1024, 300);
        CHECK_EQ_INT(papc_open_multi(mc, &B_REG, 60000, T), 0);
        while (T < 60000 && p_job_n < 8192) step();
        CHECK(p_job_n >= 8192 && p_job_n < 40 * 1024);
        p_hold = held;                             // 1: out of paper, with the relay filling
        if (held) run_until(T + 20000);
        papc_close(mc, T);                         // CloseConn with the job half sent
        step();
        size_t took = relay.to_printer;            // what the Mac has given up
        CHECK(took >= 8192 && took < 40 * 1024 && (!held || took > p_job_n));
        if (held) {
            run_until(T + 60000);
            CHECK(p_job_n < took);
            CHECK(node[PRN].pap.open && active());
            p_hold = 0;
        }
        run_until(T + 40000);
        CHECK_EQ_INT(m_end, PAPC_END_OK);
        CHECK_EQ_INT((int)p_job_n, (int)took);
        CHECK(!memcmp(p_job, m_src, p_job_n));
        CHECK_EQ_INT(p_jobs, 1);                   // its EOF, once
        CHECK(acts & PR_RELAY_DO_FINISH);
        CHECK(!(acts & (PR_RELAY_DO_CANCEL | PR_RELAY_DO_CLOSE | PR_RELAY_DO_ABORT_MAC)));
        CHECK_EQ_INT(bc_end, PAPC_END_OK);
        CHECK_EQ_INT((int)bc->sent_bytes, (int)took);
        CHECK_EQ_INT((int)relay.jobs, 1);
        CHECK_EQ_INT((int)relay.answered, 1);      // and the printer answered it
        CHECK_EQ_INT(done_seen, 1);
        CHECK(!active());
        CHECK(!node[PRN].pap.open);
    }

    // With nothing left on the board the EOFs pass both ways in a moment: before the laser task
    // looks (0), or between its look and its call on the printer's link (1). No EOF is awaited
    // that has been, and the printer gets no empty job.
    for (int late = 0; late < 2; late++) {
        setup(4096, 0);
        m_no_eof = 1;
        CHECK_EQ_INT(papc_open_multi(mc, &B_REG, 60000, T), 0);
        while (T < 60000 && p_job_n < 4096) step();
        run_until(T + 500);
        CHECK_EQ_INT((int)p_job_n, 4096);
        CHECK_EQ_INT(p_jobs, 0);
        papc_close(mc, T);
        deliver(T);
        CHECK(!node[BOARD_B].pap.open);
        int act = late ? pap_relay_tick(&relay, T) : 0;
        CHECK_EQ_INT(act, late ? PR_RELAY_DO_FINISH : 0);
        for (int k = 0; k < 10; k++, T += 10) links_step();
        CHECK_EQ_INT(p_jobs, 1);
        CHECK_EQ_INT(bc->jobs, 1);                 // done both ways
        act_on(act);
        run_until(T + 1000);
        CHECK_EQ_INT((int)p_job_n, 4096);
        CHECK_EQ_INT(p_jobs, 1);
        CHECK_EQ_INT(bc_end, PAPC_END_OK);
        CHECK(!(acts & PR_RELAY_DO_CANCEL));
        CHECK_EQ_INT((int)relay.answered, 1);
        CHECK_EQ_INT(done_seen, 1);
        CHECK(!active());
    }

    // A connection that brought nothing is no job: none is made of it.
    setup(4096, 0);
    m_k = m_jobs;
    CHECK_EQ_INT(papc_open_multi(mc, &B_REG, 60000, T), 0);
    run_until(T + 5000);
    CHECK(node[BOARD_B].pap.open);
    papc_close(mc, T);
    run_until(T + 10000);
    CHECK_EQ_INT((int)p_job_n, 0);
    CHECK_EQ_INT(p_jobs, 0);
    CHECK_EQ_INT((int)relay.jobs, 0);
    CHECK_EQ_INT(bc_end, PAPC_END_OK);
    CHECK_EQ_INT(done_seen, 1);
    CHECK(!active());
}

// The printer sends its EOF before ours, as one that flushes a job does, and the Mac then closes
// with none. Its last bytes are in the client, which the relay can't see into: they still go to
// the printer, which asks for them a packet at a time, and the connection closes once it has them,
// not 30 s later.
static void test_relay_printer_first(void)
{
    for (int eof = 0; eof < 2; eof++) {            // 1: the Mac's EOF, then its close
        setup(6000, 0);
        m_no_eof = !eof;
        p_one = p_early = 1;
        CHECK_EQ_INT(papc_open_multi(mc, &B_REG, 60000, T), 0);
        while (T < 60000 && (m_src_pos < m_src_len || mc->staged || !relay.answered)) step();
        CHECK_EQ_INT((int)relay.answered, 1);      // the printer's is in
        CHECK(p_job_n < 6000);
        papc_close(mc, T);
        for (int k = 0; k < 4; k++, T += 10) links_step();   // the laser task looks a moment later
        CHECK(bc->src_eof && bc->staged);          // the client has the end of it, and not the printer
        run_until(T + 5000);
        CHECK_EQ_INT((int)p_job_n, 6000);
        CHECK(!memcmp(p_job, m_src, p_job_n));
        CHECK_EQ_INT(bc_end, PAPC_END_OK);
        CHECK(papc_taken(bc));
        CHECK(!(acts & (PR_RELAY_DO_CANCEL | PR_RELAY_DO_ABORT_MAC)));
        CHECK_EQ_INT((int)relay.jobs, 1);
        CHECK_EQ_INT((int)relay.answered, 1);
        CHECK_EQ_INT(done_seen, 1);
        CHECK(!active());
    }
}

// What the board counts of a connection is read as DONE comes: another Mac's OpenConn then hears
// busy and changes none of it, and gets its turn a moment later.
static void test_relay_done_then_next(void)
{
    setup(4096, 100);
    barge = 1;
    CHECK_EQ_INT(papc_open(mc, &B_REG, 60000, T), 0);
    while (T < 60000 && !done_seen) step();
    CHECK_EQ_INT(done_seen, 1);
    CHECK_EQ_INT((int)relay.jobs, 1);
    barge = 0;
    step();
    CHECK(!active());
    CHECK_EQ_INT(pap_relay_mac_open(&relay, &node[BOARD_B], 1, 5, 41, T), 1);
    CHECK(active());               // asked of the printer
    CHECK_EQ_INT((int)relay.jobs, 0);
    run_until(T + PR_RELAY_WAIT_MS + 10000);       // and closed again, that Mac never back
    CHECK(acts & PR_RELAY_DO_CLOSE);
    CHECK_EQ_INT(done_seen, 2);
    CHECK_EQ_INT((int)relay.jobs, 0);
    CHECK(!active());
}

// A Mac that vanished mid-job, as against one that closed: its link dropped (the board ends its
// connection abandoned), or it went silent and the board gave up on it. No one can say where
// its job would have ended: the printer's is cancelled, and what the board holds is dropped.
static void test_relay_mac_vanishes(void)
{
    for (int silent = 0; silent < 2; silent++) {
        setup(40 * 1024, 0);
        CHECK_EQ_INT(papc_open(mc, &B_REG, 60000, T), 0);
        while (T < 60000 && p_job_n < 8192) step();
        p_hold = 1;                                // the board is left holding some of it
        run_until(T + 5000);
        size_t took = relay.to_printer;
        CHECK(took > p_job_n);
        if (silent) {
            papc_link_down(mc, T);
            lt_node_attach(&node[MAC], NULL);      // gone from the wire
            run_until(T + LT_PAP_CONN_TIMEOUT_MS - 20000);
            CHECK(node[BOARD_B].pap.open);         // it may still be back
            CHECK_EQ_INT(bc_end, -1);
            run_until(T + 25000);
        } else {
            lt_node_pap_abort(&node[BOARD_B], T);
        }
        run_until(T + 5000);
        CHECK(!node[BOARD_B].pap.open);
        CHECK(acts & PR_RELAY_DO_CANCEL);
        CHECK(!(acts & (PR_RELAY_DO_FINISH | PR_RELAY_DO_CLOSE)));
        p_hold = 0;
        run_until(T + 20000);
        CHECK_EQ_INT(bc_end, PAPC_END_CANCELED);
        CHECK(p_job_n < took);
        CHECK_EQ_INT((int)relay.jobs, 1);          // a job, and a failed one: its Mac went
        CHECK_EQ_INT((int)relay.answered, 0);
        CHECK_EQ_INT(relay.gone, 1);
        CHECK_EQ_INT(done_seen, 1);
        CHECK(!active());
        CHECK(!node[PRN].pap.open);
    }

    // Gone before it sent a byte: no job.
    setup(4096, 0);
    m_k = m_jobs;
    CHECK_EQ_INT(papc_open_multi(mc, &B_REG, 60000, T), 0);
    run_until(T + 5000);
    CHECK(node[BOARD_B].pap.open);
    lt_node_pap_abort(&node[BOARD_B], T);
    run_until(T + 20000);
    CHECK_EQ_INT((int)relay.jobs, 0);
    CHECK_EQ_INT(relay.gone, 0);
    CHECK_EQ_INT(done_seen, 1);

    // Gone partway through a job whose EOF the printer had sent already: that answered nothing.
    setup(40 * 1024, 0);
    p_early = 1;
    CHECK_EQ_INT(papc_open_multi(mc, &B_REG, 60000, T), 0);
    while (T < 60000 && p_job_n < 8192) step();
    CHECK_EQ_INT((int)relay.answered, 1);
    lt_node_pap_abort(&node[BOARD_B], T);
    run_until(T + PAPC_EOF_WAIT_MS + 10000);
    CHECK_EQ_INT((int)relay.jobs, 1);
    CHECK_EQ_INT((int)relay.answered, 0);
    CHECK_EQ_INT(done_seen, 1);
}

// The printer's EOF between the Mac's going and the tick that cancels its job, which answers
// nothing: the cut job is still a failed one. But the job before it, whose EOF that may be, isn't.
static void test_relay_eof_as_mac_vanishes(void)
{
    for (int before = 0; before < 2; before++) {
        setup(40 * 1024, 0);
        CHECK_EQ_INT(papc_open_multi(mc, &B_REG, 60000, T), 0);
        while (T < 60000 && p_job_n < 8192) step();
        CHECK_EQ_INT((int)relay.answered, 0);
        if (before) {                              // as if a job before this one waits for its EOF
            relay.jobs = 1;
        }
        lt_node_pap_abort(&node[BOARD_B], T);      // its node gives up on it: pap_relay_mac_end
        pap_relay_prn_eof(&relay);
        CHECK_EQ_INT((int)relay.answered, before);
        pap_relay_prn_eof(&relay);                 // the Option Card says it twice
        CHECK_EQ_INT((int)relay.answered, before);
        CHECK(!relay.cancelled);                   // all before the tick
        act_on(pap_relay_tick(&relay, T));
        CHECK(acts & PR_RELAY_DO_CANCEL);
        run_until(T + PAPC_EOF_WAIT_MS + 10000);
        CHECK_EQ_INT((int)relay.jobs, before + 1);
        CHECK_EQ_INT((int)relay.answered, before);
        CHECK_EQ_INT(relay.gone, 1);
        CHECK_EQ_INT(done_seen, 1);
    }
}

// Whose connection it is goes into the relay in the step that takes it, and nothing changes it
// after: not a Mac turned away while it is on, and not one that came when its printer couldn't
// be had, the relay free or just come free.
static void test_relay_whose(void)
{
    setup(4096, 0);
    CHECK_EQ_INT(relay.to, -1);
    CHECK_EQ_INT(pap_relay_mac_open(&relay, &node[BOARD_B], 2, 6, -1, T), 1);
    CHECK(!active());
    CHECK_EQ_INT(relay.to, -1);
    barge = 1;                                     // registration 2, for printer 42, as it ends
    CHECK_EQ_INT(papc_open(mc, &B_REG, 60000, T), 0);
    while (T < 60000 && !done_seen) {
        step();
        if (relay.state == PR_RELAY_BOTH)
            CHECK_EQ_INT(pap_relay_mac_open(&relay, &node[BOARD_B], 2, 6, 42, T), 1);
        if (active()) CHECK(relay.to == 41 && relay.link == 5 && relay.reg == 1);
    }
    CHECK_EQ_INT(done_seen, 1);
    CHECK_EQ_INT(relay.to, 41);                    // still, for the counts
    // It looked while the relay was on, so it has no printer to name; the relay comes free.
    step();
    CHECK(!active());
    CHECK_EQ_INT(pap_relay_mac_open(&relay, &node[BOARD_B], 2, 6, -1, T), 1);
    CHECK(!active());
    CHECK_EQ_INT(pap_relay_mac_open(&relay, &node[BOARD_B], 2, 6, 42, T), 1);
    CHECK(active());
    CHECK(relay.to == 42 && relay.link == 6 && relay.reg == 2);
    barge = 0;
    run_until(T + PR_RELAY_WAIT_MS + 10000);       // that Mac never back
    CHECK(!active());
}

// The laser task's tick on the other core, as the node opens the Mac's connection: the Mac is
// there from the relay's yes on, not from when its node says so.
static void test_relay_tick_as_it_opens(void)
{
    setup(20 * 1024, 300);
    gap = 1;
    CHECK_EQ_INT(papc_open(mc, &B_REG, 60000, T), 0);
    while (T < 60000 && !gap_n) step();
    CHECK_EQ_INT(gap_n, 1);
    CHECK_EQ_INT(acts & ~PR_RELAY_DO_OPEN, 0);     // nothing to close
    run_until(T + 60000);
    CHECK_EQ_INT(m_end, PAPC_END_OK);
    CHECK_EQ_INT(bc_end, PAPC_END_OK);
    CHECK_EQ_INT((int)p_job_n, 20 * 1024);
    CHECK_EQ_INT((int)m_out_n, 300);
    CHECK(!(acts & (PR_RELAY_DO_CANCEL | PR_RELAY_DO_ABORT_MAC)));
    CHECK_EQ_INT(done_seen, 1);

    // The printer's connection ends in that same gap: the Mac's is ended too, not left open on
    // a relay that has forgotten it.
    setup(20 * 1024, 0);
    gap_dead = 1;
    CHECK_EQ_INT(papc_open(mc, &B_REG, 60000, T), 0);
    while (T < 60000 && !gap_n) step();
    run_until(T + 5000);
    CHECK_EQ_INT(gap_n, 1);
    CHECK_EQ_INT(bc_end, PAPC_END_DROPPED);
    CHECK(acts & PR_RELAY_DO_ABORT_MAC);
    CHECK_EQ_INT(m_end, PAPC_END_DROPPED);
    CHECK(!node[BOARD_B].pap.open);
    CHECK_EQ_INT(done_seen, 1);
    CHECK(!active());
}

// W-1165: the test button stops a Mac's job partway: the printer's connection is
// cancelled, the Mac's ends with it, and the relay is free for the next job.
static void test_relay_stop(void)
{
    setup(40 * 1024, 0);
    CHECK_EQ_INT(pap_relay_stop(&relay), 0);       // nothing relayed: nothing to stop
    CHECK_EQ_INT(papc_open_multi(mc, &B_REG, 60000, T), 0);
    while (T < 60000 && p_job_n < 8192) step();
    CHECK(p_job_n >= 8192 && p_job_n < 40 * 1024);
    CHECK_EQ_INT(pap_relay_stop(&relay), 1);
    CHECK_EQ_INT(pap_relay_stop(&relay), 1);       // a second tap before the tick: the same stop
    run_until(T + 40000);
    CHECK(acts & PR_RELAY_DO_CANCEL);
    CHECK(acts & PR_RELAY_DO_ABORT_MAC);
    CHECK(!(acts & (PR_RELAY_DO_CLOSE | PR_RELAY_DO_FINISH)));
    CHECK_EQ_INT(bc_end, PAPC_END_CANCELED);
    CHECK(m_end >= 0 && m_end != PAPC_END_OK);     // the Mac hears its job did not print
    CHECK(p_job_n < 40 * 1024);
    CHECK_EQ_INT((int)relay.jobs, 1);              // a job, canceled
    CHECK_EQ_INT((int)relay.answered, 0);
    CHECK_EQ_INT(relay.gone, 0);
    CHECK_EQ_INT(done_seen, 1);
    CHECK(!active());
    CHECK(!node[BOARD_B].pap.open);
    CHECK(!node[PRN].pap.open);
    CHECK_EQ_INT(pap_relay_stop(&relay), 0);       // over: nothing left to stop

    // Stopped with the Mac's EOF in and the page's end still on the board: the printer's EOF then
    // answers the stop, not the job. The query before it was answered, and stays so.
    setup(600 + 12 * 1024, 300);
    m_jobs = 2;
    m_ends[0] = 600;
    m_ends[1] = 600 + 12 * 1024;
    CHECK_EQ_INT(papc_open_multi(mc, &B_REG, 60000, T), 0);
    while (T < 60000 && m_job_eofs < 1) step();
    p_hold = 1;
    while (T < 120000 && relay.jobs < 2) step();
    CHECK_EQ_INT(pap_relay_stop(&relay), 1);
    p_hold = 0;
    run_until(T + 20000);
    CHECK_EQ_INT(p_jobs, 2);                       // it got an EOF, and gave its own
    CHECK(p_job_n < 600 + 12 * 1024);
    CHECK_EQ_INT(bc_end, PAPC_END_CANCELED);
    CHECK_EQ_INT((int)relay.jobs, 2);
    CHECK_EQ_INT((int)relay.answered, 1);
    CHECK_EQ_INT(done_seen, 1);

    // Stopped while a closed Mac's last bytes wait on a printer out of paper: it ends there.
    setup(40 * 1024, 0);
    m_no_eof = 1;
    CHECK_EQ_INT(papc_open_multi(mc, &B_REG, 60000, T), 0);
    while (T < 60000 && p_job_n < 8192) step();
    p_hold = 1;
    run_until(T + 5000);
    papc_close(mc, T);
    run_until(T + 60000);
    CHECK(m_end == PAPC_END_OK && bc_end == -1);
    CHECK_EQ_INT(pap_relay_stop(&relay), 1);
    run_until(T + PAPC_CANCEL_WAIT_MS + 5000);
    CHECK_EQ_INT(bc_end, PAPC_END_CANCELED);
    CHECK_EQ_INT((int)relay.jobs, 1);
    CHECK_EQ_INT((int)relay.answered, 0);          // counted as canceled (main.c's laser_relay)
    CHECK_EQ_INT(done_seen, 1);
    CHECK(!active());

    // The next Mac's job goes through whole: the stop went with the last one.
    setup(20 * 1024, 0);
    CHECK_EQ_INT(papc_open(mc, &B_REG, 60000, T), 0);
    run_until(T + 120000);
    CHECK_EQ_INT(bc_end, PAPC_END_OK);
    CHECK_EQ_INT((int)p_job_n, 20 * 1024);
    CHECK(!(acts & PR_RELAY_DO_CANCEL));
}

// W-1095: the SE/30's driver closes as soon as its last EOF is out, before
// the printer's, with the document's tail still in the relay. A LaserWriter
// would have every byte by then and print it: the printer still gets the
// whole job and its EOF, and its connection closes normally.
static void test_relay_close_after_eof(void)
{
    setup(600 + 12 * 1024, 300);
    m_jobs = 2;
    m_ends[0] = 600;
    m_ends[1] = 600 + 12 * 1024;
    CHECK_EQ_INT(papc_open_multi(mc, &B_REG, 60000, T), 0);
    while (T < 60000 && m_job_eofs < 1) step();
    CHECK_EQ_INT(m_job_eofs, 1);                   // the query answered
    p_hold = 1;                                    // the printer slows; the relay fills
    while (T < 120000 && relay.jobs < 2) step();
    CHECK_EQ_INT((int)relay.jobs, 2);              // the document's EOF is in
    CHECK(p_job_n < 600 + 12 * 1024);              // and its tail still on the board
    papc_close(mc, T);                             // the Mac is done with it
    run_until(T + 2000);
    CHECK(!(acts & PR_RELAY_DO_CANCEL));
    p_hold = 0;
    run_until(T + 60000);
    CHECK(acts & PR_RELAY_DO_FINISH);
    CHECK(!(acts & (PR_RELAY_DO_CANCEL | PR_RELAY_DO_ABORT_MAC)));
    CHECK_EQ_INT(p_jobs, 2);
    CHECK_EQ_INT((int)p_job_n, 600 + 12 * 1024);
    CHECK(!memcmp(p_job, m_src, p_job_n));
    CHECK_EQ_INT(bc_end, PAPC_END_OK);
    CHECK_EQ_INT(m_end, PAPC_END_OK);
    CHECK_EQ_INT((int)relay.answered, 2);          // the last one too, for the counts
    CHECK_EQ_INT(done_seen, 1);
    CHECK(!active());
    CHECK(!node[PRN].pap.open);
}

static void test_relay_status(void)
{
    setup(1024, 0);
    papc_status(bc, &P_REG, T);                   // the board asks the printer, as laser.c does
    run_until(T + 1000);
    papc_status(mc, &B_REG, T);                   // the Mac asks the relayed name
    run_until(T + 1000);
    CHECK(!strcmp(m_status, "status: idle"));
}

static void test_relay_busy(void)
{
    setup(4096, 100);
    p_busy_left = 2;                               // the printer is busy twice
    CHECK_EQ_INT(papc_open(mc, &B_REG, 60000, T), 0);
    run_until(T + 3000);
    CHECK_EQ_INT(mc->phase, PAPC_OPENING);         // the Mac hears busy meanwhile
    run_until(T + 60000);
    CHECK(p_opens >= 3);
    CHECK_EQ_INT(m_end, PAPC_END_OK);
    CHECK_EQ_INT((int)p_job_n, 4096);
    CHECK_EQ_INT((int)m_out_n, 100);
    CHECK(!active());
}

static void test_relay_peer_closes(void)
{
    // The printer closes mid-job: the Mac's connection closes too.
    setup(40 * 1024, 0);
    CHECK_EQ_INT(papc_open(mc, &B_REG, 60000, T), 0);
    while (T < 60000 && p_job_n < 8192) step();
    CHECK(p_job_n >= 8192 && p_job_n < 40 * 1024);
    lt_node_pap_abort(&node[PRN], T);
    run_until(T + 10000);
    CHECK(bc_end == PAPC_END_DROPPED);
    CHECK(m_end == PAPC_END_DROPPED);
    CHECK(!node[BOARD_B].pap.open);
    CHECK(!active());
    CHECK_EQ_INT((int)relay.jobs, 1);              // failed, and not by the Mac
    CHECK_EQ_INT((int)relay.answered, 0);
    CHECK_EQ_INT(relay.gone, 0);

    // The Mac goes away mid-job: the printer's connection closes once the
    // board gives up on the Mac, and nothing is left in the relay.
    setup(40 * 1024, 0);
    CHECK_EQ_INT(papc_open(mc, &B_REG, 60000, T), 0);
    while (T < 60000 && p_job_n < 8192) step();
    papc_link_down(mc, T);
    lt_node_attach(&node[MAC], NULL);              // gone from the wire
    run_until(T + LT_PAP_CONN_TIMEOUT_MS + 40000);
    CHECK(!node[BOARD_B].pap.open);
    CHECK(!node[PRN].pap.open);
    CHECK(bc_end >= 0);
    CHECK(!active());
    CHECK_EQ_INT((int)pap_relay_mac_room(&relay), (int)sizeof m2p - 1);
}

int main(void)
{
    test_relay_bytes();
    test_relay_same_ids();
    test_relay_status();
    test_relay_busy();
    test_relay_peer_closes();
    test_relay_jobs();
    test_relay_close_no_eof();
    test_relay_printer_first();
    test_relay_done_then_next();
    test_relay_eof_as_mac_vanishes();
    test_relay_whose();
    test_relay_mac_vanishes();
    test_relay_tick_as_it_opens();
    test_relay_close_after_eof();
    test_relay_stop();
    TEST_END;
}
