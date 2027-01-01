// SPDX-License-Identifier: GPL-3.0-or-later
// The fonts a Mac sends with its job (W-1301): a FOND names, for each size and style, an
// outline (sfnt, size 0) or a bitmap (FONT, NFNT). Outlines are drawn from their points alone,
// with no instructions run: at 300 dpi a stem is 4 dots or more.
#include "qdp_int.h"

// ------------------------------------------------------------- finding one

static qdp_buf_t table(qdp_buf_t s, const char tag[4])
{
    int n = qb16(s, 4);
    for (int i = 0; i < n; i++) {
        qdp_buf_t e = qbsub(s, 12 + (size_t)i * 16, 16);
        if (!e.p) break;
        if (!memcmp(e.p, tag, 4)) return qbsub(s, qb32(e, 8), qb32(e, 12));
    }
    return (qdp_buf_t){ NULL, 0 };
}

// The one-byte character map: Macintosh Roman if it has it, or any of these two formats.
static qdp_buf_t find_cmap(qdp_buf_t c)
{
    qdp_buf_t best = { NULL, 0 };
    int n = qb16(c, 2);
    for (int i = 0; i < n && i < 32; i++) {
        size_t e = 4 + (size_t)i * 8, o = qb32(c, e + 4);
        if (o >= c.n) continue;
        int fmt = qb16(c, o);
        if (fmt != 0 && fmt != 6) continue;
        qdp_buf_t t = qbsub(c, o, c.n - o);
        if (qb16(c, e) == 1 && qb16(c, e + 2) == 0) return t;
        if (!best.p) best = t;
    }
    return best;
}

static int open_sfnt(qdp_font_t *f, qdp_buf_t d)
{
    qdp_buf_t head = table(d, "head"), hhea = table(d, "hhea"), maxp = table(d, "maxp");
    f->glyf = table(d, "glyf");
    f->loca = table(d, "loca");
    f->hmtx = table(d, "hmtx");
    f->hdmx = table(d, "hdmx");
    f->cmap = find_cmap(table(d, "cmap"));
    f->upem = qb16(head, 18);
    f->long_loca = qb16(head, 50);
    f->n_hm = qb16(hhea, 34);
    f->n_glyph = qb16(maxp, 4);
    if (!f->glyf.p || !f->loca.p || !f->hmtx.p || !f->cmap.p || !f->upem || !f->n_hm) return 0;
    f->d = d;
    f->ok = 1;
    return 1;
}

static int open_bitmap(qdp_font_t *f, qdp_buf_t d, int size)
{
    // One bit a pixel, and no more rows and columns than it holds.
    if (d.n < 26 || (qb16(d, 0) & 0x000C)) return 0;
    if (!qbsub(d, 26, (size_t)qb16(d, 24) * 2 * qb16(d, 14)).p) return 0;
    f->d = d;
    f->strike = size > 0 ? size : 12;
    f->ok = 2;
    return 1;
}

// How far entry (size, style) is from what is wanted; less is better.
static int badness(int size, int style, int want, int face)
{
    int b = 0;
    if (size) {                         // a bitmap: any outline is better
        b = 1000 + (size > want ? size - want : (want - size) * 2);
        if (want % size == 0) b -= 20;
    }
    if (style & ~face & 0x7F) return b + 100000;       // a style nobody asked for
    int missing = (face & 3) & ~style;
    return b * 4 + (missing & 1) + (missing >> 1 & 1);
}

static int from_fond(qdp_font_t *f, qdp_buf_t fork, int id)
{
    qdp_buf_t d = qdp_rsrc(fork, "FOND", id);
    if (d.n < 54) return 0;
    int n = qbs16(d, 52) + 1, tried = -1;
    // The best entry whose font is in the file; a FOND may list more than were sent.
    for (int pass = 0; pass < 8; pass++) {
        int best = -1, bb = 0x7FFFFFFF;
        for (int i = 0; i < n && i < 256; i++) {
            size_t e = 54 + (size_t)i * 6;
            if (!qbsub(d, e, 6).p) break;
            int b = badness(qb16(d, e), qb16(d, e + 2), f->size, f->face) * 256 + i;
            if (b > tried && b < bb) { bb = b; best = i; }
        }
        if (best < 0) return 0;
        tried = bb;
        size_t e = 54 + (size_t)best * 6;
        int size = qb16(d, e), style = qb16(d, e + 2), rid = qbs16(d, e + 4);
        f->own_bold = style & 1;
        f->own_italic = style >> 1 & 1;
        if (size == 0) {
            if (open_sfnt(f, qdp_rsrc(fork, "sfnt", rid))) return 1;
        } else {
            qdp_buf_t b = qdp_rsrc(fork, "NFNT", rid);
            if (!b.p) b = qdp_rsrc(fork, "FONT", rid);
            if (open_bitmap(f, b, size)) return 1;
        }
    }
    return 0;
}

