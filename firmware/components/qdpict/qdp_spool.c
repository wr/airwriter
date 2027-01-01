// SPDX-License-Identifier: GPL-3.0-or-later
// The spool file's pages, drawn a band at a time and given as URF. See include/qdpict.h.
#include "qdp_int.h"

// COPIES: where the driver leaves its dialog's Copies, a field of its own. iCopies, at 66,
// always says 1.
// SOURCE: the first sheet's paper source and the others', a byte each: 0 by hand, 1 the cassette.
enum { PRINT_REC = 12, COPIES = 46, SOURCE = 54, FIRST_PAGE = QDP_FIRST_PAGE, URF_ROW_CAP = 3600 * 2 };

struct qdp {
    qdp_buf_t   spool, fork;
    qdp_info_t  info;
    qdp_notes_t notes;
    float       left, top, s;       // the paper's corner in picture units, and dots a unit
    qdp_draw_t  draw;
    qdp_rgn_t   rgn[5];
    qdp_play_t *play;
    uint8_t    *room;               // the caller's, taken from the start; the rest is off the heap
    size_t      room_n, room_used;
    int         rows;               // in a band: QDP_BAND or fewer
    uint8_t    *band;               // those rows of the sheet, or columns of a sideways page
    uint8_t    *line;               // a sideways page's row
    int         band_page;          // what is in band[]: the page, and its first row
    int32_t     band_row;
    // The URF being read.
    int         page;               // -1 the file header
    int         copy;               // the copies before it
    int32_t     row;                // -1 the page header
    uint8_t     out[URF_ROW_CAP];
    size_t      out_n, out_o;
};

// Page n's picture, from its size word; empty when the file does not hold it. Each page is
// followed by where it starts, so they are found from the last back.
static qdp_buf_t page_pict(const qdp_t *q, int n)
{
    size_t end = q->spool.n - 4, at = qb32(q->spool, end);
    for (int i = q->info.pages - 1; i > n; i--) {
        if (at < FIRST_PAGE || at + 4 >= end) return (qdp_buf_t){ NULL, 0 };
        end = at - 4;
        at = qb32(q->spool, end);
    }
    if (at < FIRST_PAGE || at + 4 >= end) return (qdp_buf_t){ NULL, 0 };
    return qbsub(q->spool, at + 4, end - at - 4);
}

// Every page is there: the chain of starts runs back to the first page's place, and a version 2
// picture (its size word, its frame, then 0011 02FF) is at each.
static int pages_there(const qdp_t *q)
{
    size_t end = q->spool.n - 4;
    for (int i = q->info.pages - 1; i >= 0; i--) {
        const size_t at = qb32(q->spool, end);
        if (at < FIRST_PAGE || at + 4 >= end || qb32(q->spool, at + 14) != 0x001102FF) return 0;
        if (!i) return at == FIRST_PAGE;
        end = at - 4;
    }
    return 0;
}

// A sheet's dots by its size in points, near enough: the ones a page's URF can say.
static void sheet_dots(float w, float h, uint32_t *dw, uint32_t *dh)
{
    static const uint16_t known[][4] = {        // points, dots
        { 612, 792, 2550, 3300 }, { 612, 1008, 2550, 4200 }, { 595, 842, 2480, 3508 },
        { 516, 729, 2150, 3035 }, { 499, 709, 2079, 2953 }, { 522, 756, 2175, 3150 },
        { 540, 720, 2250, 3000 }, { 420, 595, 1748, 2480 },
    };
    for (size_t i = 0; i < sizeof known / sizeof known[0]; i++) {
        const float ew = w - known[i][0], eh = h - known[i][1];
        if (ew > -5 && ew < 5 && eh > -5 && eh < 5) {
            *dw = known[i][2];
            *dh = known[i][3];
            return;
        }
    }
    *dw = (uint32_t)(w * QDP_DPI / 72 + 0.5f);
    *dh = (uint32_t)(h * QDP_DPI / 72 + 0.5f);
}

int qdp_by_hand(const uint8_t *spool, size_t n)
{
    return n >= FIRST_PAGE && !spool[PRINT_REC + SOURCE] && !spool[PRINT_REC + SOURCE + 1];
}

// From the caller's room while it lasts, then the heap; the band alone never from the small one.
static void *take(qdp_t *q, size_t n, int band)
{
    n = (n + 7) & ~(size_t)7;
    if (q->room && n <= q->room_n - q->room_used) {
        q->room_used += n;
        return q->room + q->room_used - n;
    }
    return band ? big_malloc_only(n) : big_malloc(n);
}

static void give(const qdp_t *q, void *p)
{
    const uintptr_t at = (uintptr_t)p, room = (uintptr_t)q->room;
    if (!q->room || at < room || at >= room + q->room_n) free(p);
}

