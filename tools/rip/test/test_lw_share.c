// SPDX-License-Identifier: GPL-3.0-or-later
//
// The shared LaserWriter (W-1301), driven with a fake clock by a Mac made of a second ADSP
// engine: the requests Apple's driver was seen to send, in its order, one waiting on the last's
// answer. The wire between them can lose packets.
#include "test_util.h"
#include "lw_share.h"
#include <stdlib.h>

#define US LWS_SOCK(0)
static const lt_route_t MAC = { { 0, 20, 0xE0 }, 20, 0 }, BOARD = { { 0, 77, US }, 77, 0 };

// ------------------------------------------------------------- the wire

typedef struct { int to_mac; uint8_t sock; size_t n; uint8_t p[ADSP_HDR + ADSP_MAX_DATA]; } pkt_t;
#define QUEUE 256
static pkt_t       q[QUEUE];
static int         q_in, q_out, lose, passed;
static int         no_timer;               // the Mac sends nothing again but what it is asked for
static lw_share_t *S;
static adsp_t     *M;
static uint64_t    T;

static void put(int to_mac, uint8_t sock, const uint8_t *p, size_t n)
{
    if (lose && ++passed % lose == 0) return;
    CHECK(q_in - q_out < QUEUE && n <= sizeof q[0].p);
    pkt_t *k = &q[q_in++ % QUEUE];
    k->to_mac = to_mac;
    k->sock = sock;
    k->n = n;
    memcpy(k->p, p, n);
}

// ------------------------------------------------------------- the board

static int      busy, begun, ended, end_ok, no_room, begun_id;
static uint32_t file_len[2], file_got[2], file_sum[2];
static int      file_at;
static char     last_log[80];

static void b_send(void *c, const lt_route_t *to, uint8_t s, const uint8_t *p, size_t n)
{
    (void)c; (void)s;
    put(1, to->addr.sock, p, n);
}
static void b_log(void *c, const char *l) { (void)c; snprintf(last_log, sizeof last_log, "%s", l); }
static lt_route_t begun_for;
static int  b_begin(void *c, uint8_t id, const lt_route_t *from)
{
    (void)c;
    if (busy) return 1;
    begun_for = *from;
    begun++;
    begun_id = id;
    memset(file_got, 0, sizeof file_got);
    memset(file_sum, 0, sizeof file_sum);
    return 0;
}
static void b_file(void *c, int w, uint32_t n) { (void)c; file_at = w; file_len[w] = n; file_got[w] = file_sum[w] = 0; }
static void b_data(void *c, const uint8_t *d, size_t n)
{
    (void)c;
    file_got[file_at] += (uint32_t)n;
    while (n--) file_sum[file_at] = file_sum[file_at] * 31 + *d++;
}
static int  b_filed(void *c) { (void)c; return no_room; }
static void b_end(void *c, int ok) { (void)c; ended++; end_ok = ok; }

// ------------------------------------------------------------- the Mac

static uint8_t ans[8192];
static size_t  ans_n;
static int     ans_done, closed, up;

static void m_send(void *c, const lt_route_t *to, uint8_t s, const uint8_t *p, size_t n)
{
    (void)c; (void)s;
    put(0, to->addr.sock, p, n);
}
static void   m_opened(void *c, int i) { (void)c; (void)i; up = 1; }
static void   m_closed(void *c, int i, adsp_end_t w) { (void)c; (void)i; (void)w; closed = 1; }
static void   m_data(void *c, int i, const uint8_t *d, size_t n, int eom)
{
    (void)c; (void)i;
    CHECK(!ans_done);                       // one message for each request, no more
    if (ans_n + n <= sizeof ans) memcpy(ans + ans_n, d, n);
    ans_n += n;
    if (eom) ans_done = 1;
}
static size_t m_room(void *c, int i) { (void)c; (void)i; return 1024; }

