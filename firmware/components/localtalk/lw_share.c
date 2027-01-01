// SPDX-License-Identifier: GPL-3.0-or-later
//
// A shared QuickDraw LaserWriter for Apple's own driver (W-1301): see lw_share.h.
#include "lw_share.h"
#include <stdio.h>
#include <string.h>

static void say(lw_share_t *s, const char *line)
{
    if (s->ops.log) s->ops.log(s->ops.ctx, line);
}

static int sock_index(uint8_t sock)
{
    const int i = (int)sock - LWS_SOCK(0);
    return i >= 0 && i < SWA_NAMES ? i : -1;
}

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}
static void put16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void put32(uint8_t *p, uint32_t v) { put16(p, v >> 16); put16(p + 2, v); }

// ------------------------------------------------------------- the job

static void job_over(lw_share_t *s, int ok, const char *how)
{
    if (s->job < 0) return;
    char line[48];
    s->job = -1;
    s->job_id = 0;
    snprintf(line, sizeof line, "shared LaserWriter: job %s", how);
    say(s, line);
    if (s->ops.job_end) s->ops.job_end(s->ops.ctx, ok);
}

// A connection is gone, by the engine's word or our own close of it.
static void gone(lw_share_t *s, int c, const char *how)
{
    memset(&s->conn[c], 0, sizeof s->conn[c]);
    if (c != s->job) return;
    // Why a job's Mac stopped: with its place past ours, bytes of its were lost for good.
    const adsp_conn_t *e = &s->adsp.c[c];
    const int32_t past = (int32_t)(e->far_seq - e->rx_seq);
    char line[128];
    snprintf(line, sizeof line, "shared LaserWriter: no data for %u ms; its Mac %d bytes past ours, asked again %u times",
             (unsigned)(s->now - s->heard), (int)(past > 0 ? past : 0), (unsigned)e->n_advised);
    say(s, line);
    job_over(s, 0, how);
}

static void drop(lw_share_t *s, int c, const char *how)
{
    adsp_close(&s->adsp, c, s->now);
    gone(s, c, how);
}

// ------------------------------------------------------------- answers

// As much of the answer as the engine takes now; the rest as the Mac acknowledges it. The driver
// waits for the end of the message, whatever length the answer gave.
static void flush(lw_share_t *s, int c)
{
    lws_conn_t *k = &s->conn[c];
    if (!k->open) return;
    if (k->out_at < k->out_n) {
        const uint8_t *p = k->out + k->out_at;
        const size_t n = (size_t)(k->out_n - k->out_at);
        if (k->fonts) k->out_at += (uint8_t)adsp_write(&s->adsp, c, p, n, s->now);
        else if (adsp_write_eom(&s->adsp, c, p, n, s->now)) k->out_at = k->out_n;
    }
    while (k->out_at == k->out_n && k->fonts_at < k->fonts) {
        uint8_t b[128];                     // -1, not here; and the script it was asked with
        size_t n = 0, room = adsp_tx_free(&s->adsp, c);
        uint16_t at = k->fonts_at;
        while (n + 4 <= sizeof b && n + 4 < room && at < k->fonts) {
            put16(b + n, 0xFFFF);
            put16(b + n + 2, at < LWS_FONTS ? k->script[at] : 0);
            n += 4;
            at++;
        }
        if (!n) break;
        if (at == k->fonts ? !adsp_write_eom(&s->adsp, c, b, n, s->now)
                           : adsp_write(&s->adsp, c, b, n, s->now) != n) break;
        k->fonts_at = at;
    }
    if (k->bye && k->out_at == k->out_n && k->fonts_at == k->fonts && adsp_tx_idle(&s->adsp, c))
        drop(s, c, "cut short");
}

static int answering(const lws_conn_t *k) { return k->out_at < k->out_n || k->fonts_at < k->fonts; }

// Start an answer: `more` bytes of body, which go in at the pointer it returns.
static uint8_t *answer(lws_conn_t *k, int result, uint32_t more)
{
    k->out[0] = (uint8_t)(k->hdr[0] + 1);
    k->out[1] = 0;
    memcpy(k->out + 2, k->hdr + 2, 4);
    put32(k->out + 6, more);
    put16(k->out + 10, (uint32_t)result);
    k->out_n = (uint8_t)(12 + (more <= sizeof k->out - 12 ? more : 0));
    k->out_at = 0;
    k->fonts = k->fonts_at = 0;
    return k->out + 12;
}