qdp_t *qdp_open(const uint8_t *spool, size_t n, const uint8_t *fonts, size_t fn, int *err)
{
    return qdp_open_in(spool, n, fonts, fn, NULL, 0, err);
}

qdp_t *qdp_open_in(const uint8_t *spool, size_t n, const uint8_t *fonts, size_t fn, void *room,
                   size_t room_len, int *err)
{
    int e = QDP_E_FILE;
    qdp_t *q = NULL;
    qdp_buf_t f = { spool, spool ? n : 0 };
    const uint32_t pages = qb32(f, 8);
    if (n < FIRST_PAGE + 8 || pages < 1 || pages > 2000) goto fail;
    // Paper: TPrint's rPaper; Scale makes it that much bigger or smaller than the sheet.
    const int t = qbs16(f, PRINT_REC + 16), l = qbs16(f, PRINT_REC + 18);
    const int b = qbs16(f, PRINT_REC + 20), r = qbs16(f, PRINT_REC + 22);
    const int vres = qbs16(f, PRINT_REC + 4), hres = qbs16(f, PRINT_REC + 6);
    if (b <= t || r <= l || vres < 1 || hres != vres) goto fail;
    int pct = qb16(f, PRINT_REC + 50);
    if (pct < 5 || pct > 999) pct = 100;
    const int wide = r - l > b - t;
    // The page at 100 percent, in points, short side across.
    const float k = 72.0f / (float)vres * (float)pct / 100;
    const float pw = (float)(wide ? b - t : r - l) * k, ph = (float)(wide ? r - l : b - t) * k;
    e = QDP_E_NOMEM;
    // The job itself goes first in the room, when it fits there.
    const size_t off = room ? (size_t)(-(uintptr_t)room & 7) : 0;
    const size_t mine = (sizeof *q + 7) & ~(size_t)7;
    const int in = room && room_len >= off + mine;
    q = in ? memset((uint8_t *)room + off, 0, sizeof *q) : big_calloc(1, sizeof *q);
    if (!q) goto fail;
    if (in) {
        q->room = (uint8_t *)room + off;
        q->room_n = room_len - off;
        q->room_used = mine;
    }
    q->spool = f;
    q->fork = (qdp_buf_t){ fonts, fonts ? fn : 0 };
    q->info = (qdp_info_t){ .pages = (int)pages, .copies = qb16(f, PRINT_REC + COPIES), .landscape = wide,
                            .percent = pct };
    if (q->info.copies < 1 || q->info.copies > 999) q->info.copies = 1;
    sheet_dots(pw, ph, &q->info.sheet_w, &q->info.sheet_h);
    e = QDP_E_FILE;
    if (q->info.sheet_w < 300 || q->info.sheet_w > 3600 || q->info.sheet_h < 300 ||
        q->info.sheet_h > 6000) goto fail;
    q->s = k * QDP_DPI / 72;
    q->left = (float)l;
    q->top = (float)t;
    // The picture's own side that runs along a band.
    const size_t along = q->info.sheet_w;
    e = QDP_E_NOMEM;
    q->play = take(q, qdp_play_size(), 0);
    static const uint8_t tries[] = { QDP_BAND, 24, 16, 8 };
    for (size_t i = 0; !q->band && i < sizeof tries; i++) {
        q->rows = tries[i];
        q->band = take(q, along * (size_t)q->rows, 1);
    }
    q->line = take(q, q->info.sheet_w, 0);
    q->draw.qx = take(q, (wide ? (size_t)q->rows : along) * sizeof(int16_t), 0);
    q->draw.edge = take(q, QDP_EDGES * sizeof(qdp_edge_t), 0);
    if (!q->play || !q->band || !q->line || !q->draw.qx || !q->draw.edge) goto fail;
    q->info.rows = q->rows;
    if (!pages_there(q)) {              // or the lost ones would print blank
        e = QDP_E_FILE;
        goto fail;
    }
    q->info.room = q->room ? off + q->room_used : 0;
    q->draw.clip = &q->rgn[0];
    q->draw.mask = &q->rgn[1];
    q->draw.shape = &q->rgn[2];
    q->draw.above = &q->rgn[3];
    q->draw.below = &q->rgn[4];
    q->draw.px = q->band;
    q->draw.s = q->s;
    q->draw.left = q->left;
    q->draw.top = q->top;
    q->band_page = -1;
    q->page = -1;
    if (err) *err = QDP_OK;
    return q;
fail:
    qdp_free(q);
    if (err) *err = e;
    return NULL;
}

void qdp_free(qdp_t *q)
{
    if (!q) return;
    give(q, q->play);
    give(q, q->band);
    give(q, q->line);
    give(q, q->draw.qx);
    give(q, q->draw.edge);
    give(q, q);
}

