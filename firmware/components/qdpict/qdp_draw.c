// SPDX-License-Identifier: GPL-3.0-or-later
// QuickDraw's shapes at the printer's dots: spans through the clip region, into one band of
// gray. A dot belongs to a shape when its center does.
#include "qdp_int.h"
#include <math.h>

// ------------------------------------------------------------- transfer modes

static uint8_t umin(uint8_t a, uint8_t b) { return a < b ? a : b; }
static uint8_t umax(uint8_t a, uint8_t b) { return a > b ? a : b; }

// One bit of a pattern, a bitmap or a letter: set takes the foreground.
static uint8_t mix_bit(int mode, int set, uint8_t dst, uint8_t fg, uint8_t bg)
{
    if (mode >= 32) {
        switch (mode) {
        case 36: return set ? fg : dst;                   // transparent
        case 50: return set ? (uint8_t)(255 - dst) : dst; // hilite
        case 49: return set ? (uint8_t)((fg + bg) / 2) : dst;   // grayishTextOr
        default: return qdp_mix(mode, set ? fg : bg, dst, fg, bg);
        }
    }
    if (mode & 4) set = !set;
    switch (mode & 3) {
    case 0:  return set ? fg : bg;
    case 1:  return set ? fg : dst;
    case 2:  return set ? (uint8_t)(255 - dst) : dst;
    default: return set ? bg : dst;
    }
}

// A pixel that has a gray of its own.
uint8_t qdp_mix(int mode, uint8_t src, uint8_t dst, uint8_t fg, uint8_t bg)
{
    (void)fg;
    if (mode >= 32) {
        switch (mode) {
        case 32: return (uint8_t)((src + dst) / 2);       // blend
        case 33: case 34: return (uint8_t)(src + dst > 255 ? 255 : src + dst);
        case 35: case 38: return (uint8_t)(dst > src ? dst - src : 0);
        case 36: return src == bg ? dst : src;
        case 37: return umax(src, dst);
        case 39: return umin(src, dst);
        default: return src;
        }
    }
    if (mode & 4) src = (uint8_t)(255 - src);
    switch (mode & 3) {
    case 0:  return src;
    case 1:  return umin(src, dst);
    case 2:  return (uint8_t)(dst ^ (255 - src));
    default: return umax(dst, (uint8_t)(255 - src));
    }
}

// ------------------------------------------------------------- regions

void qdp_rgn_set(qdp_rgn_t *r, qdp_buf_t d)
{
    r->d = d;
    r->pos = 10;
    r->y = -32768;
    r->n = 0;
}

// Toggles x in the sorted list: twice is none.
static void rgn_toggle(qdp_rgn_t *r, int16_t x)
{
    int i = r->n;
    while (i > 0 && r->x[i - 1] > x) i--;
    if (i > 0 && r->x[i - 1] == x) {
        memmove(r->x + i - 1, r->x + i, (size_t)(r->n - i) * sizeof r->x[0]);
        r->n--;
    } else if (r->n < QDP_RGN_X) {
        memmove(r->x + i + 1, r->x + i, (size_t)(r->n - i) * sizeof r->x[0]);
        r->x[i] = x;
        r->n++;
    }
}

// The region's inversion points at picture row y.
static void rgn_seek(qdp_rgn_t *r, int y)
{
    if (r->d.n <= 10) {                 // a rectangle
        r->n = 0;
        if (r->d.n == 10 && y >= qbs16(r->d, 2) && y < qbs16(r->d, 6) &&
            qbs16(r->d, 4) < qbs16(r->d, 8)) {
            r->x[0] = qbs16(r->d, 4);
            r->x[1] = qbs16(r->d, 8);
            r->n = 2;
        }
        return;
    }
    if (y < r->y) qdp_rgn_set(r, r->d);
    while (r->pos + 2 <= r->d.n) {
        int ry = qbs16(r->d, r->pos);
        if (ry == 0x7FFF || ry > y) break;
        r->pos += 2;
        while (r->pos + 2 <= r->d.n) {
            int16_t x = qbs16(r->d, r->pos);
            r->pos += 2;
            if (x == 0x7FFF) break;
            rgn_toggle(r, x);
        }
    }
    r->y = y;
}

