// SPDX-License-Identifier: GPL-3.0-or-later
// A version 2 QuickDraw picture, played into a band (Inside Macintosh: Imaging With QuickDraw,
// appendix A). Color is taken as its gray: the printer is black.
#include "qdp_int.h"

enum { ROW_MAX = 0x4000, GLYPHS = 255 };

struct qdp_play {
    qdp_draw_t  *d;
    qdp_buf_t    b, fork;
    size_t       o;
    qdp_notes_t *notes;
    int          first;             // the band that counts what the page lacks: its first
    // The port.
    uint8_t      fg, bg;
    int          pn_w, pn_h, pn_mode;
    qdp_paint_t  pen, fill, back;   // patterns alone; mode, fg and bg as they are drawn
    int16_t      pn_v, pn_h_pos;    // the line position
    int          ov_w, ov_h;
    qdp_rect_t   rect, rrect, oval, arc;
    size_t       poly, rgn;         // the last of each, for the Same opcodes: where its data is
    int          tx_font, tx_face, tx_mode, tx_size, fract;
    float        sp_extra, ch_extra, rat_h, rat_v;
    int16_t      tx_v, tx_h;
    uint8_t      name[256];         // the font's, and which ID it is for
    int          name_id;
    qdp_font_t   font;
    int          font_id, font_size, font_face;     // what `font` was found for
    int          font_rc;
    float        adv[GLYPHS];
    uint8_t      clut[256];
    uint8_t      row[ROW_MAX + 8];
    uint8_t      gray[ROW_MAX * 8]; // a source row, one byte a pixel
};

size_t qdp_play_size(void) { return sizeof(qdp_play_t); }

static uint8_t luma(unsigned r, unsigned g, unsigned b)     // 16-bit parts
{
    return (uint8_t)((r * 77u + g * 151u + b * 28u) >> 16);
}

// The eight colors an old application names, as the gray of each.
static uint8_t old_color(uint32_t c)
{
    switch (c) {
    case 30:  return 255;                               // white
    case 33:  return 0;
    case 69:  return luma(0xFC00, 0xF37D, 0x052F);      // yellow
    case 137: return luma(0xF2D7, 0x0856, 0x84EC);      // magenta
    case 205: return luma(0xDD6B, 0x08C2, 0x06A2);      // red
    case 273: return luma(0x0241, 0xAB54, 0xEAFF);      // cyan
    case 341: return luma(0x0000, 0x8000, 0x11B0);      // green
    case 409: return luma(0x0000, 0x0000, 0xD400);      // blue
    default:  return 0;
    }
}

// ------------------------------------------------------------- reading

static uint8_t  r8(qdp_play_t *s)   { return qb8(s->b, s->o++); }
static uint16_t r16(qdp_play_t *s)  { uint16_t v = qb16(s->b, s->o); s->o += 2; return v; }
static int16_t  rs16(qdp_play_t *s) { return (int16_t)r16(s); }
static uint32_t r32(qdp_play_t *s)  { uint32_t v = qb32(s->b, s->o); s->o += 4; return v; }

static void skip(qdp_play_t *s, size_t n)
{
    s->o = s->o <= s->b.n && n <= s->b.n - s->o ? s->o + n : s->b.n + 1;
}

static qdp_rect_t rrect(qdp_play_t *s)
{
    qdp_rect_t r;
    r.t = rs16(s); r.l = rs16(s); r.b = rs16(s); r.r = rs16(s);
    return r;
}

// A region or a polygon: its size word counts itself.
static qdp_buf_t sized(qdp_play_t *s, size_t *at)
{
    if (at) *at = s->o;
    size_t n = qb16(s->b, s->o);
    qdp_buf_t r = qbsub(s->b, s->o, n < 2 ? 2 : n);
    skip(s, n < 2 ? 2 : n);
    return r;
}

static void note(qdp_play_t *s, uint32_t *n) { if (s->first) (*n)++; }

// ------------------------------------------------------------- patterns

static void set_pat(qdp_paint_t *p, const uint8_t bits[8])
{
    memcpy(p->pat, bits, 8);
    p->tiled = 0;
    p->solid = 1;
    for (int i = 0; i < 8; i++) if (bits[i] != 0xFF) p->solid = 0;
}

static void read_pat(qdp_play_t *s, qdp_paint_t *p)
{
    uint8_t b[8];
    for (int i = 0; i < 8; i++) b[i] = r8(s);
    set_pat(p, b);
}