int qdp_font_find(qdp_font_t *f, qdp_buf_t fork, int id, const uint8_t *name, int size, int face)
{
    memset(f, 0, sizeof *f);
    f->id = id;
    f->size = size;
    f->face = face;
    if (from_fond(f, fork, id)) return 0;
    int alt;
    if (name && qdp_rsrc_named(fork, "FOND", name, &alt) && from_fond(f, fork, alt)) return 0;
    if (qdp_rsrc_first(fork, "sfnt", &alt) && open_sfnt(f, qdp_rsrc(fork, "sfnt", alt))) return 1;
    if (qdp_rsrc_first(fork, "FOND", &alt) && from_fond(f, fork, alt)) return 1;
    return -1;
}

// ------------------------------------------------------------- widths

static int glyph_of(const qdp_font_t *f, uint8_t c)
{
    if (qb16(f->cmap, 0) == 0) return qb8(f->cmap, 6 + (size_t)c);
    int first = qb16(f->cmap, 6), n = qb16(f->cmap, 8);
    return c >= first && c < first + n ? qb16(f->cmap, 10 + (size_t)(c - first) * 2) : 0;
}

static int bits_index(const qdp_font_t *f, uint8_t c)
{
    int first = qb16(f->d, 2), last = qb16(f->d, 4);
    size_t ow = 16 + (size_t)qb16(f->d, 16) * 2;
    if (c >= first && c <= last && qb16(f->d, ow + (size_t)(c - first) * 2) != 0xFFFF) return c - first;
    return last - first + 1;            // the missing character's box
}

static int bits_width(const qdp_font_t *f, uint8_t c)
{
    uint16_t v = qb16(f->d, 16 + (size_t)qb16(f->d, 16) * 2 + (size_t)bits_index(f, c) * 2);
    return v == 0xFFFF ? 0 : v & 0xFF;
}

float qdp_font_adv(const qdp_font_t *f, uint8_t c)
{
    if (f->ok == 2) return (float)bits_width(f, c) / (float)f->strike;
    int g = glyph_of(f, c);
    if (g >= f->n_hm) g = f->n_hm - 1;
    return (float)qb16(f->hmtx, (size_t)g * 4) / (float)f->upem;
}

int qdp_font_screen(const qdp_font_t *f, uint8_t c)
{
    if (f->ok == 1) {
        // The font's own table of widths at screen sizes, as the Mac's Font Manager reads it.
        int n = qb16(f->hdmx, 2), g = glyph_of(f, c);
        uint32_t len = qb32(f->hdmx, 4);
        for (int i = 0; i < n && i < 256; i++) {
            size_t r = 8 + (size_t)i * len;
            if (qb8(f->hdmx, r) != f->size) continue;
            if ((uint32_t)g + 2 < len && r + 2 + (size_t)g < f->hdmx.n) return qb8(f->hdmx, r + 2 + (size_t)g);
            break;
        }
    }
    return qfloor(qdp_font_adv(f, c) * (float)f->size + 0.5f);
}

// ------------------------------------------------------------- outlines

typedef struct {
    float a, b, c, d, e, f;             // x' = ax + cy + e, y' = bx + dy + f, in font units
} mat_t;

typedef struct { float x, y; } pt_t;

static void curve(qdp_draw_t *d, pt_t a, pt_t c, pt_t b)
{
    // A quadratic, in as many straight pieces as its bend needs at these dots.
    float bx = a.x - 2 * c.x + b.x, by = a.y - 2 * c.y + b.y;
    float bend = (bx < 0 ? -bx : bx) + (by < 0 ? -by : by);
    int n = bend < 0.5f ? 1 : bend < 4 ? 2 : bend < 16 ? 4 : bend < 64 ? 8 : 12;
    pt_t p = a;
    for (int i = 1; i <= n; i++) {
        float t = (float)i / (float)n, u = 1 - t;
        pt_t q = { u * u * a.x + 2 * u * t * c.x + t * t * b.x, u * u * a.y + 2 * u * t * c.y + t * t * b.y };
        qdp_edge(d, p.x, p.y, q.x, q.y);
        p = q;
    }
}

static pt_t mid(pt_t a, pt_t b) { return (pt_t){ (a.x + b.x) / 2, (a.y + b.y) / 2 }; }