static int rgn_has(const qdp_rgn_t *r, int x)
{
    int in = 0;
    for (int i = 0; i < r->n && r->x[i] <= x; i++) in = !in;
    return in;
}

// ------------------------------------------------------------- the clip

void qdp_clip_changed(qdp_draw_t *d) { d->clip_ok = 0; }

static int row_q(const qdp_draw_t *d, int y)
{
    return qfloor(((float)y + 0.5f) / d->s + d->top) + d->oy;
}
// The first dot whose center is at or past v.
static int dot(float v)
{
    if (v < -30000) return -30000;
    if (v > 30000) return 30000;
    return qceil(v - 0.5f);
}

int qdp_clip_row(qdp_draw_t *d, int y)
{
    if (d->clip_ok && d->clip_y == y) return d->clip_n;
    int q = row_q(d, y), n = 0;
    rgn_seek(d->clip, q);
    const qdp_rgn_t *m = d->mask->d.p ? d->mask : NULL;
    if (m) rgn_seek(d->mask, q);
    for (int i = 0; i + 1 < d->clip->n && n < QDP_SPANS; i += 2) {
        int a = dot(qdp_tx(d, d->clip->x[i])), b = dot(qdp_tx(d, d->clip->x[i + 1]));
        if (a < d->x0) a = d->x0;
        if (b > d->x1) b = d->x1;
        if (a >= b) continue;
        if (!m) {
            d->spans[n++] = (qdp_span_t){ a, b };
            continue;
        }
        for (int j = 0; j + 1 < m->n && n < QDP_SPANS; j += 2) {
            int c = dot(qdp_tx(d, m->x[j])), e = dot(qdp_tx(d, m->x[j + 1]));
            if (c < a) c = a;
            if (e > b) e = b;
            if (c < e) d->spans[n++] = (qdp_span_t){ c, e };
        }
    }
    d->clip_y = y;
    d->clip_n = n;
    d->clip_ok = 1;
    return n;
}

static void run(qdp_draw_t *d, int y, int a, int b, const qdp_paint_t *p)
{
    uint8_t *px = d->px + (size_t)(y - d->y0) * (size_t)(d->x1 - d->x0) - d->x0;
    if (p->solid && (p->mode == 0 || p->mode == 1)) {
        memset(px + a, p->fg, (size_t)(b - a));
        return;
    }
    if (p->solid) {
        for (int x = a; x < b; x++) px[x] = mix_bit(p->mode, 1, px[x], p->fg, p->bg);
        return;
    }
    const int row = row_q(d, y) & 7;
    const int16_t *qx = d->qx - d->x0;
    if (p->tiled) {
        for (int x = a; x < b; x++)
            px[x] = qdp_mix(p->mode, p->tile[row * 8 + ((qx[x] + d->ox) & 7)], px[x], p->fg, p->bg);
        return;
    }
    const uint8_t bits = p->pat[row];
    for (int x = a; x < b; x++)
        px[x] = mix_bit(p->mode, bits >> (7 - ((qx[x] + d->ox) & 7)) & 1, px[x], p->fg, p->bg);
}

void qdp_span(qdp_draw_t *d, int y, int a, int b, const qdp_paint_t *p)
{
    if (y < d->y0 || y >= d->y1 || a >= b || b <= d->x0 || a >= d->x1) return;
    int n = qdp_clip_row(d, y);
    for (int i = 0; i < n; i++) {
        int s = d->spans[i].a > a ? d->spans[i].a : a;
        int e = d->spans[i].b < b ? d->spans[i].b : b;
        if (s < e) run(d, y, s, e, p);
    }
}

// The rows of the band a shape from y0 to y1 touches.
static int rows(const qdp_draw_t *d, float y0, float y1, int *a, int *b)
{
    *a = dot(y0);
    *b = dot(y1);
    if (*a < d->y0) *a = d->y0;
    if (*b > d->y1) *b = d->y1;
    return *a < *b;
}

void qdp_box(qdp_draw_t *d, float x0, float y0, float x1, float y1, const qdp_paint_t *p)
{
    int a, b;
    if (!rows(d, y0, y1, &a, &b)) return;
    for (int y = a; y < b; y++) qdp_span(d, y, dot(x0), dot(x1), p);
}