static qdp_paint_t paint(const qdp_play_t *s, const qdp_paint_t *pat, int mode)
{
    qdp_paint_t p = *pat;
    p.mode = mode >= 8 && mode < 16 ? mode - 8 : mode & 0x3F;
    p.fg = s->fg;
    p.bg = s->bg;
    return p;
}

// ------------------------------------------------------------- pixel images

typedef struct {
    int        pixmap, direct;
    int        row_bytes, pack, size, comps;
    qdp_rect_t bounds;
} image_t;

static void read_pixmap(qdp_play_t *s, image_t *m)      // after rowBytes
{
    m->bounds = rrect(s);
    skip(s, 2);
    m->pack = r16(s);
    skip(s, 4 + 8);
    skip(s, 2);                                         // pixelType
    m->size = r16(s);
    m->comps = r16(s);
    skip(s, 2 + 4 + 4 + 4);
}

static void read_clut(qdp_play_t *s)
{
    memset(s->clut, 0, sizeof s->clut);
    skip(s, 4);
    int flags = r16(s), n = r16(s) + 1;
    for (int i = 0; i < n && s->o <= s->b.n; i++) {
        int v = r16(s);
        unsigned r = r16(s), g = r16(s), b = r16(s);
        if (flags & 0x8000) v = i;
        if (v < 256) s->clut[v] = luma(r, g, b);
    }
}

// PackBits, a unit of 1 or 2 bytes, into row[]: want bytes, the rest left as they are.
static void unpack(qdp_play_t *s, qdp_buf_t in, size_t want, size_t unit)
{
    size_t o = 0, w = 0;
    while (o < in.n && w < want) {
        int8_t c = (int8_t)in.p[o++];
        if (c == -128) continue;
        size_t n = (size_t)(c < 0 ? 1 - c : c + 1) * unit;
        if (c >= 0) {
            size_t take = n;
            if (take > in.n - o) take = in.n - o;
            if (take > want - w) take = want - w;
            memcpy(s->row + w, in.p + o, take);
            w += take;
            o += n;
        } else {
            if (in.n - o < unit) return;
            for (size_t i = 0; i < n && w < want; i++) s->row[w++] = in.p[o + i % unit];
            o += unit;
        }
    }
}

// The source row in row[] as grays, or as bits (0 and 1) for a bitmap.
static void to_gray(qdp_play_t *s, const image_t *m, int w)
{
    const uint8_t *r = s->row;
    const int planes = m->direct && m->size == 32 && m->pack == 4;
    for (int x = 0; x < w; x++) {
        uint8_t v;
        if (!m->pixmap) v = r[x >> 3] >> (7 - (x & 7)) & 1;
        else if (planes) {
            const uint8_t *c = r + (m->comps == 4 ? w : 0);
            v = luma(c[x] * 257u, c[w + x] * 257u, c[2 * w + x] * 257u);
        } else if (m->size == 32) {
            const uint8_t *c = r + (m->pack == 2 ? x * 3 : x * 4 + 1);
            v = luma(c[0] * 257u, c[1] * 257u, c[2] * 257u);
        } else if (m->size == 16) {
            unsigned c = (unsigned)r[x * 2] << 8 | r[x * 2 + 1];
            v = luma((c >> 10 & 31) * 2114u, (c >> 5 & 31) * 2114u, (c & 31) * 2114u);
        } else {
            const int per = 8 / m->size, sh = (per - 1 - x % per) * m->size;
            v = s->clut[r[x / per] >> sh & ((1 << m->size) - 1)];
        }
        s->gray[x] = v;
    }
}

