// SPDX-License-Identifier: GPL-3.0-or-later
// A TrueType font made smaller where it lies, by what qdp_font.c never reads: the tables it does
// not open, and every glyph's hinting instructions, which are for screens and are near half of
// one of Apple's. Its outlines, widths and characters stay as they were. Everything is checked
// before a byte moves; a font laid out some other way is left as it is.
#include "qdp_int.h"

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
}

static uint32_t loca_at(qdp_buf_t l, int wide, size_t i)
{
    return wide ? qb32(l, i * 4) : 2u * qb16(l, i * 2);
}

// A simple glyph's instructions: where their length is, and how many. 0 when it has none to drop.
static size_t hints(qdp_buf_t g, size_t *at)
{
    const int contours = qbs16(g, 0);
    if (g.n < 12 || contours < 1) return 0;                 // empty, or made of others
    *at = 10 + (size_t)contours * 2;
    const size_t n = qb16(g, *at);
    return *at + 2 + n <= g.n ? n : 0;
}

size_t qdp_slim(uint8_t *d, size_t n)
{
    static const char keep[][5] = { "cmap", "glyf", "hdmx", "head", "hhea", "hmtx", "loca", "maxp" };
    enum { N = sizeof keep / sizeof keep[0] };
    const qdp_buf_t b = { d, n };
    struct { uint32_t at, len; int tag; } t[N];
    int got = 0, has[N] = { 0 };
    const uint32_t kind = qb32(b, 0);
    const int tables = qb16(b, 4);
    if (n < 12 || (kind != 0x00010000 && kind != 0x74727565) || !qbsub(b, 12, (size_t)tables * 16).p)
        return n;
    for (int i = 0; i < tables; i++) {
        const uint8_t *e = d + 12 + i * 16;
        int k = 0;
        while (k < N && memcmp(e, keep[k], 4)) k++;
        if (k == N) continue;
        const uint32_t at = qb32(b, 20 + (size_t)i * 16), len = qb32(b, 24 + (size_t)i * 16);
        if (has[k] || !qbsub(b, at, len).p || at < 12 + (size_t)tables * 16) return n;
        has[k] = 1;
        int j = got++;                                      // by where they are
        for (; j && t[j - 1].at > at; j--) t[j] = t[j - 1];
        t[j].at = at;
        t[j].len = len;
        t[j].tag = k;
    }
    if (!has[1] || !has[3] || !has[6] || !has[7]) return n;
    int glyf = 0, loca = 0, head = 0, maxp = 0;
    for (int i = 0; i < got; i++) {
        if (i && t[i].at < t[i - 1].at + t[i - 1].len) return n;            // one over another
        if (t[i].tag == 1) glyf = i;
        if (t[i].tag == 3) head = i;
        if (t[i].tag == 6) loca = i;
        if (t[i].tag == 7) maxp = i;
    }
    const int wide = qb16(b, t[head].at + 50) != 0;
    const size_t glyphs = qb16(b, t[maxp].at + 4);
    const qdp_buf_t l = qbsub(b, t[loca].at, t[loca].len), g = qbsub(b, t[glyf].at, t[glyf].len);
    int in_order = glyphs && (glyphs + 1) * (wide ? 4 : 2) <= l.n && t[head].len >= 52 && t[maxp].len >= 6;
    for (size_t i = 0; in_order && i <= glyphs; i++) {
        const uint32_t at = loca_at(l, wide, i);
        if (at > g.n || (at & 1) || (i && at < loca_at(l, wide, i - 1))) in_order = 0;
    }
    if (in_order) {
        uint8_t *lp = d + t[loca].at, *gp = d + t[glyf].at;
        uint32_t out = 0, from = loca_at(l, wide, 0);
        for (size_t i = 0; i <= glyphs; i++) {
            const uint32_t to = i < glyphs ? loca_at(l, wide, i + 1) : from;
            if (wide) put32(lp + i * 4, out);
            else { lp[i * 2] = (uint8_t)(out >> 9); lp[i * 2 + 1] = (uint8_t)(out >> 1); }
            const size_t len = to - from;
            size_t at = 0;
            const size_t drop = hints(qbsub(g, from, len), &at);
            if (drop) {
                memmove(gp + out, gp + from, at);
                gp[out + at] = gp[out + at + 1] = 0;
                memmove(gp + out + at + 2, gp + from + at + 2 + drop, len - at - 2 - drop);
            } else if (len) memmove(gp + out, gp + from, len);
            out += (uint32_t)(len - drop);
            if (out & 1) gp[out++] = 0;                     // drop was odd, so there is room
            from = to;
        }
        t[glyf].len = out;
    }
    // The tables close up after a shorter list of them.
    size_t out = 12 + (size_t)got * 16;
    for (int i = 0; i < got; i++) {
        memmove(d + out, d + t[i].at, t[i].len);
        t[i].at = (uint32_t)out;
        out += t[i].len;
    }
    d[4] = 0;
    d[5] = (uint8_t)got;
    for (int i = 0; i < got; i++) {
        uint8_t *e = d + 12 + i * 16;
        memcpy(e, keep[t[i].tag], 4);
        put32(e + 4, 0);                                    // its sum, which nothing here reads
        put32(e + 8, t[i].at);
        put32(e + 12, t[i].len);
    }
    return out;
}