static void step(uint64_t ms)
{
    T += ms;
    while (q_out < q_in) {
        const pkt_t *k = &q[q_out++ % QUEUE];
        if (k->to_mac) adsp_rx(M, k->sock, &BOARD, k->p, k->n, T);
        else {
            ddp_t d;
            memset(&d, 0, sizeof d);
            d.src = MAC.addr;
            d.llap_src = 20;
            d.dst.node = 77;
            d.dst.sock = k->sock;
            d.type = DDP_ADSP;
            d.data = k->p;
            d.len = k->n;
            lws_rx(S, &d, T);
        }
    }
    for (int i = 0; no_timer && i < ADSP_CONNS; i++) M->c[i].tx_at = T;
    adsp_tick(M, T);
    lws_tick(S, T);
}

static int mac_open(void)
{
    closed = up = 0;
    const int c = adsp_open(M, 0xE0, &BOARD, T);
    for (int i = 0; i < 100 && !up; i++) step(100);
    return up ? c : -1;
}

static void ask(int c, uint8_t cmd, uint32_t id, uint32_t len, const uint8_t *b, size_t n)
{
    uint8_t h[10] = { cmd, 0xA7, (uint8_t)(id >> 24), (uint8_t)(id >> 16), (uint8_t)(id >> 8), (uint8_t)id,
                      (uint8_t)(len >> 24), (uint8_t)(len >> 16), (uint8_t)(len >> 8), (uint8_t)len };
    ans_n = 0;
    ans_done = 0;
    size_t at = 0;
    while (at < sizeof h) { at += adsp_write(M, c, h + at, sizeof h - at, T); if (at < sizeof h) step(20); }
    for (at = 0; at < n && !closed; ) {
        const size_t w = adsp_write(M, c, b + at, n - at, T);
        at += w;
        if (!w) step(20);
    }
}

static int answered(int ticks) { for (int i = 0; i < ticks && !ans_done && !closed; i++) step(50); return ans_done; }

static uint32_t g32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static int result(void) { return (int16_t)(ans[10] << 8 | ans[11]); }

// The answer's own head: the command + 1, the ID asked with, and a true length.
static void check_head(uint8_t cmd, uint32_t id)
{
    CHECK_EQ_INT(ans[0], cmd + 1);
    CHECK_EQ_INT(ans[1], 0);
    CHECK_EQ_INT(g32(ans + 2), id);
    CHECK_EQ_INT(g32(ans + 6) + 12, ans_n);
}

static void setup(void)
{
    const lws_ops_t o = { .send = b_send, .log = b_log, .job_begin = b_begin, .job_file = b_file,
                          .job_data = b_data, .job_filed = b_filed, .job_end = b_end };
    const adsp_ops_t m = { NULL, m_send, NULL, m_opened, m_closed, NULL, m_data, m_room };
    q_in = q_out = lose = passed = no_timer = 0;
    busy = begun = ended = end_ok = no_room = 0;
    T = 1000000;
    lws_init(S, &o, 7);
    adsp_init(M, &m, 100);
    swa_name_t nm = { .id = 5 };
    nbp_name(nm.obj, "Laser");
    nbp_name(nm.type, LWS_TYPE);
    lws_offer(S, &nm, 1, T);
}

static uint32_t job_id;
static const uint8_t SESSION[4] = { 0, 0, 0x10, 0 };

static int start_job(int c)
{
    ask(c, LWS_JOB, 6, 4, SESSION, 4);
    if (!answered(600)) return 0;
    check_head(LWS_JOB, 6);
    job_id = g32(ans + 12);
    return result() == 0;
}

static int send_file(int c, int which, uint32_t len)
{
    uint8_t *b = malloc(10 + len);
    uint32_t sum = 0;
    for (int i = 0; i < 4; i++) b[i] = (uint8_t)(job_id >> (24 - 8 * i));
    b[4] = (uint8_t)which;
    b[5] = 0x22;
    for (int i = 0; i < 4; i++) b[6 + i] = (uint8_t)(len >> (24 - 8 * i));
    for (uint32_t i = 0; i < len; i++) { b[10 + i] = (uint8_t)(i * 7 + (i >> 8)); sum = sum * 31 + b[10 + i]; }
    ask(c, LWS_FILE, 7, 10 + len, b, 10 + len);
    free(b);
    if (!answered(2000)) return -999;
    check_head(LWS_FILE, 7);
    CHECK_EQ_INT(file_len[which], len);
    CHECK_EQ_INT(file_got[which], len);
    CHECK_EQ_INT(file_sum[which], sum);
    return result();
}