static void bits(qdp_play_t *s, int op)
{
    qdp_draw_t *d = s->d;
    image_t m = { 0 };
    m.direct = op == 0x9A || op == 0x9B;
    const int packed = op != 0x90 && op != 0x91, has_rgn = op & 1;
    if (m.direct) skip(s, 4);
    int rb = r16(s);
    m.pixmap = rb & 0x8000 || m.direct;
    m.row_bytes = rb & 0x3FFF;
    m.size = 1;
    if (m.pixmap) read_pixmap(s, &m);
    else m.bounds = rrect(s);
    if (m.pixmap && !m.direct) read_clut(s);
    qdp_rect_t src = rrect(s), dst = rrect(s);
    const int mode = r16(s) & 0x3F;
    qdp_buf_t rgn = { NULL, 0 };
    if (has_rgn) rgn = sized(s, NULL);
    const int w = m.bounds.r - m.bounds.l, h = m.bounds.b - m.bounds.t;
    if (m.direct && m.pack == 0) m.pack = m.size == 16 ? 3 : 4;
    if (m.direct && m.pack == 4 && m.comps != 4) m.comps = 3;
    size_t bytes = (size_t)m.row_bytes;                 // a row, unpacked
    if (m.direct && m.size == 32 && m.pack == 4) bytes = (size_t)(w > 0 ? w : 0) * (size_t)m.comps;
    if (m.direct && m.size == 32 && m.pack == 2) bytes = (size_t)(w > 0 ? w : 0) * 3;
    const int known = m.size == 1 || m.size == 2 || m.size == 4 || m.size == 8 ||
                      (m.direct && (m.size == 16 || m.size == 32));
    const size_t need = m.direct && m.size == 32 && m.pack != 1 ? bytes
                                                                : ((size_t)(w > 0 ? w : 0) * (size_t)m.size + 7) / 8;
    if (w <= 0 || h <= 0 || !known || bytes > ROW_MAX || need > bytes || !m.row_bytes) {
        note(s, &s->notes->skipped);
        s->o = s->b.n + 1;                              // where it ends cannot be told
        return;
    }
    const int raw = !packed || m.row_bytes < 8 || (m.direct && m.pack <= 2);
    if (has_rgn) {
        qdp_rgn_set(d->mask, rgn);
        qdp_clip_changed(d);
    }
    const float x0 = qdp_tx(d, dst.l), x1 = qdp_tx(d, dst.r);
    const float y0 = qdp_ty(d, dst.t), y1 = qdp_ty(d, dst.b);
    const int sw = src.r - src.l, sh = src.b - src.t;
    const int draws = sw > 0 && sh > 0 && x0 < x1 && y0 < y1;
    const float ky = draws ? (y1 - y0) / (float)sh : 1, kx = draws ? (float)sw / (x1 - x0) : 1;
    int done = qceil(y0 - 0.5f);                        // the next dot row to draw
    for (int r = 0; r < h; r++) {
        size_t n = raw ? bytes : m.row_bytes > 250 ? r16(s) : r8(s);
        qdp_buf_t in = qbsub(s->b, s->o, n);
        skip(s, n);
        if (!in.p) break;
        const int sy = m.bounds.t + r - src.t;          // the source row, from the part taken
        if (!draws || sy < 0 || sy >= sh) continue;
        int a = done, b = sy == sh - 1 ? qceil(y1 - 0.5f) : qceil(y0 + (float)(sy + 1) * ky - 0.5f);
        if (a >= b) continue;
        done = b;
        if (a < d->y0) a = d->y0;
        if (b > d->y1) b = d->y1;
        if (a >= b) continue;
        if (raw) memcpy(s->row, in.p, in.n);
        else {
            memset(s->row, 0, bytes);
            unpack(s, in, bytes, m.direct && m.size == 16 ? 2 : 1);
        }
        to_gray(s, &m, w);
        for (int y = a; y < b; y++) {
            const int c = qdp_clip_row(d, y);
            uint8_t *px = d->px + (size_t)(y - d->y0) * (size_t)(d->x1 - d->x0) - d->x0;
            for (int i = 0; i < c; i++) {
                int l = qceil(x0 - 0.5f), e = qceil(x1 - 0.5f);
                if (l < d->spans[i].a) l = d->spans[i].a;
                if (e > d->spans[i].b) e = d->spans[i].b;
                for (int x = l; x < e; x++) {
                    int sx = (int)(((float)x + 0.5f - x0) * kx);
                    if (sx >= sw) sx = sw - 1;
                    sx += src.l - m.bounds.l;
                    if (sx < 0 || sx >= w) continue;
                    uint8_t v = s->gray[sx];
                    if (!m.pixmap) {
                        // A bitmap's set bits are the foreground color, as a pattern's are.
                        int set = v, md = mode;
                        if (md < 8 && md & 4) { set = !set; md &= 3; }
                        if (md == 1 || md == 36) { if (set) px[x] = s->fg; }
                        else if (md == 2) { if (set) px[x] = (uint8_t)(255 - px[x]); }
                        else if (md == 3) { if (set) px[x] = s->bg; }
                        else px[x] = qdp_mix(md, set ? s->fg : s->bg, px[x], s->fg, s->bg);
                    } else px[x] = qdp_mix(mode, v, px[x], s->fg, s->bg);
                }
            }
        }
    }
    if (has_rgn) {
        qdp_rgn_set(d->mask, (qdp_buf_t){ NULL, 0 });
        qdp_clip_changed(d);
    }
}

