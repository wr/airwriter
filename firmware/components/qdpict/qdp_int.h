// SPDX-License-Identifier: GPL-3.0-or-later
// qdpict's parts, for each other. See include/qdpict.h.
#pragma once
#include "qdpict.h"
#include "bigmem.h"
#include <string.h>

// An sfnt made smaller in place, by what is never read from it: its new length (qdp_slim.c).
size_t qdp_slim(uint8_t *d, size_t n);

// The spool file's color images made gray as they come, and the page offsets put right once it is
// all in (qdp_gray.c).
void qdp_gray(qdp_recv_t *r);
void qdp_gray_end(qdp_recv_t *r);

enum { QDP_FIRST_PAGE = 132 };    // where it is in a spool file

// ---- Big-endian reads that cannot leave the buffer: 0 past its end.
typedef struct { const uint8_t *p; size_t n; } qdp_buf_t;
static inline uint8_t  qb8(qdp_buf_t b, size_t o)  { return o < b.n ? b.p[o] : 0; }
static inline uint16_t qb16(qdp_buf_t b, size_t o)
{
    return b.n >= 2 && o <= b.n - 2 ? (uint16_t)(b.p[o] << 8 | b.p[o + 1]) : 0;
}
static inline int16_t  qbs16(qdp_buf_t b, size_t o) { return (int16_t)qb16(b, o); }
static inline uint32_t qb32(qdp_buf_t b, size_t o)
{
    return b.n >= 4 && o <= b.n - 4 ? (uint32_t)b.p[o] << 24 | (uint32_t)b.p[o + 1] << 16 |
                                      (uint32_t)b.p[o + 2] << 8 | b.p[o + 3] : 0;
}
// n bytes at o, or an empty buffer.
static inline qdp_buf_t qbsub(qdp_buf_t b, size_t o, size_t n)
{
    qdp_buf_t r = { NULL, 0 };
    if (o <= b.n && n <= b.n - o) { r.p = b.p + o; r.n = n; }
    return r;
}

// ---- Color as its gray, and image rows
static inline uint8_t qdp_luma(unsigned r, unsigned g, unsigned b)     // 16-bit parts
{
    return (uint8_t)((r * 77u + g * 151u + b * 28u) >> 16);
}
// Pixel x of an unpacked row, w wide, of an image with no color table: 32 or 16 bits, or the 8 of
// one that qdp_gray.c made gray.
static inline uint8_t qdp_direct(const uint8_t *r, int size, int pack, int comps, int w, int x)
{
    if (size == 8) return r[x];
    if (size == 16) {
        const unsigned c = (unsigned)r[x * 2] << 8 | r[x * 2 + 1];
        return qdp_luma((c >> 10 & 31) * 2114u, (c >> 5 & 31) * 2114u, (c & 31) * 2114u);
    }
    if (pack == 4) {                                    // its reds, then its greens, its blues
        const uint8_t *c = r + (comps == 4 ? w : 0) + x;
        return qdp_luma(c[0] * 257u, c[w] * 257u, c[2 * w] * 257u);
    }
    const uint8_t *c = r + (pack == 2 ? x * 3 : x * 4 + 1);
    return qdp_luma(c[0] * 257u, c[1] * 257u, c[2] * 257u);
}
// PackBits, a unit of 1 or 2 bytes, into row: want bytes, the rest left as they are.
static inline void qdp_unpack(uint8_t *row, qdp_buf_t in, size_t want, size_t unit)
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
            memcpy(row + w, in.p + o, take);
            w += take;
            o += n;
        } else {
            if (in.n - o < unit) return;
            for (size_t i = 0; i < n && w < want; i++) row[w++] = in.p[o + i % unit];
            o += unit;
        }
    }
}

static inline int qfloor(float v) { int i = (int)v; return (float)i > v ? i - 1 : i; }
static inline int qceil(float v)  { int i = (int)v; return (float)i < v ? i + 1 : i; }

// ---- The resource file (qdp_rsrc.c)
// A resource's data by type and ID, or by type and name (Pascal string, id then ignored).
qdp_buf_t qdp_rsrc(qdp_buf_t fork, const char type[4], int id);
int       qdp_rsrc_named(qdp_buf_t fork, const char type[4], const uint8_t *pname, int *id);
// The first of a type, for a last resort.
int       qdp_rsrc_first(qdp_buf_t fork, const char type[4], int *id);

// ---- Drawing (qdp_draw.c)
typedef struct { float x0, y0, x1, y1; } qdp_edge_t;
typedef struct { float x; int dir; } qdp_cross_t;

enum { QDP_RGN_X = 1024, QDP_SPANS = 514, QDP_EDGES = 1500, QDP_CROSS = 256 };

// A QuickDraw region, read a row at a time.
typedef struct {
    qdp_buf_t d;                  // from its size word
    size_t    pos;
    int       y;                  // the picture row x[] is for
    int       n;
    int16_t   x[QDP_RGN_X];       // inversion points, sorted
} qdp_rgn_t;