static int end_job(int c)
{
    uint8_t b[6] = { (uint8_t)(job_id >> 24), (uint8_t)(job_id >> 16), (uint8_t)(job_id >> 8), (uint8_t)job_id, 1, 0x90 };
    ask(c, LWS_JOB_END, 9, 6, b, 6);
    return answered(200) ? result() : -999;
}

// ------------------------------------------------------------- tests

static void test_questions(void)
{
    setup();
    const int c = mac_open();
    CHECK(c >= 0);
    ask(c, LWS_HELLO, 0, 0, NULL, 0);
    CHECK(answered(10));
    check_head(LWS_HELLO, 0);
    CHECK_EQ_INT(ans_n, 20);
    CHECK(!memcmp(ans + 10, "\0\0\1\0", 4));
    CHECK_EQ_INT(ans[18], 0);                                   // no password

    ask(c, LWS_GESTALT, 1, 8, (const uint8_t *)"\0\0\x10\0qd  ", 8);
    CHECK(answered(10));
    check_head(LWS_GESTALT, 1);
    CHECK_EQ_INT(result(), 0);
    CHECK_EQ_INT(g32(ans + 12), 0x0230);
    ask(c, LWS_GESTALT, 2, 8, (const uint8_t *)"\0\0\x10\0sysv", 8);
    CHECK(answered(10));
    CHECK_EQ_INT(result(), LWS_E_GESTALT);

    // Apple's own data is not here, and the driver prints without it.
    ask(c, LWS_RESOURCE, 3, 10, (const uint8_t *)"\0\0\x10\0ENGC\0\1", 10);
    CHECK(answered(10));
    check_head(LWS_RESOURCE, 3);
    CHECK_EQ_INT(result(), LWS_E_NO_RES);

    // An ID for each font sent, none twice.
    ask(c, LWS_NEW_ID, 4, 8, (const uint8_t *)"\0\0\x10\0FOND", 8);
    CHECK(answered(10));
    const uint32_t first = g32(ans + 12);
    ask(c, LWS_NEW_ID, 5, 8, (const uint8_t *)"\0\0\x10\0FOND", 8);
    CHECK(answered(10));
    CHECK_EQ_INT(g32(ans + 12), first + 1);

    ask(c, 0x40, 6, 4, SESSION, 4);                             // one nobody has seen
    CHECK(answered(10));
    CHECK_EQ_INT(result(), LWS_E_PARAM);

    ask(c, LWS_BYE, 7, 4, SESSION, 4);
    CHECK(answered(10));
    check_head(LWS_BYE, 7);
    for (int i = 0; i < 20 && !closed; i++) step(50);
    CHECK(closed);
    CHECK_EQ_INT(begun, 0);
    CHECK_EQ_INT(ended, 0);
}