// A color pattern: a flat color, or a pixel image of which the first 8 by 8 are taken.
static void read_pixpat(qdp_play_t *s, qdp_paint_t *p)
{
    int type = r16(s);
    read_pat(s, p);
    if (type == 2) {
        unsigned r = r16(s), g = r16(s), b = r16(s);
        memset(p->tile, luma(r, g, b), sizeof p->tile);
        p->tiled = 1;
        p->solid = 0;
        return;
    }
    if (type != 1) return;
    image_t m = { .pixmap = 1 };
    m.row_bytes = r16(s) & 0x3FFF;
    read_pixmap(s, &m);
    read_clut(s);
    const int w = m.bounds.r - m.bounds.l, h = m.bounds.b - m.bounds.t;
    if (w <= 0 || h <= 0 || !m.row_bytes || (m.size != 1 && m.size != 2 && m.size != 4 && m.size != 8) ||
        ((size_t)w * (size_t)m.size + 7) / 8 > (size_t)m.row_bytes) {
        s->o = s->b.n + 1;
        return;
    }
    for (int r = 0; r < h; r++) {
        size_t n = m.row_bytes < 8 ? (size_t)m.row_bytes : m.row_bytes > 250 ? r16(s) : r8(s);
        qdp_buf_t in = qbsub(s->b, s->o, n);
        skip(s, n);
        if (!in.p) return;
        if (r >= 8) continue;
        memset(s->row, 0, (size_t)m.row_bytes);
        if (m.row_bytes < 8) memcpy(s->row, in.p, in.n);
        else unpack(s, in, (size_t)m.row_bytes, 1);
        to_gray(s, &m, w < 8 ? w : 8);
        for (int x = 0; x < 8; x++) p->tile[r * 8 + x] = s->gray[x % w];
    }
    for (int r = h; r < 8; r++) memcpy(p->tile + r * 8, p->tile + (r % h) * 8, 8);
    p->tiled = 1;
    p->solid = 0;
}

// ------------------------------------------------------------- text