typedef struct { int a, b; } qdp_span_t;

// What a shape is filled with.
typedef struct {
    int     mode;                 // a QuickDraw transfer mode, 0-7 (patterns' less 8) or 32 up
    int     solid;                // every pixel is a set one
    uint8_t pat[8];
    int     tiled;                // tile[], gray, instead of pat
    uint8_t tile[64];
    uint8_t fg, bg;
} qdp_paint_t;

// The part of the page being drawn, in dots of the picture's own way up.
typedef struct {
    int      x0, y0, x1, y1;
    uint8_t *px;                  // 0 black, x1 - x0 a row
    int16_t *qx;                  // each column's picture x, ahead of the origin
    float    s;                   // dots a picture unit
    float    left, top;           // the paper's corner, in picture units
    int      ox, oy;              // the picture's Origin
    qdp_rgn_t *clip, *mask, *shape, *above, *below;   // mask NULL-data when none
    int      clip_y, clip_n;      // the row spans[] is for
    int      clip_ok;
    qdp_span_t spans[QDP_SPANS];
    qdp_edge_t *edge;             // QDP_EDGES
    int      n_edge;
    qdp_cross_t cross[QDP_CROSS]; // a row's, here and not on the rip task's small stack
} qdp_draw_t;

static inline float qdp_tx(const qdp_draw_t *d, float x) { return (x - d->left - (float)d->ox) * d->s; }
static inline float qdp_ty(const qdp_draw_t *d, float y) { return (y - d->top - (float)d->oy) * d->s; }

typedef struct { int16_t t, l, b, r; } qdp_rect_t;
enum { QDP_RECT, QDP_RRECT, QDP_OVAL, QDP_ARC };

uint8_t qdp_mix(int mode, uint8_t src, uint8_t dst, uint8_t fg, uint8_t bg);   // a gray source
void qdp_rgn_set(qdp_rgn_t *r, qdp_buf_t d);
void qdp_clip_changed(qdp_draw_t *d);
int  qdp_clip_row(qdp_draw_t *d, int y);                  // spans[] for a dot row; how many
void qdp_span(qdp_draw_t *d, int y, int a, int b, const qdp_paint_t *p);
void qdp_box(qdp_draw_t *d, float x0, float y0, float x1, float y1, const qdp_paint_t *p);
// frame: only the pen's width inside the edge. An arc's angles are QuickDraw's.
void qdp_shape(qdp_draw_t *d, int kind, qdp_rect_t r, int ow, int oh, int start, int arc,
               int frame, float pw, float ph, const qdp_paint_t *p);
void qdp_region(qdp_draw_t *d, qdp_buf_t rgn, int frame, int pw, int ph, const qdp_paint_t *p);
void qdp_line(qdp_draw_t *d, float x0, float y0, float x1, float y1, float pw, float ph,
              const qdp_paint_t *p);
// The edges gathered since n_edge was 0, in dots.
void qdp_edge(qdp_draw_t *d, float x0, float y0, float x1, float y1);
void qdp_fill(qdp_draw_t *d, int nonzero, float dx, float dy, float widen, const qdp_paint_t *p);

// ---- Fonts (qdp_font.c)
typedef struct {
    int       ok;                 // an outline (1) or a bitmap (2) was found
    int       id;                 // the FOND asked for
    int       size, face;         // as asked for
    int       own_bold, own_italic;   // the face is the font's own
    qdp_buf_t d;                  // the sfnt or the FONT
    // an outline's
    qdp_buf_t cmap, glyf, loca, hmtx, hdmx;
    int       upem, long_loca, n_hm, n_glyph;
    // a bitmap's
    int       strike;             // its size
} qdp_font_t;

// Finds font `id` (name, a Pascal string or NULL, when the ID is not in the file). 0, or 1 when
// another had to stand in, or -1 with none at all.
int   qdp_font_find(qdp_font_t *f, qdp_buf_t fork, int id, const uint8_t *name, int size, int face);
// A character's width: in ems of the font at its own shape, and in whole picture units as an app
// on a 72 dpi screen was told, before any made-up bold.
float qdp_font_adv(const qdp_font_t *f, uint8_t c);
int   qdp_font_screen(const qdp_font_t *f, uint8_t c);
// Draws one with its origin at (x, y) dots; w and h are the dots in an em each way. 0, or -1
// when it has none.
int   qdp_font_draw(const qdp_font_t *f, qdp_draw_t *d, uint8_t c, float x, float y,
                    float w, float h, int face, const qdp_paint_t *p);

// ---- The picture (qdp_pict.c)
typedef struct qdp_play qdp_play_t;
size_t qdp_play_size(void);
// Plays a picture (from its size word) into d. fork is the fonts' file.
void   qdp_play(qdp_play_t *s, qdp_draw_t *d, qdp_buf_t pict, qdp_buf_t fork, qdp_notes_t *notes);