// Every font is said to be missing, each with the script it was asked with, so the driver sends
// what it uses. Names of every length, the header's length leaving them out as the driver's does.
static void test_fonts(void)
{
    static uint8_t b[10 + 600 * 260];
    static const int counts[] = { 1, 10, 31, 200, 600 };
    for (int l = 0; l < 2; l++)
        for (size_t t = 0; t < sizeof counts / sizeof *counts; t++) {
            setup();
            lose = l ? 9 : 0;
            const int c = mac_open(), n = counts[t];
            CHECK(c >= 0);
            size_t o = 10;
            for (int i = 0; i < n; i++) {
                const int len = n > 200 ? i % 9 : i * 13 % 256;
                b[o++] = (uint8_t)(i >> 8);
                b[o++] = (uint8_t)i;
                b[o++] = (uint8_t)len;
                memset(b + o, 'a', (size_t)len);
                o += (size_t)len;
                if (!(len & 1)) b[o++] = 0xB8;
            }
            memcpy(b, SESSION, 4);
            b[4] = (uint8_t)(n >> 8); b[5] = (uint8_t)n;
            for (int i = 0; i < 4; i++) b[6 + i] = (uint8_t)((o - 10) >> (24 - 8 * i));
            ask(c, LWS_HAVE_FONTS, 2, 10, b, o);
            CHECK(answered(4000));
            check_head(LWS_HAVE_FONTS, 2);
            CHECK_EQ_INT(ans_n, 12 + 4 * n);
            int bad = 0;
            for (int i = 0; i < n; i++) {
                const uint32_t v = g32(ans + 12 + 4 * i);
                bad += v != (0xFFFF0000u | (uint32_t)(i < LWS_FONTS ? i : 0));
            }
            CHECK_EQ_INT(bad, 0);
            ask(c, LWS_NEW_ID, 3, 8, (const uint8_t *)"\0\0\x10\0FOND", 8);     // still in step
            CHECK(answered(2000));
            check_head(LWS_NEW_ID, 3);
        }
}

static void test_job(void)
{
    static const int losses[] = { 0, 50, 7, 50 };
    for (int l = 0; l < 4; l++) {
        setup();
        lose = losses[l];
        no_timer = l == 3;
        const int c = mac_open();
        CHECK(c >= 0 && start_job(c));
        CHECK_EQ_INT(begun_id, 5);
        CHECK(lws_job(S));
        CHECK_EQ_INT(send_file(c, 0, 1300), 0);
        CHECK_EQ_INT(send_file(c, 1, 40000), 0);
        CHECK_EQ_INT(ended, 0);
        CHECK_EQ_INT(end_job(c), 0);
        CHECK_EQ_INT(ended, 1);
        CHECK_EQ_INT(end_ok, 1);
        CHECK(!lws_job(S));
        CHECK(c >= 0 && start_job(c));                          // and another on the same connection
        CHECK_EQ_INT(send_file(c, 0, 0), 0);                    // an empty file is a file
        CHECK_EQ_INT(end_job(c), 0);
        CHECK_EQ_INT(begun, 2);
        CHECK_EQ_INT(ended, 2);
    }
}

// A busy printer keeps the Mac waiting, however long, and then takes its job.
static void test_waits(void)
{
    setup();
    busy = 1;
    const int c = mac_open();
    ask(c, LWS_JOB, 6, 4, SESSION, 4);
    CHECK(!answered(20 * 60 * 10));                             // ten minutes
    CHECK(!closed);
    CHECK_EQ_INT(begun, 0);
    busy = 0;
    CHECK(answered(20));
    CHECK_EQ_INT(result(), 0);
    CHECK_EQ_INT(begun, 1);
    // For the Mac that waited, not whoever was heard last.
    CHECK(begun_for.addr.node == MAC.addr.node && begun_for.via == MAC.via);
    job_id = g32(ans + 12);
    CHECK_EQ_INT(send_file(c, 0, 50), 0);
    CHECK_EQ_INT(end_job(c), 0);
    CHECK_EQ_INT(end_ok, 1);

    // One that gives up while it waits takes nothing.
    busy = 1;
    ask(c, LWS_JOB, 6, 4, SESSION, 4);
    CHECK(!answered(20));
    adsp_close(M, c, T);
    step(50);
    busy = 0;
    for (int i = 0; i < 100; i++) step(50);
    CHECK_EQ_INT(begun, 1);
}