static void text(qdp_play_t *s, int n)
{
    qdp_draw_t *d = s->d;
    qdp_buf_t t = qbsub(s->b, s->o, (size_t)n);
    skip(s, (size_t)n);
    if (!t.p || !n) return;
    const int size = s->tx_size > 0 ? s->tx_size : 12;
    const float em_w = (float)size * s->rat_h * d->s, em_h = (float)size * s->rat_v * d->s;
    const float x0 = qdp_tx(d, s->tx_h), y0 = qdp_ty(d, s->tx_v);
    // A band it cannot touch: said without looking at its font, except to count what is missing.
    if (!s->first && (y0 + em_h < (float)d->y0 || y0 - 2 * em_h > (float)d->y1)) return;
    if (s->font_id != s->tx_font || s->font_size != size || s->font_face != s->tx_face) {
        s->font_rc = qdp_font_find(&s->font, s->fork, s->tx_font,
                                   s->name_id == s->tx_font ? s->name : NULL, size, s->tx_face);
        s->font_id = s->tx_font;
        s->font_size = size;
        s->font_face = s->tx_face;
    }
    if (s->font_rc) note(s, &s->notes->no_font);
    if (s->font_rc < 0) return;
    const qdp_font_t *f = &s->font;
    const int bold = (s->tx_face & 1) && !f->own_bold;
    const int extra = bold + ((s->tx_face & 8) ? 1 : 0) + ((s->tx_face & 16) ? 1 : 0)   // outline, shadow
                      + ((s->tx_face & 64) ? 1 : 0) - ((s->tx_face & 32) ? 1 : 0);      // extend, condense
    // The app laid the line out with whole-dot widths at 72 dpi; the letters' own are finer. The
    // run keeps the app's length, the difference shared evenly between its letters, so columns
    // and right margins fall where the screen had them and no one gap shows it.
    const float unit = s->rat_h * d->s;
    float own = 0, asked = 0;
    for (int i = 0; i < n; i++) {
        const float a = qdp_font_adv(f, t.p[i]) * (float)size;
        const float w = s->fract ? a : (float)qdp_font_screen(f, t.p[i]);
        const float more = (t.p[i] == ' ' ? s->sp_extra : 0) + s->ch_extra * (float)size;
        s->adv[i] = (a + more) * unit;
        own += a;
        asked += w + (float)extra;
    }
    const float share = (asked - own) / (float)n * unit;
    const int md = s->tx_mode & 0x3F;
    qdp_paint_t ink = { .solid = 1, .mode = 1, .fg = s->fg, .bg = s->bg };
    if (md == 2 || md == 6 || md == 50) ink.mode = 2;
    else if (md == 3 || md == 7) ink.fg = s->bg;
    else if (md == 49) ink.fg = (uint8_t)((s->fg + s->bg) / 2);
    float len = 0;
    for (int i = 0; i < n; i++) len += s->adv[i] + share;
    if (md == 0) {                                      // srcCopy: its background too
        qdp_paint_t paper = { .solid = 1, .mode = 0, .fg = s->bg, .bg = s->bg };
        qdp_box(d, x0, y0 - em_h, x0 + len, y0 + em_h / 4, &paper);
    }
    float x = x0;
    for (int i = 0; i < n; i++) {
        if (t.p[i] >= 32 && qdp_font_draw(f, d, t.p[i], x, y0, em_w, em_h, s->tx_face, &ink))
            note(s, &s->notes->no_glyph);
        x += s->adv[i] + share;
    }
    if (s->tx_face & 4) {
        const float th = em_h / 16 > 1 ? em_h / 16 : 1;
        qdp_box(d, x0, y0 + em_h / 12, x0 + len, y0 + em_h / 12 + th, &ink);
    }
}

// ------------------------------------------------------------- shapes

static void shape(qdp_play_t *s, int kind, int verb, qdp_rect_t r, int start, int arc)
{
    qdp_paint_t p;
    switch (verb) {
    case 0: case 1: p = paint(s, &s->pen, s->pn_mode); break;
    case 2: p = paint(s, &s->back, 0); break;
    case 3: p = (qdp_paint_t){ .solid = 1, .mode = 2 }; break;
    default: p = paint(s, &s->fill, 0); break;
    }
    if (verb == 0 && (!s->pn_w || !s->pn_h)) return;
    qdp_shape(s->d, kind, r, s->ov_w, s->ov_h, start, arc, verb == 0, (float)s->pn_w, (float)s->pn_h, &p);
}

static void draw_line(qdp_play_t *s, int v0, int h0, int v1, int h1)
{
    qdp_paint_t p = paint(s, &s->pen, s->pn_mode);
    qdp_line(s->d, (float)h0, (float)v0, (float)h1, (float)v1, (float)s->pn_w, (float)s->pn_h, &p);
}

static void line_to(qdp_play_t *s, int v, int h)
{
    draw_line(s, s->pn_v, s->pn_h_pos, v, h);
    s->pn_v = (int16_t)v;
    s->pn_h_pos = (int16_t)h;
}

static void poly(qdp_play_t *s, int verb)
{
    qdp_buf_t g = qbsub(s->b, s->poly, qb16(s->b, s->poly));
    const int n = g.n > 10 ? (int)(g.n - 10) / 4 : 0;
    qdp_draw_t *d = s->d;
    if (n < 2) return;
    if (verb == 0) {
        for (int i = 0; i + 1 < n; i++) {
            const size_t o = 10 + (size_t)i * 4;
            draw_line(s, qbs16(g, o), qbs16(g, o + 2), qbs16(g, o + 4), qbs16(g, o + 6));
        }
        return;
    }
    d->n_edge = 0;
    for (int i = 0; i < n; i++) {
        const size_t o = 10 + (size_t)i * 4, e = 10 + (size_t)((i + 1) % n) * 4;
        qdp_edge(d, qdp_tx(d, qbs16(g, o + 2)), qdp_ty(d, qbs16(g, o)),
                 qdp_tx(d, qbs16(g, e + 2)), qdp_ty(d, qbs16(g, e)));
    }
    qdp_paint_t p = verb == 1 ? paint(s, &s->pen, s->pn_mode) : verb == 2 ? paint(s, &s->back, 0)
                  : verb == 3 ? (qdp_paint_t){ .solid = 1, .mode = 2 } : paint(s, &s->fill, 0);
    qdp_fill(d, 0, 0, 0, 0, &p);
}

