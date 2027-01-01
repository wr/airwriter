// SPDX-License-Identifier: GPL-3.0-or-later
// A spool file's 16 and 32-bit images turned to gray as they come, a row at a time and in place:
// the printer is black, so they are drawn as their gray anyway (qdp_pict.c's pixel), and it takes
// a third of the room. JPEGView sends even a gray picture as 32-bit strips.
//
// Each page's opcodes are followed to find the images. One made gray keeps its opcode and says 8
// bits and one component, packed by PackBits. Pages move up as images shrink, so the offset after
// each, which says where it starts, is put right. A page that cannot be followed is left as it
// is from there on, with every page after it.
#include "qdp_int.h"

enum { G_FILE, G_PAGE, G_OPS, G_ROWS, G_TRAIL, G_LOST };
enum { W_MAX = sizeof ((qdp_recv_t *)0)->gray, ROW_MAX = sizeof ((qdp_recv_t *)0)->row };

static void put16(uint8_t *p, unsigned v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void put32(uint8_t *p, uint32_t v) { put16(p, v >> 16); put16(p + 2, v & 0xFFFF); }

// ---- How long an opcode is
typedef struct { qdp_buf_t b; size_t o; int more; } cur_t;      // more: it ends past what is here

static void over(cur_t *c, size_t n)
{
    if (c->more || n > c->b.n - c->o) c->more = 1;
    else c->o += n;
}
static unsigned u8(cur_t *c)  { const size_t o = c->o; over(c, 1); return c->more ? 0 : c->b.p[o]; }
static unsigned u16(cur_t *c) { const size_t o = c->o; over(c, 2); return c->more ? 0 : qb16(c->b, o); }
static uint32_t u32(cur_t *c) { const size_t o = c->o; over(c, 4); return c->more ? 0 : qb32(c->b, o); }

static void sized(cur_t *c)
{
    const unsigned n = u16(c);
    if (n > 2) over(c, n - 2);
}

// A pixel image from its rowBytes on, with where it goes unless it is a pattern's. -1 when its
// end cannot be told.
static int image(cur_t *c, int op, int pattern)
{
    const int direct = op == 0x9A || op == 0x9B;
    const unsigned rb = u16(c), row = rb & 0x3FFF;
    const int t = (int16_t)u16(c), l = (int16_t)u16(c), b = (int16_t)u16(c), r = (int16_t)u16(c);
    const int w = r - l, h = b - t;
    unsigned pack = 0, size = 1, comps = 0;
    if (pattern || direct || rb & 0x8000) {
        over(c, 2);
        pack = u16(c);
        over(c, 4 + 8 + 2);
        size = u16(c);
        comps = u16(c);
        over(c, 2 + 4 + 4 + 4);
        if (!direct) {
            over(c, 6);
            const unsigned n = u16(c) + 1;
            over(c, (size_t)n * 8);
        }
    }
    if (!pattern) {
        over(c, 8 + 8 + 2);
        if (op & 1) sized(c);
    }
    if (c->more) return 0;
    if (w <= 0 || h <= 0 || !row) return -1;
    size_t bytes = row;
    if (direct && !pack) pack = size == 16 ? 3 : 4;
    if (direct && size == 32 && pack == 4) bytes = (size_t)w * (comps == 4 ? 4 : 3);
    if (direct && size == 32 && pack == 2) bytes = (size_t)w * 3;
    const int raw = op == 0x90 || op == 0x91 || row < 8 || (direct && pack <= 2);
    if (raw) { over(c, bytes * (size_t)h); return 0; }
    for (int i = 0; i < h && !c->more; i++) over(c, row > 250 ? u16(c) : u8(c));
    return 0;
}

// The opcode at o, with its own two bytes: 0 when it is not all here yet, -1 when its end cannot
// be told. As qdp_play reads them.
static int32_t op_len(qdp_buf_t b, size_t o)
{
    cur_t c = { b, o, 0 };
    const unsigned op = u16(&c);
    int bad = 0;
    if (op >= 0x30 && op < 0x90) {
        const int same = op & 8;
        if (op < 0x70) { if (!same) over(&c, 8); if (op >= 0x60) over(&c, 4); }
        else if (!same) sized(&c);
    } else switch (op) {
    case 0x01: sized(&c); break;
    case 0x04: over(&c, 1); break;
    case 0x03: case 0x05: case 0x08: case 0x0D: case 0x11: case 0x15: case 0x16: case 0x23:
    case 0xA0: over(&c, 2); break;
    case 0x06: case 0x07: case 0x0B: case 0x0C: case 0x0E: case 0x0F: case 0x21:
        over(&c, 4); break;
    case 0x1A: case 0x1B: case 0x1D: case 0x1F: case 0x22: over(&c, 6); break;
    case 0x02: case 0x09: case 0x0A: case 0x10: case 0x20: over(&c, 8); break;
    case 0x12: case 0x13: case 0x14: {
        const unsigned type = u16(&c);
        over(&c, 8);
        if (type == 2) over(&c, 6);
        else if (type == 1) bad = image(&c, 0x98, 1);
        break;
    }
    case 0x28: over(&c, 4); over(&c, u8(&c)); break;
    case 0x29: case 0x2A: over(&c, 1); over(&c, u8(&c)); break;
    case 0x2B: over(&c, 2); over(&c, u8(&c)); break;
    case 0x9A: case 0x9B: over(&c, 4);          // fall through
    case 0x90: case 0x91: case 0x98: case 0x99: bad = image(&c, (int)op, 0); break;
    case 0xA1: over(&c, 2); over(&c, u16(&c)); break;
    case 0x0C00: over(&c, 24); break;
    default:
        if ((op >= 0x24 && op <= 0x2F) || (op >= 0x92 && op <= 0x9F) || (op >= 0xA2 && op <= 0xAF))
            over(&c, u16(&c));
        else if ((op >= 0xD0 && op <= 0xFE) || op >= 0x8100) over(&c, u32(&c));
        else if (op >= 0x0100 && op < 0x8000) over(&c, (size_t)(op >> 8) * 2);
        break;
    }
    return bad ? -1 : c.more ? 0 : (int32_t)(c.o - o);
}

// ---- Making one gray

// n bytes in place of the `had` at scan, and on past them.
static void swap(qdp_recv_t *r, size_t had, const uint8_t *d, size_t n)
{
    if (n > had && n - had > r->cap - r->used) { r->full = 1; return; }
    uint8_t *p = r->buf + r->scan;
    memmove(p + n, p + had, r->used - r->scan - had);
    memcpy(p, d, n);
    r->used = r->used - had + n;
    r->scan += n;
    r->grayed += (int32_t)had - (int32_t)n;
}

static size_t packbits(const uint8_t *d, size_t n, uint8_t *o)
{
    size_t w = 0, i = 0;
    while (i < n) {
        size_t k = 1;
        while (i + k < n && k < 128 && d[i + k] == d[i]) k++;
        if (k >= 3) {
            o[w++] = (uint8_t)(1 - (int)k);
            o[w++] = d[i];
            i += k;
            continue;
        }
        k = 0;                                          // up to the next three alike
        while (i + k < n && k < 128 &&
               !(i + k + 2 < n && d[i + k] == d[i + k + 1] && d[i + k] == d[i + k + 2])) k++;
        o[w++] = (uint8_t)(k - 1);
        memcpy(o + w, d + i, k);
        w += k;
        i += k;
    }
    return w;
}

// The image at scan, if it is one to make gray and its head is all here: its head says so then,
// and its rows are next.
static int head(qdp_recv_t *r, qdp_buf_t b)
{
    const size_t h = r->scan + 6;                       // rowBytes
    size_t end = h + 64;
    if (end + 2 > b.n) return 0;
    if (qb16(b, r->scan) == 0x9B) end += qb16(b, end) < 2 ? 2 : qb16(b, end);
    if (end > b.n) return 0;
    const int w = qbs16(b, h + 8) - qbs16(b, h + 4), rows = qbs16(b, h + 6) - qbs16(b, h + 2);
    const int size = qb16(b, h + 28), row = qb16(b, h) & 0x3FFF;
    int pack = qb16(b, h + 12);
    if (!pack) pack = size == 16 ? 3 : 4;
    const int comps = pack != 4 || qb16(b, h + 30) == 4 ? 4 : 3;
    const int bytes = size == 32 && pack == 4 ? w * comps : size == 32 && pack == 2 ? w * 3 : row;
    if (w < 8 || w > W_MAX || rows < 1 || row < 8 || (size != 16 && size != 32) || bytes > ROW_MAX ||
        bytes < (size == 16 ? w * 2 : pack == 1 || pack == 3 ? w * 4 : w * 3)) return -1;
    r->g_w = w;
    r->g_rows = rows;
    r->g_size = size;
    r->g_pack = pack;
    r->g_comps = comps;
    r->g_bytes = bytes;
    r->g_count = pack <= 2 ? 0 : row > 250 ? 2 : 1;
    uint8_t *p = r->buf + h;
    put16(p, 0x8000u | (unsigned)((w + 1) & ~1));
    put16(p + 12, 4);
    put16(p + 28, 8);
    put16(p + 30, 1);
    r->scan = end;
    r->state = G_ROWS;
    return 1;
}

static int row(qdp_recv_t *r, qdp_buf_t b)
{
    const size_t at = r->scan + (size_t)r->g_count;
    if (at > b.n) return 0;
    const size_t n = r->g_count == 2 ? qb16(b, r->scan) : r->g_count ? b.p[r->scan] : (size_t)r->g_bytes;
    const qdp_buf_t in = qbsub(b, at, n);
    if (!in.p) return 0;
    const uint8_t *px = in.p;
    if (r->g_count) {
        memset(r->row, 0, (size_t)r->g_bytes);
        qdp_unpack(r->row, in, (size_t)r->g_bytes, r->g_size == 16 ? 2 : 1);
        px = r->row;
    }
    for (int x = 0; x < r->g_w; x++)
        r->gray[x] = qdp_direct(px, r->g_size, r->g_pack, r->g_comps, r->g_w, x);
    const size_t c = ((r->g_w + 1) & ~1) > 250 ? 2 : 1;
    const size_t k = packbits(r->gray, (size_t)r->g_w, r->enc + c);
    if (c == 2) put16(r->enc, (unsigned)k);
    else r->enc[0] = (uint8_t)k;
    swap(r, (size_t)r->g_count + n, r->enc, c + k);
    r->g_rows--;
    return 1;
}

// On by one part of the file: 0 when there is no whole one here.
static int step(qdp_recv_t *r)
{
    const qdp_buf_t b = { r->buf, r->used };
    const size_t here = r->used - r->scan, from = r->at[0];
    const uint32_t was = (uint32_t)((int64_t)(r->scan - from) + r->grayed);   // scan, as sent
    switch (r->state) {
    case G_FILE:
        if (here < QDP_FIRST_PAGE) return 0;
        r->scan += QDP_FIRST_PAGE;
        r->state = G_PAGE;
        return 1;
    case G_PAGE:
        if (here < 14) return 0;
        r->page_at = (uint32_t)(r->scan - from);
        r->page_was = was;
        r->scan += 14;                                  // its size and frame
        r->state = G_OPS;
        return 1;
    case G_OPS: {
        if (here < 2) return 0;
        const unsigned op = qb16(b, r->scan);
        if (op == 0x00FF) {
            r->scan += 2;
            r->state = G_TRAIL;
            return 1;
        }
        if (op == 0x9A || op == 0x9B) {
            const int h = head(r, b);
            if (h >= 0) return h;
        }
        const int32_t n = op_len(b, r->scan);
        if (n < 0) { r->state = G_LOST; return 0; }
        if (!n || (size_t)(n + (n & 1)) > here) return 0;
        r->scan += (size_t)(n + (n & 1));
        return 1;
    }
    case G_ROWS: {
        if (r->g_rows) return row(r, b);
        // An opcode starts on an even byte of its page, as sent and as kept.
        const size_t pad = (was - r->page_was) & 1, want = (r->scan - from - r->page_at) & 1;
        if (here < pad) return 0;
        swap(r, pad, (const uint8_t[1]){ 0 }, want);
        r->state = G_OPS;
        return 1;
    }
    case G_TRAIL:
        if (here < 4) return 0;
        if (qb32(b, r->scan) != r->page_was) { r->state = G_LOST; return 0; }
        put32(r->buf + r->scan, r->page_at);
        r->scan += 4;
        r->state = G_PAGE;
        return 1;
    default:
        return 0;
    }
}

void qdp_gray(qdp_recv_t *r)
{
    while (!r->full && step(r)) { }
}

// The file is in. Pages it did not get through are as sent, but moved up: their offsets, from
// the last back to the page it stopped in.
void qdp_gray_end(qdp_recv_t *r)
{
    if (!r->grayed || r->state == G_PAGE || r->state == G_FILE) return;
    uint8_t *f = r->buf + r->at[0];
    const size_t n = r->used - r->at[0];
    const qdp_buf_t b = { f, n };
    if (n < QDP_FIRST_PAGE + 8) return;
    for (size_t end = n - 4;;) {
        const uint32_t at = qb32(b, end);
        if (at <= r->page_was) {
            if (at == r->page_was) put32(f + end, r->page_at);
            return;
        }
        const int64_t now = (int64_t)at - r->grayed;
        if (now < QDP_FIRST_PAGE || now + 8 > (int64_t)end) return;
        put32(f + end, (uint32_t)now);
        end = (size_t)now - 4;
    }
}
