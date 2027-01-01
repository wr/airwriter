// SPDX-License-Identifier: GPL-3.0-or-later
// A job's two files into one buffer, repeated resources left out. See include/qdpict.h.
//
// A resource file is a 256-byte head, the resources (a u32 length and the bytes, each), then a
// map that says where each is. One that is the same as one already kept is told from it as it
// comes, a byte at a time, so it takes no room even for a moment. An outline font is cut down
// once it is in (qdp_slim.c), so a repeat of one is told by its length and sum, and dropped then.
// The map is put right at the end.
#include "qdp_int.h"

enum { N_SAME = sizeof ((qdp_recv_t *)0)->same / sizeof ((qdp_recv_t *)0)->same[0] };

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
}

void qdp_recv_init(qdp_recv_t *r, uint8_t *buf, size_t cap)
{
    memset(r, 0, sizeof *r);
    r->buf = buf;
    r->cap = cap;
    r->which = -1;
}

void qdp_recv_begin(qdp_recv_t *r, int which, uint32_t len)
{
    r->which = which == 1;
    r->want = len;
    r->got = 0;
    r->data_off = r->map_off = 0;
    r->plain = which != 1;
    r->left = r->res_len = r->res_got = r->res_at = 0;
    r->len_got = 0;
    r->cand = 0;
    r->dropped = 0;
    r->n_same = r->n_slim = 0;
    r->slimmed = 0;
    r->have[r->which] = 0;
    r->used += r->used & 1;
    r->at[r->which] = r->used;
    if (which != 1) {
        r->state = 0;
        r->scan = r->used;
        r->grayed = 0;
    }
}

static void keep(qdp_recv_t *r, const uint8_t *d, size_t n)
{
    if (r->full || r->used > r->cap || n > r->cap - r->used) { r->full = 1; return; }
    memcpy(r->buf + r->used, d, n);
    r->used += n;
}

// The next resource kept at or after `from` that is `len` long and starts with the `n` bytes at
// `d`: where its bytes are, or 0. The kept ones run from the file's data to `end`.
static size_t alike(const qdp_recv_t *r, size_t from, size_t end, uint32_t len, const uint8_t *d, size_t n)
{
    const qdp_buf_t b = { r->buf, end };
    while (from + 4 <= end) {
        const uint32_t l = qb32(b, from);
        if (l > end - from - 4) break;
        if (l == len && !memcmp(r->buf + from + 4, d, n)) return from + 4;
        from += 4 + (size_t)l;
    }
    return 0;
}

// The resource coming in is not the one at cand after all, at the byte `c`: another that has all
// of it so far, or it is kept, from its length on.
static void unlike(qdp_recv_t *r, uint8_t c)
{
    size_t next = r->cand + r->res_len;
    while ((next = alike(r, next, r->used, r->res_len, r->buf + r->cand, r->res_got))) {
        if (r->buf[next + r->res_got] == c) { r->cand = next; return; }
        next += r->res_len;
    }
    const size_t from = r->cand;
    r->cand = 0;
    uint8_t l[4];
    put32(l, r->res_len);
    keep(r, l, 4);
    keep(r, r->buf + from, r->res_got);
}

// The resource just in is at `as` of those kept, and took `less` bytes fewer than were sent.
static void note(qdp_recv_t *r, uint32_t as, uint32_t less)
{
    r->same[r->n_same].at = r->res_at;
    r->same[r->n_same].as = as;
    r->same[r->n_same].before = r->dropped;
    r->n_same++;
    r->dropped += less;
}

// The one just kept, if it is a font with something to cut: the same one cut down before, or cut
// down now.
static void slim(qdp_recv_t *r)
{
    enum { N_SLIM = sizeof r->slim / sizeof r->slim[0] };
    if (r->full || r->res_len < 64 || r->n_same >= N_SAME || r->n_slim >= N_SLIM) return;
    uint8_t *d = r->buf + r->used - r->res_len;
    const qdp_buf_t b = { d, r->res_len };
    if (qb32(b, 0) != 0x00010000 && qb32(b, 0) != 0x74727565) return;
    uint64_t sum = 0xCBF29CE484222325u;                     // FNV-1a
    for (uint32_t i = 0; i < r->res_len; i++) sum = (sum ^ d[i]) * 0x100000001B3u;
    for (int i = 0; i < r->n_slim; i++) {
        if (r->slim[i].len != r->res_len || r->slim[i].sum != sum) continue;
        r->used -= (size_t)r->res_len + 4;
        note(r, r->slim[i].as, r->res_len + 4);
        return;
    }
    const uint32_t len = (uint32_t)qdp_slim(d, r->res_len), less = r->res_len - len;
    if (!less) return;
    put32(d - 4, len);
    r->used -= less;
    const uint32_t as = r->res_at - r->dropped;
    r->slim[r->n_slim].sum = sum;
    r->slim[r->n_slim].len = r->res_len;
    r->slim[r->n_slim++].as = as;
    note(r, as, less);
    r->slimmed += less;
}

static void res_over(qdp_recv_t *r)
{
    if (r->cand) note(r, (uint32_t)(r->cand - 4 - r->at[1] - r->data_off), r->res_len + 4);
    else slim(r);
    r->cand = 0;
    r->res_got = 0;
    r->len_got = 0;
    r->res_at = r->got - r->data_off;
}