// ------------------------------------------------------------- requests

// Of a request's body, how much comes before the bytes its own last long counts; 0 for one that
// is only its body. The header's length counts those bytes for some and not for others.
static int fixed_part(uint8_t cmd)
{
    return cmd == LWS_HAVE_FONTS || cmd == LWS_FILE ? 10 : cmd == LWS_SEND_RESOURCE ? 16 : 0;
}

// The fixed part is in; bytes that belong to it follow, if any.
static void tail_begin(lw_share_t *s, int c)
{
    lws_conn_t *k = &s->conn[c];
    k->font = 0;
    k->font_got = k->font_len = 0;
    if (k->hdr[0] == LWS_FILE && c == s->job && get32(k->body) == (uint32_t)(0x2000 + c)) {
        const int which = k->body[4] == 1;
        s->filed &= (uint8_t)~(1 << which);
        if (s->ops.job_file) s->ops.job_file(s->ops.ctx, which, k->tail_len);
    }
}

static void tail_data(lw_share_t *s, int c, const uint8_t *d, size_t n)
{
    lws_conn_t *k = &s->conn[c];
    if (k->hdr[0] == LWS_FILE) {
        if (c == s->job && s->ops.job_data) s->ops.job_data(s->ops.ctx, d, n);
        return;
    }
    if (k->hdr[0] != LWS_HAVE_FONTS) return;
    // Each font: its script, then its name, a Pascal string made up to an even length. The names
    // are the Mac's own business.
    for (size_t i = 0; i < n; i++) {
        if (k->font_got < 2) {
            if (k->font < LWS_FONTS)
                k->script[k->font] = (uint16_t)(k->script[k->font] << 8 | d[i]);
            k->font_got++;
        } else if (k->font_got == 2) {
            k->font_len = (uint8_t)(d[i] | 1);     // the length byte makes it even
            k->font_got = 3;
        } else if (!--k->font_len) {
            k->font++;
            k->font_got = 0;
        }
    }
}

// Take the printer for this Mac and tell it so; 0 while something else has it. The driver calls a
// busy answer a printer it can't talk to and gives the page up, so it is given none.
static int job_try(lw_share_t *s, int c)
{
    lws_conn_t *k = &s->conn[c];
    if (s->job >= 0 || !s->names[k->name].id || !s->ops.job_begin ||
        s->ops.job_begin(s->ops.ctx, s->names[k->name].id, adsp_peer(&s->adsp, c))) return 0;
    s->job = (int8_t)c;
    s->heard = s->now;
    s->job_id = s->names[k->name].id;
    s->filed = s->failed = 0;
    k->waits = 0;
    put32(answer(k, LWS_OK, 4), 0x2000u + (uint32_t)c);
    return 1;
}