// ------------------------------------------------------------- shapes

// Where the row through yc crosses a rectangle with corners of rx by ry (an oval's are its
// halves). 0 when it misses.
static int across(float l, float t, float r, float b, float rx, float ry, float yc,
                  float *xa, float *xb)
{
    if (l >= r || yc < t || yc >= b) return 0;
    if (rx > (r - l) / 2) rx = (r - l) / 2;
    if (ry > (b - t) / 2) ry = (b - t) / 2;
    float in = 0;
    if (rx > 0 && ry > 0) {
        float v = yc < t + ry ? t + ry - yc : yc > b - ry ? yc - (b - ry) : 0;
        v /= ry;
        if (v > 0) in = rx * (1 - sqrtf(v < 1 ? 1 - v * v : 0));
    }
    *xa = l + in;
    *xb = r - in;
    return *xa < *xb;
}

void qdp_shape(qdp_draw_t *d, int kind, qdp_rect_t q, int ow, int oh, int start, int arc,
               int frame, float pw, float ph, const qdp_paint_t *p)
{
    float l = qdp_tx(d, q.l), r = qdp_tx(d, q.r), t = qdp_ty(d, q.t), b = qdp_ty(d, q.b);
    if (l >= r || t >= b) return;
    int y0, y1;
    if (!rows(d, t, b, &y0, &y1)) return;
    float rx = 0, ry = 0;
    if (kind == QDP_RRECT) { rx = (float)ow * d->s / 2; ry = (float)oh * d->s / 2; }
    if (kind == QDP_OVAL || kind == QDP_ARC) { rx = (r - l) / 2; ry = (b - t) / 2; }
    pw *= d->s;
    ph *= d->s;
    // The wedge: QuickDraw's angles run clockwise from 12 o'clock, on the rectangle made square.
    if (arc < 0) { start += arc; arc = -arc; }
    if (kind == QDP_ARC && arc == 0) return;
    const float deg = 3.14159265f / 180, cx = (l + r) / 2, cy = (t + b) / 2;
    const float a0 = (float)(start % 360) * deg, a1 = a0 + (float)arc * deg;
    const float ux = sinf(a0), uy = -cosf(a0), vx = sinf(a1), vy = -cosf(a1);
    const int wedge = kind == QDP_ARC && arc < 360;
    for (int y = y0; y < y1; y++) {
        const float yc = (float)y + 0.5f;
        float xa, xb, ia = 0, ib = 0;
        if (!across(l, t, r, b, rx, ry, yc, &xa, &xb)) continue;
        int hole = frame && across(l + pw, t + ph, r - pw, b - ph, rx > pw ? rx - pw : 0,
                                   ry > ph ? ry - ph : 0, yc, &ia, &ib);
        int s[2][2] = { { dot(xa), dot(hole ? ia : xb) }, { dot(ib), dot(xb) } };
        for (int k = 0; k < 1 + hole; k++) {
            if (!wedge) {
                qdp_span(d, y, s[k][0], s[k][1], p);
                continue;
            }
            const float ny = (yc - cy) / (b - t);
            int from = s[k][0], open = 0;
            for (int x = s[k][0]; x <= s[k][1]; x++) {
                int in = 0;
                if (x < s[k][1]) {
                    const float nx = ((float)x + 0.5f - cx) / (r - l);
                    const int past = ux * ny - uy * nx >= 0, ahead = nx * vy - ny * vx >= 0;
                    in = arc <= 180 ? past && ahead : past || ahead;
                }
                if (in && !open) from = x;
                if (!in && open) qdp_span(d, y, from, x, p);
                open = in;
            }
        }
    }
}