static void font_byte_run(qdp_recv_t *r, const uint8_t *d, size_t n)
{
    while (n) {
        size_t k = n;
        if (r->got < 16) {                              // its head: where the data and the map are
            k = 16 - r->got < n ? 16 - r->got : n;
            keep(r, d, k);
            r->got += (uint32_t)k;
            if (r->got == 16 && !r->full) {
                const qdp_buf_t h = { r->buf + r->at[1], 16 };
                r->data_off = qb32(h, 0);
                r->map_off = qb32(h, 4);
                if (r->data_off < 16 || r->map_off < r->data_off || r->map_off > r->want ||
                    qb32(h, 8) != r->map_off - r->data_off) r->plain = 1;
            }
        } else if (r->plain || r->got < r->data_off || r->got >= r->map_off) {
            if (!r->plain && r->got < r->data_off && k > r->data_off - r->got) k = r->data_off - r->got;
            keep(r, d, k);
            r->got += (uint32_t)k;
        } else if (r->len_got < 4) {
            r->lenb[r->len_got++] = *d;
            k = 1;
            r->got++;
            if (r->len_got == 4) {
                const qdp_buf_t l = { r->lenb, 4 };
                r->res_len = qb32(l, 0);
                r->res_got = 0;
                if (r->res_len > r->map_off - r->got) { // not a resource: the rest as it comes
                    keep(r, r->lenb, 4);
                    r->plain = 1;
                } else {
                    // One of a few bytes is not worth the note.
                    r->cand = r->res_len >= 64 && r->n_same < N_SAME && !r->full
                        ? alike(r, r->at[1] + r->data_off, r->used, r->res_len, r->lenb, 0) : 0;
                    if (!r->cand) keep(r, r->lenb, 4);
                    if (!r->res_len) res_over(r);
                }
            } else if (r->got == r->map_off) {          // a tail too short for a length
                keep(r, r->lenb, r->len_got);
                r->len_got = 0;
            }
        } else {
            if (k > r->res_len - r->res_got) k = r->res_len - r->res_got;
            if (r->cand) {
                size_t i = 0;
                while (i < k && r->buf[r->cand + r->res_got + i] == d[i]) i++;
                if (i < k) {                            // these i match; the next does not
                    r->res_got += (uint32_t)i;
                    r->got += (uint32_t)i;
                    unlike(r, d[i]);
                    d += i;
                    n -= i;
                    continue;
                }
            } else keep(r, d, k);
            r->res_got += (uint32_t)k;
            r->got += (uint32_t)k;
            if (r->res_got == r->res_len) res_over(r);
        }
        d += k;
        n -= k;
    }
}

void qdp_recv_data(qdp_recv_t *r, const uint8_t *d, size_t n)
{
    if (r->which < 0) return;
    if (n > r->want - r->got) n = r->want - r->got;
    if (r->which == 1) { font_byte_run(r, d, n); return; }
    keep(r, d, n);
    r->got += (uint32_t)n;
    qdp_gray(r);
}

// Where a resource sent at `at` is now.
static uint32_t moved(const qdp_recv_t *r, uint32_t at)
{
    uint32_t gone = 0;
    for (int i = 0; i < r->n_same; i++) {
        if (r->same[i].at == at) return r->same[i].as;
        if (r->same[i].at < at) gone = i + 1 < r->n_same ? r->same[i + 1].before : r->dropped;
    }
    return at - gone;
}

static void fix_map(qdp_recv_t *r)
{
    uint8_t *f = r->buf + r->at[1];
    const qdp_buf_t b = { f, r->used - r->at[1] };
    const uint32_t map = r->map_off - r->dropped;
    put32(f + 4, map);
    put32(f + 8, map - r->data_off);
    if (b.n >= 16 && (size_t)map + 16 <= b.n) memcpy(f + map, f, 16);     // the map's copy of the head
    const size_t types = map + qb16(b, (size_t)map + 24);
    const int n = (int16_t)qb16(b, types) + 1;
    for (int i = 0; i < n; i++) {
        const size_t e = types + 2 + (size_t)i * 8;
        if (!qbsub(b, e, 8).p) return;
        const int k = qb16(b, e + 4) + 1;
        const size_t refs = types + qb16(b, e + 6);
        for (int j = 0; j < k; j++) {
            const size_t o = refs + (size_t)j * 12 + 4;
            if (!qbsub(b, o, 4).p) return;
            put32(f + o, (qb32(b, o) & 0xFF000000) | (moved(r, qb32(b, o) & 0xFFFFFF) & 0xFFFFFF));
        }
    }
}

int qdp_recv_end(qdp_recv_t *r)
{
    const int w = r->which;
    r->which = -1;
    if (w < 0 || r->got != r->want || r->full) return -1;
    if (w == 1 && r->dropped) fix_map(r);
    if (w == 0) qdp_gray_end(r);
    r->len[w] = r->used - r->at[w];
    r->have[w] = 1;
    return 0;
}

const uint8_t *qdp_recv_file(const qdp_recv_t *r, int which, size_t *len)
{
    which = which == 1;
    *len = r->have[which] ? r->len[which] : 0;
    return r->have[which] ? r->buf + r->at[which] : NULL;
}