void qdp_info(const qdp_t *q, qdp_info_t *o) { *o = q->info; }
void qdp_notes(const qdp_t *q, qdp_notes_t *o) { *o = q->notes; }

static void draw_band(qdp_t *q, int page, int32_t first)
{
    qdp_draw_t *d = &q->draw;
    if (q->info.landscape) {            // a strip down the picture, turned as it is read
        d->x0 = first;
        d->x1 = first + q->rows;
        d->y0 = 0;
        d->y1 = (int)q->info.sheet_w;
    } else {
        d->x0 = 0;
        d->x1 = (int)q->info.sheet_w;
        d->y0 = first;
        d->y1 = first + q->rows;
    }
    for (int x = d->x0; x < d->x1; x++)
        d->qx[x - d->x0] = (int16_t)qfloor(((float)x + 0.5f) / q->s + q->left);
    memset(q->band, 0xFF, (size_t)q->info.sheet_w * (size_t)q->rows);
    qdp_buf_t p = page_pict(q, page);
    if (p.p) qdp_play(q->play, d, p, q->fork, &q->notes);
    else if (first == 0) q->notes.cut++;
    q->band_page = page;
    q->band_row = first;
}

const uint8_t *qdp_row(qdp_t *q, int page, uint32_t row)
{
    if (page < 0 || page >= q->info.pages || row >= q->info.sheet_h) return NULL;
    const int32_t first = (int32_t)(row - row % (uint32_t)q->rows);
    if (q->band_page != page || q->band_row != first) draw_band(q, page, first);
    const uint32_t in = row - (uint32_t)first, w = q->info.sheet_w;
    if (!q->info.landscape) return q->band + (size_t)in * w;
    // The picture's top runs down the sheet's right side.
    for (uint32_t x = 0; x < w; x++) q->line[x] = q->band[(size_t)(w - 1 - x) * (size_t)q->rows + in];
    return q->line;
}

// ------------------------------------------------------------- URF

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
}

// urf_decode.c's line: repeats up to 128, or 2 to 128 bytes as they are.
static size_t encode(uint8_t *o, const uint8_t *r, size_t w)
{
    size_t n = 0, i = 0;
    o[n++] = 0;                         // the row once
    while (i < w) {
        size_t e = i + 1;
        while (e < w && e - i < 128 && r[e] == r[i]) e++;
        if (e - i > 1 || e == w) {
            o[n++] = (uint8_t)(e - i - 1);
            o[n++] = r[i];
            i = e;
            continue;
        }
        while (e < w && e - i < 128 && !(e + 2 < w && r[e] == r[e + 1] && r[e] == r[e + 2])) e++;
        o[n++] = (uint8_t)(257 - (e - i));
        memcpy(o + n, r + i, e - i);
        n += e - i;
        i = e;
    }
    return n;
}

// The next piece of the stream into out[]: 0 at its end.
static int next_piece(qdp_t *q)
{
    q->out_o = 0;
    if (q->page < 0) {
        memcpy(q->out, "UNIRAST\0", 8);
        put32(q->out + 8, (uint32_t)(q->info.pages * q->info.copies));
        q->out_n = 12;
        q->page = 0;
        q->row = -1;
        return 1;
    }
    if (q->page >= q->info.pages) {     // the whole job again for the next copy
        if (++q->copy >= q->info.copies) return 0;
        q->page = 0;
    }
    if (q->row < 0) {
        memset(q->out, 0, 32);
        q->out[0] = 8;                  // 8-bit gray
        q->out[2] = 1;                  // one-sided
        q->out[3] = 4;                  // normal quality
        put32(q->out + 12, q->info.sheet_w);
        put32(q->out + 16, q->info.sheet_h);
        put32(q->out + 20, QDP_DPI);
        q->out_n = 32;
        q->row = 0;
        return 1;
    }
    q->out_n = encode(q->out, qdp_row(q, q->page, (uint32_t)q->row), q->info.sheet_w);
    if (++q->row >= (int32_t)q->info.sheet_h) {
        q->page++;
        q->row = -1;
    }
    return 1;
}

int qdp_urf_read(void *ctx, uint8_t *buf, size_t n)
{
    qdp_t *q = ctx;
    while (n) {
        if (q->out_o == q->out_n && !next_piece(q)) return 0;
        size_t k = q->out_n - q->out_o;
        if (k > n) k = n;
        memcpy(buf, q->out + q->out_o, k);
        q->out_o += k;
        buf += k;
        n -= k;
    }
    return 1;
}

int qdp_urf_again(void *ctx)
{
    qdp_t *q = ctx;
    if (q->row >= 0 || q->page < 1 || q->out_o != q->out_n) return -1;
    q->page--;
    return 0;
}