// Walks one contour from three cursors into the glyph: its flags and its x and y deltas.
typedef struct { size_t fl, x, y; uint8_t flag; int left; int px, py; } walk_t;

static uint8_t next_flag(qdp_buf_t g, walk_t *w)
{
    if (w->left) { w->left--; return w->flag; }
    w->flag = qb8(g, w->fl++);
    if (w->flag & 8) w->left = qb8(g, w->fl++);
    return w->flag;
}

static int delta(qdp_buf_t g, size_t *o, int is_byte, int same)
{
    if (is_byte) { int v = qb8(g, (*o)++); return same ? v : -v; }
    if (same) return 0;
    int v = qbs16(g, *o);
    *o += 2;
    return v;
}

static void outline(const qdp_font_t *f, qdp_draw_t *d, int gid, const mat_t *m, int depth)
{
    if (gid < 0 || gid >= f->n_glyph || depth > 4) return;
    size_t a = f->long_loca ? qb32(f->loca, (size_t)gid * 4) : (size_t)qb16(f->loca, (size_t)gid * 2) * 2;
    size_t b = f->long_loca ? qb32(f->loca, (size_t)gid * 4 + 4) : (size_t)qb16(f->loca, (size_t)gid * 2 + 2) * 2;
    if (b <= a) return;                                 // a space
    qdp_buf_t g = qbsub(f->glyf, a, b - a);
    int nc = qbs16(g, 0);
    if (nc < 0) {
        size_t o = 10;
        for (int part = 0; part < 16; part++) {
            int fl = qb16(g, o), sub = qb16(g, o + 2);
            float x, y, s[4] = { 1, 0, 0, 1 };
            o += 4;
            if (fl & 1) { x = qbs16(g, o); y = qbs16(g, o + 2); o += 4; }
            else { x = (int8_t)qb8(g, o); y = (int8_t)qb8(g, o + 1); o += 2; }
            if (!(fl & 2)) x = y = 0;                   // point to point: rare, left at the origin
            if (fl & 8) { s[0] = s[3] = qbs16(g, o) / 16384.0f; o += 2; }
            else if (fl & 0x40) { s[0] = qbs16(g, o) / 16384.0f; s[3] = qbs16(g, o + 2) / 16384.0f; o += 4; }
            else if (fl & 0x80) { for (int i = 0; i < 4; i++) s[i] = qbs16(g, o + (size_t)i * 2) / 16384.0f; o += 8; }
            mat_t k = {
                m->a * s[0] + m->c * s[1], m->b * s[0] + m->d * s[1],
                m->a * s[2] + m->c * s[3], m->b * s[2] + m->d * s[3],
                m->a * x + m->c * y + m->e, m->b * x + m->d * y + m->f,
            };
            outline(f, d, sub, &k, depth + 1);
            if (!(fl & 0x20)) break;
        }
        return;
    }
    if (nc == 0 || nc > 256) return;
    int np = qb16(g, 10 + (size_t)(nc - 1) * 2) + 1;
    size_t ends = 10, ins = 10 + (size_t)nc * 2, fl = ins + 2 + qb16(g, ins);
    // Where the x and y lists start: the flags have to be read once to know.
    size_t o = fl, xb = 0, yb = 0;
    for (int i = 0; i < np; ) {
        if (o >= g.n) return;
        uint8_t v = qb8(g, o++);
        int rep = 1;
        if (v & 8) rep += qb8(g, o++);
        if (rep > np - i) rep = np - i;
        i += rep;
        xb += (size_t)rep * (v & 2 ? 1 : v & 16 ? 0 : 2);
        yb += (size_t)rep * (v & 4 ? 1 : v & 32 ? 0 : 2);
    }
    if (o + xb + yb > g.n) return;
    walk_t w = { .fl = fl, .x = o, .y = o + xb };
    int from = 0;
    for (int c = 0; c < nc; c++) {
        int end = qb16(g, ends + (size_t)c * 2);
        if (end < from || end >= np) return;
        pt_t first = { 0, 0 }, start = { 0, 0 }, on = { 0, 0 }, ctl = { 0, 0 };
        int have_on = 0, have_ctl = 0, first_off = 0;
        for (int i = from; i <= end; i++) {
            uint8_t v = next_flag(g, &w);
            w.px += delta(g, &w.x, v & 2, v & 16);
            w.py += delta(g, &w.y, v & 4, v & 32);
            pt_t p = { m->a * (float)w.px + m->c * (float)w.py + m->e,
                       m->b * (float)w.px + m->d * (float)w.py + m->f };
            if (!have_on) {
                if (v & 1) {
                    on = start = p;
                    have_on = 1;
                    if (first_off) { /* the contour closes through `first` */ }
                } else if (!first_off) {
                    first = p;
                    first_off = 1;
                } else {                                 // two curve points running: between them
                    on = start = mid(first, p);
                    have_on = have_ctl = 1;
                    ctl = p;
                }
                continue;
            }
            if (v & 1) {
                if (have_ctl) curve(d, on, ctl, p);
                else qdp_edge(d, on.x, on.y, p.x, p.y);
                on = p;
                have_ctl = 0;
            } else {
                if (have_ctl) {
                    pt_t h = mid(ctl, p);
                    curve(d, on, ctl, h);
                    on = h;
                }
                ctl = p;
                have_ctl = 1;
            }
        }
        if (have_on) {
            if (first_off) {
                if (have_ctl) {
                    pt_t h = mid(ctl, first);
                    curve(d, on, ctl, h);
                    on = h;
                }
                curve(d, on, first, start);
            } else if (have_ctl) curve(d, on, ctl, start);
            else qdp_edge(d, on.x, on.y, start.x, start.y);
        }
        from = end + 1;
    }
}