void qdp_region(qdp_draw_t *d, qdp_buf_t rgn, int frame, int pw, int ph, const qdp_paint_t *p)
{
    int y0, y1;
    if (rgn.n < 10 || !rows(d, qdp_ty(d, qbs16(rgn, 2)), qdp_ty(d, qbs16(rgn, 6)), &y0, &y1)) return;
    qdp_rgn_set(d->shape, rgn);
    if (frame) {
        qdp_rgn_set(d->above, rgn);
        qdp_rgn_set(d->below, rgn);
    }
    for (int y = y0; y < y1; y++) {
        const int q = row_q(d, y);
        rgn_seek(d->shape, q);
        if (frame) {
            rgn_seek(d->above, q - ph);
            rgn_seek(d->below, q + ph);
        }
        for (int i = 0; i + 1 < d->shape->n; i += 2) {
            const int a = d->shape->x[i], b = d->shape->x[i + 1];
            if (!frame) {
                qdp_span(d, y, dot(qdp_tx(d, (float)a)), dot(qdp_tx(d, (float)b)), p);
                continue;
            }
            for (int x = a; x < b; x++)
                if (x < a + pw || x >= b - pw || !rgn_has(d->above, x) || !rgn_has(d->below, x))
                    qdp_span(d, y, dot(qdp_tx(d, (float)x)), dot(qdp_tx(d, (float)x + 1)), p);
        }
    }
}

// ------------------------------------------------------------- outlines

void qdp_edge(qdp_draw_t *d, float x0, float y0, float x1, float y1)
{
    if (d->n_edge < QDP_EDGES) d->edge[d->n_edge++] = (qdp_edge_t){ x0, y0, x1, y1 };
}

void qdp_fill(qdp_draw_t *d, int nonzero, float dx, float dy, float widen, const qdp_paint_t *p)
{
    float top = 1e9f, bot = -1e9f;
    for (int i = 0; i < d->n_edge; i++) {
        const qdp_edge_t *e = &d->edge[i];
        const float lo = e->y0 < e->y1 ? e->y0 : e->y1, hi = e->y0 < e->y1 ? e->y1 : e->y0;
        if (lo < top) top = lo;
        if (hi > bot) bot = hi;
    }
    int y0, y1;
    if (top >= bot || !rows(d, top + dy, bot + dy, &y0, &y1)) return;
    qdp_cross_t *c = d->cross;
    for (int y = y0; y < y1; y++) {
        const float yc = (float)y + 0.5f - dy;
        int n = 0;
        for (int i = 0; i < d->n_edge && n < QDP_CROSS; i++) {
            const qdp_edge_t *e = &d->edge[i];
            const int up = e->y0 <= yc && e->y1 > yc, down = e->y1 <= yc && e->y0 > yc;
            if (!up && !down) continue;
            const float x = e->x0 + (yc - e->y0) * (e->x1 - e->x0) / (e->y1 - e->y0);
            int j = n++;
            while (j > 0 && c[j - 1].x > x) { c[j] = c[j - 1]; j--; }
            c[j].x = x;
            c[j].dir = up ? 1 : -1;
        }
        int w = 0;
        for (int i = 0; i + 1 < n; i++) {
            w = nonzero ? w + c[i].dir : !w;
            if (w) qdp_span(d, y, dot(c[i].x + dx), dot(c[i + 1].x + dx + widen), p);
        }
    }
}

// The pen, a rectangle hanging below and right of its point, dragged from one end to the other.
void qdp_line(qdp_draw_t *d, float x0, float y0, float x1, float y1, float pw, float ph,
              const qdp_paint_t *p)
{
    if (pw <= 0 || ph <= 0) return;
    if (y0 > y1) { float t = x0; x0 = x1; x1 = t; t = y0; y0 = y1; y1 = t; }
    const float ax = qdp_tx(d, x0), ay = qdp_ty(d, y0), bx = qdp_tx(d, x1), by = qdp_ty(d, y1);
    pw *= d->s;
    ph *= d->s;
    if (ay == by || ax == bx) {
        qdp_box(d, ax < bx ? ax : bx, ay, (ax < bx ? bx : ax) + pw, by + ph, p);
        return;
    }
    const float h[6][2] = {
        { ax, ay }, { ax + pw, ay },
        { bx > ax ? bx + pw : ax + pw, bx > ax ? by : ay + ph },
        { bx + pw, by + ph }, { bx, by + ph },
        { bx > ax ? ax : bx, bx > ax ? ay + ph : by },
    };
    d->n_edge = 0;
    for (int i = 0; i < 6; i++) {
        const float *a = h[i], *b = h[(i + 1) % 6];
        qdp_edge(d, a[0], a[1], b[0], b[1]);
    }
    qdp_fill(d, 1, 0, 0, 0, p);
}