static void region(qdp_play_t *s, int verb)
{
    qdp_buf_t g = qbsub(s->b, s->rgn, qb16(s->b, s->rgn));
    qdp_paint_t p = verb < 2 ? paint(s, &s->pen, s->pn_mode) : verb == 2 ? paint(s, &s->back, 0)
                  : verb == 3 ? (qdp_paint_t){ .solid = 1, .mode = 2 } : paint(s, &s->fill, 0);
    if (g.p) qdp_region(s->d, g, verb == 0, s->pn_w, s->pn_h, &p);
}

static void shapes(qdp_play_t *s, int op)
{
    const int verb = op & 7, same = op & 8;
    switch (op >> 4) {
    case 3:
        if (!same) s->rect = rrect(s);
        if (verb < 5) shape(s, QDP_RECT, verb, s->rect, 0, 0);
        break;
    case 4:
        if (!same) s->rrect = rrect(s);
        if (verb < 5) shape(s, QDP_RRECT, verb, s->rrect, 0, 0);
        break;
    case 5:
        if (!same) s->oval = rrect(s);
        if (verb < 5) shape(s, QDP_OVAL, verb, s->oval, 0, 0);
        break;
    case 6: {
        if (!same) s->arc = rrect(s);
        int start = rs16(s), arc = rs16(s);
        if (verb < 5) shape(s, QDP_ARC, verb, s->arc, start, arc);
        break;
    }
    case 7:
        if (!same) sized(s, &s->poly);
        if (verb < 5 && s->poly) poly(s, verb);
        break;
    default:
        if (!same) sized(s, &s->rgn);
        if (verb < 5 && s->rgn) region(s, verb);
        break;
    }
}

// ------------------------------------------------------------- the opcodes

static void start(qdp_play_t *s, qdp_draw_t *d, qdp_buf_t pict, qdp_buf_t fork, qdp_notes_t *notes)
{
    static const uint8_t black[8] = { 255, 255, 255, 255, 255, 255, 255, 255 }, white[8] = { 0 };
    memset(s, 0, sizeof *s);
    s->d = d;
    s->b = pict;
    s->fork = fork;
    s->notes = notes;
    s->first = d->y0 <= 0 && d->x0 <= 0;
    s->bg = 255;
    s->pn_w = s->pn_h = 1;
    s->pn_mode = 8;
    set_pat(&s->pen, black);
    set_pat(&s->fill, black);
    set_pat(&s->back, white);
    s->tx_mode = 1;
    s->rat_h = s->rat_v = 1;
    s->name_id = s->font_id = -1;
    d->ox = d->oy = 0;
}