static void test_cut_short(void)
{
    for (int how = 0; how < 6; how++) {
        setup();
        const int c = mac_open();
        CHECK(start_job(c));
        CHECK_EQ_INT(send_file(c, 0, 900), 0);
        uint8_t b[210] = { 0, 0, 0x20, 0, 1, 0, 0, 0, 4, 0 };   // 1,024 bytes said, 200 sent
        for (int i = 0; i < 4; i++) b[i] = (uint8_t)(job_id >> (24 - 8 * i));
        ask(c, LWS_FILE, 8, 1034, b, sizeof b);
        step(50);
        CHECK_EQ_INT(file_got[1], 200);
        switch (how) {
        case 0: adsp_close(M, c, T); step(50); break;           // the person cancelled
        case 1: adsp_reset(M); for (int i = 0; i < 400; i++) step(100); break;     // the Mac went
        case 2: lws_stop(S, T); break;                          // Cancel, or the test button
        case 3: lws_reset(S); break;                            // our address changed
        case 4: lws_offer(S, NULL, 0, T); break;                // the printer is no longer shared
        case 5: for (int i = 0; i < 1300; i++) step(100); break;    // there, and sends nothing more
        }
        CHECK_EQ_INT(ended, 1);
        CHECK_EQ_INT(end_ok, 0);
        CHECK(!lws_job(S));
        for (int i = 0; i < 200; i++) step(100);
        CHECK_EQ_INT(ended, 1);
    }
}

static void test_not_kept(void)
{
    setup();
    int c = mac_open();
    CHECK(start_job(c));
    CHECK_EQ_INT(send_file(c, 0, 900), 0);
    no_room = 1;
    CHECK_EQ_INT(send_file(c, 1, 9000), LWS_E_MEM);
    CHECK_EQ_INT(end_job(c), LWS_E_MEM);
    CHECK_EQ_INT(ended, 1);
    CHECK_EQ_INT(end_ok, 0);

    no_room = 0;                                                // a job with no pages in it
    CHECK(start_job(c));
    CHECK_EQ_INT(end_job(c), LWS_E_PARAM);
    CHECK_EQ_INT(ended, 2);
    CHECK_EQ_INT(end_ok, 0);

    CHECK_EQ_INT(end_job(c), LWS_E_PARAM);                      // and an end to none
    CHECK_EQ_INT(ended, 2);
}

// Noise at the socket: nothing it says may hang, crash or leave a job behind.
static void test_noise(void)
{
    uint32_t x = 12345;
    for (int t = 0; t < 300; t++) {
        setup();
        const int c = mac_open();
        uint8_t b[300];
        for (int k = 0; k < 6 && !closed; k++) {
            for (size_t i = 0; i < sizeof b; i++) { x = x * 1103515245u + 12345u; b[i] = (uint8_t)(x >> 16); }
            if (k & 1) { b[0] &= 0x1E; memset(b + 6, 0, 3); }
            ans_n = 0;
            ans_done = 0;
            adsp_write(M, c, b, 1 + b[11], T);
            step(50);
        }
        ans_done = 0;
        lws_reset(S);
        CHECK_EQ_INT(begun, ended);
    }
}

static void test_names(void)
{
    setup();
    nbp_tuple_t t;
    memset(&t, 0, sizeof t);
    nbp_name(t.obj, "=");
    nbp_name(t.type, LWS_TYPE);
    const swa_name_t *nm;
    CHECK_EQ_INT(lws_lookup(S, &t, 0, &nm), 0);
    CHECK_EQ_INT(nm->id, 5);
    CHECK_EQ_INT(lws_lookup(S, &t, 1, &nm), -1);
    nbp_name(t.type, "ImageWriter");
    CHECK_EQ_INT(lws_lookup(S, &t, 0, &nm), -1);
    lws_offer(S, NULL, 0, T);
    nbp_name(t.type, LWS_TYPE);
    CHECK_EQ_INT(lws_lookup(S, &t, 0, &nm), -1);
    CHECK_EQ_INT(mac_open(), -1);                               // and nothing answers there
}

int main(void)
{
    S = malloc(sizeof *S);
    M = malloc(sizeof *M);
    test_questions();
    test_fonts();
    test_job();
    test_waits();
    test_cut_short();
    test_not_kept();
    test_noise();
    test_names();
    free(S);
    free(M);
    TEST_END;
}