static void request(lw_share_t *s, int c)
{
    lws_conn_t *k = &s->conn[c];
    const uint8_t *b = k->body;
    uint8_t *o;
    char line[64];
    switch (k->hdr[0]) {
    case LWS_HELLO:                         // version 1.0, a session, no password
        o = answer(k, LWS_OK, 8);
        put16(o, 0x0100);
        put32(o + 2, 0x1000u + (uint32_t)c);
        o[6] = o[7] = 0;
        break;
    case LWS_BYE:
        answer(k, LWS_OK, 0);
        k->bye = 1;
        break;
    case LWS_PASSWORD:
        answer(k, LWS_OK, 0);
        break;
    case LWS_GESTALT: {                     // Color QuickDraw, or the driver offers no grays
        const int qd = k->body_got >= 8 && !memcmp(b + 4, "qd  ", 4);
        put32(answer(k, qd ? LWS_OK : LWS_E_GESTALT, 4), qd ? 0x0230 : 0);
        break;
    }
    case LWS_HAVE_FONTS: {
        const uint16_t n = (uint16_t)(b[4] << 8 | b[5]);
        answer(k, LWS_OK, 4u * n);
        k->out_n = 12;
        k->fonts = n;
        break;
    }
    case LWS_RESOURCE:
        answer(k, LWS_E_NO_RES, 0);
        break;
    case LWS_NEW_ID:
        put32(answer(k, LWS_OK, 4), s->next_id);
        if (++s->next_id < LWS_FIRST_ID) s->next_id = LWS_FIRST_ID;
        break;
    case LWS_JOB:                           // answered once the printer is free
        if (!job_try(s, c)) {
            k->waits = 1;
            k->asked = s->now;
            say(s, "shared LaserWriter: a Mac waits for the printer");
        }
        break;
    case LWS_FILE:
        if (c != s->job || get32(b) != 0x2000u + (uint32_t)c) { answer(k, LWS_E_PARAM, 0); break; }
        if (s->ops.job_filed && s->ops.job_filed(s->ops.ctx)) {
            s->failed = 1;
            snprintf(line, sizeof line, "shared LaserWriter: no room for %u bytes", (unsigned)k->tail_len);
            say(s, line);
            answer(k, LWS_E_MEM, 0);
            break;
        }
        s->filed |= (uint8_t)(1 << (b[4] == 1));
        answer(k, LWS_OK, 0);
        break;
    case LWS_JOB_END: {
        if (c != s->job) { answer(k, LWS_E_PARAM, 0); break; }
        const int ok = (s->filed & 1) && !s->failed;
        answer(k, ok ? LWS_OK : s->failed ? LWS_E_MEM : LWS_E_PARAM, 0);
        job_over(s, ok, ok ? "is in" : "not kept");
        break;
    }
    case LWS_SEND_RESOURCE:                 // never seen; its bytes were let go
    default:
        snprintf(line, sizeof line, "shared LaserWriter: request %02X not known", k->hdr[0]);
        say(s, line);
        answer(k, LWS_E_PARAM, 0);
        break;
    }
    k->got = k->body_got = k->fixed = 0;
    k->tail = k->tail_len = 0;
}

static void e_data(void *ctx, int c, const uint8_t *d, size_t n, int eom)
{
    lw_share_t *s = ctx;
    lws_conn_t *k = &s->conn[c];
    (void)eom;                              // its requests say how long they are
    if (c == s->job) s->heard = s->now;
    while (n && k->open) {
        // The driver waits for each answer. One that doesn't is not the driver.
        if (answering(k) || k->bye || k->waits) { drop(s, c, "cut short"); return; }
        if (k->got < sizeof k->hdr) {
            k->hdr[k->got++] = *d++;
            n--;
            if (k->got < sizeof k->hdr) continue;
            const uint32_t len = get32(k->hdr + 6);
            const int f = fixed_part(k->hdr[0]);
            k->body_got = 0;
            if (f) k->fixed = (uint8_t)f;
            else {                          // a body longer than any known: its start is kept
                k->fixed = (uint8_t)(len < sizeof k->body ? len : sizeof k->body);
                k->tail = k->tail_len = len - k->fixed;
            }
            memset(k->body, 0, sizeof k->body);
            memset(k->script, 0, sizeof k->script);
            if (!k->fixed) request(s, c);
        } else if (k->body_got < k->fixed) {
            k->body[k->body_got++] = *d++;
            n--;
            if (k->body_got < k->fixed) continue;
            if (fixed_part(k->hdr[0])) k->tail = k->tail_len = get32(k->body + k->fixed - 4);
            tail_begin(s, c);
            if (!k->tail) request(s, c);
        } else {
            const size_t t = n < k->tail ? n : k->tail;
            tail_data(s, c, d, t);
            d += t;
            n -= t;
            k->tail -= (uint32_t)t;
            if (!k->tail) request(s, c);
        }
        flush(s, c);
    }
}

// ------------------------------------------------------------- the engine's other calls

static void e_send(void *ctx, const lt_route_t *to, uint8_t src_sock, const uint8_t *p, size_t n)
{
    lw_share_t *s = ctx;
    if (s->ops.send) s->ops.send(s->ops.ctx, to, src_sock, p, n);
}

static int e_accept(void *ctx, uint8_t local_sock, const lt_route_t *from)
{
    lw_share_t *s = ctx;
    const int i = sock_index(local_sock);
    (void)from;
    return i >= 0 && s->names[i].id;
}