void qdp_play(qdp_play_t *s, qdp_draw_t *d, qdp_buf_t pict, qdp_buf_t fork, qdp_notes_t *notes)
{
    start(s, d, pict, fork, notes);
    qdp_rgn_set(d->mask, (qdp_buf_t){ NULL, 0 });
    // Until it sets a clip: its frame, as a region is written, from the picture's own bytes.
    qdp_rgn_set(d->clip, qbsub(pict, 0, 10));
    qdp_clip_changed(d);
    s->o = 10;
    if (qb16(pict, 10) != 0x0011 || qb16(pict, 12) != 0x02FF) {
        note(s, &notes->cut);
        return;
    }
    s->o = 14;
    while (s->o + 2 <= pict.n) {
        const int op = r16(s);
        if (op == 0x00FF) return;
        if (op >= 0x30 && op < 0x90) { shapes(s, op); goto next; }
        switch (op) {
        case 0x0001:
            qdp_rgn_set(d->clip, sized(s, NULL));
            qdp_clip_changed(d);
            break;
        case 0x0002: read_pat(s, &s->back); break;
        case 0x0003: s->tx_font = rs16(s); break;
        case 0x0004: s->tx_face = r8(s); break;
        case 0x0005: s->tx_mode = r16(s); break;
        case 0x0006: s->sp_extra = (float)(int32_t)r32(s) / 65536; break;
        case 0x0007: s->pn_h = rs16(s); s->pn_w = rs16(s); break;
        case 0x0008: s->pn_mode = r16(s); break;
        case 0x0009: read_pat(s, &s->pen); break;
        case 0x000A: read_pat(s, &s->fill); break;
        case 0x000B: s->ov_h = rs16(s); s->ov_w = rs16(s); break;
        case 0x000C: d->ox += rs16(s); d->oy += rs16(s); qdp_clip_changed(d); break;
        case 0x000D: s->tx_size = r16(s); break;
        case 0x000E: s->fg = old_color(r32(s)); break;
        case 0x000F: s->bg = old_color(r32(s)); break;
        case 0x0010: {
            float nv = rs16(s), nh = rs16(s), dv = rs16(s), dh = rs16(s);
            s->rat_v = nv > 0 && dv > 0 ? nv / dv : 1;
            s->rat_h = nh > 0 && dh > 0 ? nh / dh : 1;
            break;
        }
        case 0x0011: skip(s, 2); break;
        case 0x0012: read_pixpat(s, &s->back); break;
        case 0x0013: read_pixpat(s, &s->pen); break;
        case 0x0014: read_pixpat(s, &s->fill); break;
        case 0x0015: skip(s, 2); break;
        case 0x0016: s->ch_extra = (float)rs16(s) / 4096; break;
        case 0x001A: { unsigned r = r16(s), g = r16(s), b = r16(s); s->fg = luma(r, g, b); break; }
        case 0x001B: { unsigned r = r16(s), g = r16(s), b = r16(s); s->bg = luma(r, g, b); break; }
        case 0x001D: case 0x001F: skip(s, 6); break;
        case 0x0020: s->pn_v = rs16(s); s->pn_h_pos = rs16(s); /* fall through */
        case 0x0021: { int v = rs16(s), h = rs16(s); line_to(s, v, h); break; }
        case 0x0022: s->pn_v = rs16(s); s->pn_h_pos = rs16(s); /* fall through */
        case 0x0023: { int h = (int8_t)r8(s), v = (int8_t)r8(s); line_to(s, s->pn_v + v, s->pn_h_pos + h); break; }
        case 0x0028: s->tx_v = rs16(s); s->tx_h = rs16(s); text(s, r8(s)); break;
        case 0x0029: s->tx_h = (int16_t)(s->tx_h + r8(s)); text(s, r8(s)); break;
        case 0x002A: s->tx_v = (int16_t)(s->tx_v + r8(s)); text(s, r8(s)); break;
        case 0x002B: s->tx_h = (int16_t)(s->tx_h + r8(s)); s->tx_v = (int16_t)(s->tx_v + r8(s));
                     text(s, r8(s)); break;
        case 0x002C: {                                  // the font's name
            size_t n = r16(s);
            qdp_buf_t g = qbsub(s->b, s->o, n);
            skip(s, n);
            if (g.n >= 3 && (size_t)g.p[2] + 3 <= g.n) {
                s->name_id = qbs16(g, 0);
                memcpy(s->name, g.p + 2, (size_t)g.p[2] + 1);
                s->font_id = -1;
            }
            break;
        }
        case 0x002E: {                                  // the glyph state: fractional widths
            size_t n = r16(s);
            s->fract = n >= 3 && qb8(s->b, s->o + 2);
            skip(s, n);
            break;
        }
        case 0x0090: case 0x0091: case 0x0098: case 0x0099: case 0x009A: case 0x009B:
            bits(s, op);
            break;
        case 0x00A0: skip(s, 2); break;
        case 0x00A1: skip(s, 2); skip(s, r16(s)); break;
        case 0x0C00: skip(s, 24); break;
        case 0x8200: case 0x8201: note(s, &notes->skipped); skip(s, r32(s)); break;
        default:
            // Every other opcode says how much to pass over by its number.
            if ((op >= 0x24 && op <= 0x2F) || (op >= 0x92 && op <= 0x9F) || (op >= 0xA2 && op <= 0xAF))
                skip(s, r16(s));
            else if (op >= 0xD0 && op <= 0xFE) skip(s, r32(s));
            else if (op >= 0x0100 && op < 0x8000) skip(s, (size_t)(op >> 8) * 2);
            else if (op >= 0x8100) skip(s, r32(s));
            break;
        }
    next:
        s->o += s->o & 1;                               // an opcode starts on an even byte
    }
    note(s, &notes->cut);
}