// ------------------------------------------------------------- drawing

#define SLANT 0.25f

static void draw_bits(const qdp_font_t *f, qdp_draw_t *d, uint8_t c, float x, float y,
                      float w, float h, float slant, float widen, const qdp_paint_t *p)
{
    const int i = bits_index(f, c), rh = qb16(f->d, 14), rw = qb16(f->d, 24) * 2;
    const size_t loc = 26 + (size_t)rw * (size_t)rh;
    const int a = qb16(f->d, loc + (size_t)i * 2), b = qb16(f->d, loc + (size_t)i * 2 + 2);
    const uint16_t v = qb16(f->d, 16 + (size_t)qb16(f->d, 16) * 2 + (size_t)i * 2);
    if (v == 0xFFFF || b <= a || b > rw * 8) return;
    const float kx = w / (float)f->strike, ky = h / (float)f->strike;
    const int asc = qbs16(f->d, 18);
    x += (float)(qbs16(f->d, 8) + (v >> 8)) * kx;
    for (int r = 0; r < rh; r++) {
        const float t = y + (float)(r - asc) * ky, u = t + ky;
        if (u <= (float)d->y0 || t >= (float)d->y1) continue;
        const float sx = x + slant * (y - (t + u) / 2);
        const size_t row = 26 + (size_t)r * (size_t)rw;
        for (int q = a; q < b; ) {
            if (!(qb8(f->d, row + (size_t)(q >> 3)) >> (7 - (q & 7)) & 1)) { q++; continue; }
            int e = q;
            while (e < b && (qb8(f->d, row + (size_t)(e >> 3)) >> (7 - (e & 7)) & 1)) e++;
            qdp_box(d, sx + (float)(q - a) * kx, t, sx + (float)(e - a) * kx + widen, u, p);
            q = e;
        }
    }
}

int qdp_font_draw(const qdp_font_t *f, qdp_draw_t *d, uint8_t c, float x, float y,
                  float w, float h, int face, const qdp_paint_t *p)
{
    if (!f->ok) return -1;
    const float slant = (face & 2) && !f->own_italic ? SLANT : 0;
    // Made-up bold: each stroke wider by about a screen dot at 12 point.
    float widen = (face & 1) && !f->own_bold ? w / 20 : 0;
    const int hollow = face & 0x18;     // outline or shadow
    if (f->ok == 1) {
        const float kx = w / (float)f->upem, ky = h / (float)f->upem;
        const mat_t m = { kx, 0, slant * ky, -ky, 0, 0 };
        d->n_edge = 0;
        outline(f, d, glyph_of(f, c), &m, 0);
    }
#define PUT(ox, oy, paint) do { \
        if (f->ok == 1) qdp_fill(d, 1, x + (ox), y + (oy), widen, (paint)); \
        else draw_bits(f, d, c, x + (ox), y + (oy), w, h, slant, widen, (paint)); } while (0)
    if (!hollow) {
        PUT(0, 0, p);
        return 0;
    }
    // Drawn all round itself, then its inside taken out in the paper's color. A shadow reaches
    // further down and to the right.
    const float t = h / 24 > 1 ? h / 24 : 1;
    const int far = face & 0x10 ? 3 : 1;
    for (int j = -1; j <= far; j++)
        for (int i = -1; i <= far; i++)
            if (i || j) PUT((float)i * t, (float)j * t, p);
    qdp_paint_t in = { .mode = 0, .solid = 1, .fg = p->bg, .bg = p->bg };
    PUT(0, 0, &in);
#undef PUT
    return 0;
}