static void e_opened(void *ctx, int c)
{
    lw_share_t *s = ctx;
    memset(&s->conn[c], 0, sizeof s->conn[c]);
    s->conn[c].open = 1;
    s->conn[c].name = (uint8_t)sock_index(adsp_sock(&s->adsp, c));
}

static void e_closed(void *ctx, int c, adsp_end_t why)
{
    (void)why;
    gone(ctx, c, "cut short");
}

static void e_attention(void *ctx, int c, uint16_t code, const uint8_t *body, size_t n)
{
    (void)ctx; (void)c; (void)code; (void)body; (void)n;
}

static size_t e_room(void *ctx, int c)
{
    (void)ctx; (void)c;
    return LWS_WINDOW;                      // everything is taken as it comes
}

// ------------------------------------------------------------- the owner's calls

void lws_init(lw_share_t *s, const lws_ops_t *ops, uint32_t seed)
{
    const adsp_ops_t e = { s, e_send, e_accept, e_opened, e_closed, e_attention, e_data, e_room };
    memset(s, 0, sizeof *s);
    s->ops = *ops;
    s->job = -1;
    s->next_id = LWS_FIRST_ID;
    adsp_init(&s->adsp, &e, seed);
}

void lws_reset(lw_share_t *s)
{
    adsp_reset(&s->adsp);
    memset(s->conn, 0, sizeof s->conn);
    job_over(s, 0, "stopped");
}

void lws_offer(lw_share_t *s, const swa_name_t *names, int n, uint64_t now)
{
    swa_name_t nw[SWA_NAMES];
    uint8_t placed[SWA_NAMES] = { 0 };
    s->now = now;
    memset(nw, 0, sizeof nw);
    if (!names || n < 0) n = 0;
    if (n > SWA_NAMES) n = SWA_NAMES;
    // First those here already, each where it is; then the new ones in what is left.
    for (int pass = 0; pass < 2; pass++)
        for (int k = 0; k < n; k++)
            for (int i = 0; names[k].id && !placed[k] && i < SWA_NAMES; i++)
                if (!nw[i].id && (pass || s->names[i].id == names[k].id)) {
                    nw[i] = names[k];
                    placed[k] = 1;
                }
    for (int i = 0; i < SWA_NAMES; i++) {
        if (nw[i].id != s->names[i].id)
            for (int c = 0; c < ADSP_CONNS; c++)
                if (s->conn[c].open && s->conn[c].name == i) drop(s, c, "withdrawn");
        s->names[i] = nw[i];
    }
}

int lws_lookup(const lw_share_t *s, const nbp_tuple_t *q, int from, swa_name_t const **hit)
{
    for (int i = from < 0 ? 0 : from; i < SWA_NAMES; i++) {
        const swa_name_t *nm = &s->names[i];
        if (!nm->id || !nbp_match(q->obj, nm->obj) || !nbp_match(q->type, nm->type)) continue;
        if (hit) *hit = nm;
        return i;
    }
    return -1;
}

void lws_rx(lw_share_t *s, const ddp_t *d, uint64_t now)
{
    if (d->type != DDP_ADSP || sock_index(d->dst.sock) < 0) return;
    const lt_route_t from = { d->src, d->llap_src, d->is_long };
    s->now = now;
    adsp_rx(&s->adsp, d->dst.sock, &from, d->data, d->len, now);
    for (int c = 0; c < ADSP_CONNS; c++) flush(s, c);
}

void lws_tick(lw_share_t *s, uint64_t now)
{
    s->now = now;
    adsp_tick(&s->adsp, now);
    for (int c = 0; c < ADSP_CONNS; c++) {
        lws_conn_t *k = &s->conn[c];
        if (!k->open || !k->waits || now - k->asked < LWS_RETRY_MS) continue;
        k->asked = now;
        job_try(s, c);
    }
    for (int c = 0; c < ADSP_CONNS; c++) flush(s, c);
    if (s->job >= 0 && now - s->heard >= LWS_QUIET_MS) drop(s, s->job, "cut short");
}

void lws_stop(lw_share_t *s, uint64_t now)
{
    s->now = now;
    if (s->job >= 0) drop(s, s->job, "stopped");
}

int lws_job(const lw_share_t *s) { return s->job >= 0; }
