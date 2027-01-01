// SPDX-License-Identifier: GPL-3.0-or-later
//
// A Mac's job for a shared LaserWriter 300 (W-1301, qdpict.h): the pages found and drawn, the
// letters where the Mac put them, repeated fonts left out as they arrive, and damaged jobs. The
// jobs and the font are made here; Apple's are never committed.
#include "qdpict.h"
#include "urf_decode.h"
#include "test_util.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

// ---- Writing big-endian things
typedef struct { uint8_t b[60000]; size_t n; } out_t;
static void w8(out_t *o, unsigned v)  { o->b[o->n++] = (uint8_t)v; }
static void w16(out_t *o, int v)      { w8(o, (unsigned)v >> 8 & 255); w8(o, (unsigned)v & 255); }
static void w32(out_t *o, uint32_t v) { w16(o, (int)(v >> 16)); w16(o, (int)(v & 0xFFFF)); }
static void wn(out_t *o, const void *d, size_t n) { memcpy(o->b + o->n, d, n); o->n += n; }
static void at32(out_t *o, size_t at, uint32_t v)
{
    size_t n = o->n;
    o->n = at;
    w32(o, v);
    o->n = n;
}
static void rect(out_t *o, int op, int t, int l, int b, int r)
{
    w16(o, op); w16(o, t); w16(o, l); w16(o, b); w16(o, r);
}

// ---- A spool file. The paper is Letter, or it on its side, its corner at (-18, -15).
static void spool_begin(out_t *o, int pages, int wide)
{
    memset(o, 0, sizeof *o);
    w16(o, 1); w32(o, 0); w16(o, 0); w32(o, (uint32_t)pages);
    size_t rec = o->n;
    w16(o, 12); w16(o, 0); w16(o, 72); w16(o, 72);
    w16(o, 0); w16(o, 0); w16(o, wide ? 576 : 762); w16(o, wide ? 762 : 576);
    w16(o, -15); w16(o, -18); w16(o, wide ? 597 : 777); w16(o, wide ? 774 : 594);
    o->n = rec + 50; w16(o, 100);
    o->n = rec + 46; w16(o, 2);
    o->n = rec + 54; w16(o, 0x0101);
    o->n = rec + 120;
}
static size_t page_begin(out_t *o)
{
    size_t at = o->n;
    w32(o, 0);
    w16(o, 0); w16(o, 0); w16(o, 0); w16(o, 762); w16(o, 762);
    w16(o, 0x11); w16(o, 0x2FF);
    w16(o, 0x0C00);
    for (int i = 0; i < 24; i++) w8(o, 0);
    return at;
}
static void page_end(out_t *o, size_t at) { o->n += o->n & 1; w16(o, 0xFF); w32(o, (uint32_t)at); }
static void spool_end(out_t *o) { at32(o, 2, (uint32_t)o->n); }

// ---- A font of one letter: 'A' is a box 500 wide on its baseline, 700 tall, in 1000 to the em
// and 600 of advance. 'B' is a circle of curve points alone. Everything else has no shape.
static int hinted;              // mk_sfnt's glyphs have instructions, and it a table of them

static size_t mk_sfnt(uint8_t *d, uint8_t fill)
{
    static out_t t, o;
    size_t tab[8][2], second;
    const int h1 = hinted ? 9 : 0, h2 = hinted ? 40 : 0;
    memset(&t, 0, sizeof t);
    int i = 0;
#define TAB(body) do { tab[i][0] = t.n; body; tab[i][1] = t.n - tab[i][0]; i++; while (t.n & 3) w8(&t, 0); } while (0)
    TAB({ w16(&t, 0); w16(&t, 1); w16(&t, 1); w16(&t, 0); w32(&t, 12);        // cmap, format 0
          w16(&t, 0); w16(&t, 262); w16(&t, 0);
          for (int c = 0; c < 256; c++) w8(&t, c == 'A' ? 1 : c == 'B' ? 2 : 0); });
    TAB({ w16(&t, 1); w16(&t, 0); w16(&t, 0); w16(&t, 500); w16(&t, 700);      // glyf: the box
          w16(&t, 3); w16(&t, h1); for (int k = 0; k < h1; k++) w8(&t, 0xB0);
          w8(&t, 1); w8(&t, 1); w8(&t, 1); w8(&t, 1);
          w16(&t, 0); w16(&t, 500); w16(&t, 0); w16(&t, -500);
          w16(&t, 0); w16(&t, 0); w16(&t, 700); w16(&t, 0);
          if (h1 & 1) w8(&t, 0);
          second = t.n - tab[i][0];
          // the circle: four corners, no point on it
          w16(&t, 1); w16(&t, 0); w16(&t, 0); w16(&t, 500); w16(&t, 500);
          w16(&t, 3); w16(&t, h2); for (int k = 0; k < h2; k++) w8(&t, 0xB0);
          w8(&t, 0); w8(&t, 0); w8(&t, 0); w8(&t, 0);
          w16(&t, 0); w16(&t, 500); w16(&t, 0); w16(&t, -500);
          w16(&t, 0); w16(&t, 0); w16(&t, 500); w16(&t, 0); });
    TAB({ for (int k = 0; k < 18; k++) w16(&t, k == 9 ? 1000 : 0); w16(&t, 0);
          for (int k = 0; k < 6; k++) w16(&t, 0); w16(&t, 0); w16(&t, 0); });
    TAB({ for (int k = 0; k < 17; k++) w16(&t, 0); w16(&t, 3); });              // hhea
    TAB({ w16(&t, 600); w16(&t, 0); w16(&t, 600); w16(&t, 0); w16(&t, 600); w16(&t, 0); });
    TAB({ w16(&t, 0); w16(&t, 0); w16(&t, (int)(second / 2)); w16(&t, (int)(tab[1][1] / 2)); });
    TAB({ w32(&t, 0x10000); w16(&t, 3); });
    if (hinted) TAB({ for (int k = 0; k < 300; k++) w8(&t, 0xB0); });              // fpgm
    const int n = i;
#undef TAB
    static const char *tag[8] = { "cmap", "glyf", "head", "hhea", "hmtx", "loca", "maxp", "fpgm" };
    memset(&o, 0, sizeof o);
    w32(&o, 0x10000); w16(&o, n); w16(&o, 0); w16(&o, 0); w16(&o, 0);
    for (int k = 0; k < n; k++) {
        wn(&o, tag[k], 4); w32(&o, fill); w32(&o, (uint32_t)(12 + (size_t)n * 16 + tab[k][0])); w32(&o, (uint32_t)tab[k][1]);
    }
    wn(&o, t.b, t.n);
    memcpy(d, o.b, o.n);
    return o.n;
}

// ---- A resource file: FONDs `ids`, each with an sfnt of its own listing, the same bytes in all
// but the last when odd is set.
static void mk_fork(out_t *o, const int *ids, int n, int odd)
{
    static uint8_t f[4000];
    uint32_t at[8], fond[8];
    memset(o, 0, sizeof *o);
    o->n = 256;
    for (int i = 0; i < n; i++) {
        size_t l = mk_sfnt(f, odd && i == n - 1 ? 7 : 0);
        at[i] = (uint32_t)(o->n - 256);
        w32(o, (uint32_t)l); wn(o, f, l);
    }
    for (int i = 0; i < n; i++) {
        fond[i] = (uint32_t)(o->n - 256);
        w32(o, 60);
        for (int k = 0; k < 26; k++) w16(o, k == 1 ? ids[i] : 0);
        w16(o, 0); w16(o, 0); w16(o, 0); w16(o, 900 + i);
    }
    const size_t map = o->n;
    o->n += 24;
    w16(o, 28); w16(o, 28 + 2 + 16 + n * 24);
    w16(o, 1);
    wn(o, "sfnt", 4); w16(o, n - 1); w16(o, 18);
    wn(o, "FOND", 4); w16(o, n - 1); w16(o, 18 + n * 12);
    for (int i = 0; i < n; i++) { w16(o, 900 + i); w16(o, -1); w32(o, at[i]); w32(o, 0); }
    for (int i = 0; i < n; i++) { w16(o, ids[i]); w16(o, -1); w32(o, fond[i]); w32(o, 0); }
    at32(o, 0, 256); at32(o, 4, (uint32_t)map); at32(o, 8, (uint32_t)(map - 256));
    at32(o, 12, (uint32_t)(o->n - map));
    memcpy(o->b + map, o->b, 16);
}

static out_t S, F;
static uint8_t page[3300][2550];
static qdp_notes_t notes;

static int draw(int p)
{
    int err;
    qdp_t *q = qdp_open(S.b, S.n, F.n ? F.b : NULL, F.n, &err);
    if (!q) return err;
    for (uint32_t r = 0; r < 3300; r++) memcpy(page[r], qdp_row(q, p, r), 2550);
    qdp_notes(q, &notes);
    qdp_free(q);
    return 0;
}
// A picture point in dots, on an upright page: the first dot whose middle is at or past it.
static int dx(double h) { return (int)ceil((h + 18) * 300 / 72 - 0.5); }
static int dy(double v) { return (int)ceil((v + 15) * 300 / 72 - 0.5); }

static void text(out_t *o, int font, int size, int face, int v, int h, const char *s)
{
    w16(o, 3); w16(o, font); w16(o, 13); w16(o, size); w16(o, 4); w8(o, (unsigned)face); w8(o, 0);
    w16(o, 0x28); w16(o, v); w16(o, h); w8(o, (unsigned)strlen(s)); wn(o, s, strlen(s));
    o->n += o->n & 1;
}

static void pages_and_shapes(void)
{
    F.n = 0;
    spool_begin(&S, 2, 0);
    size_t p = page_begin(&S);
    rect(&S, 0x31, 100, 100, 200, 300);                 // a black box
    rect(&S, 0x33, 120, 120, 140, 140);                 // a hole
    page_end(&S, p);
    p = page_begin(&S);
    w16(&S, 1); w16(&S, 10); w16(&S, 0); w16(&S, 0); w16(&S, 400); w16(&S, 200);
    w16(&S, 9); for (int i = 0; i < 4; i++) w16(&S, 0xAA55);
    rect(&S, 0x31, 100, 100, 200, 300);                 // gray, cut by the clip at 200
    w16(&S, 9); for (int i = 0; i < 4; i++) w16(&S, 0xFFFF);
    w16(&S, 0x20); w16(&S, 300); w16(&S, 50); w16(&S, 300); w16(&S, 150);   // a line
    page_end(&S, p);
    spool_end(&S);

    int err;
    qdp_t *q = qdp_open(S.b, S.n, NULL, 0, &err);
    CHECK(q && !err);
    qdp_info_t i;
    qdp_info(q, &i);
    CHECK_EQ_INT(i.pages, 2);
    CHECK_EQ_INT(i.copies, 2);
    CHECK_EQ_INT(i.percent, 100);
    // The URF is the job twice over, and says so.
    urf_t u;
    CHECK_EQ_INT(urf_open(&u, qdp_urf_read, q), URF_OK);
    CHECK_EQ_INT((int)u.pages_total, 4);
    int seen = 0;
    const uint8_t *urow;
    while (urf_next_page(&u) == URF_OK) {
        seen++;
        for (uint32_t y = 0; y < u.page.height; y++) if (urf_next_row(&u, &urow) != URF_OK) { CHECK(0); break; }
    }
    CHECK_EQ_INT(seen, 4);
    urf_free(&u);
    CHECK(!qdp_by_hand(S.b, S.n));
    S.b[12 + 54] = 0;
    CHECK(!qdp_by_hand(S.b, S.n));                      // the first sheet alone
    S.b[12 + 55] = 0;
    CHECK(qdp_by_hand(S.b, S.n) && !qdp_by_hand(S.b, 100));
    CHECK(!i.landscape && i.sheet_w == 2550 && i.sheet_h == 3300);
    CHECK(!qdp_row(q, 0, 3300) && !qdp_row(q, 2, 0));
    qdp_free(q);

    CHECK_EQ_INT(draw(0), 0);
    CHECK(page[dy(100)][dx(100)] == 0 && page[dy(100) - 1][dx(100)] == 255 && page[dy(100)][dx(100) - 1] == 255);
    CHECK(page[dy(200) - 1][dx(300) - 1] == 0 && page[dy(200)][dx(300) - 1] == 255);
    CHECK(page[dy(130)][dx(130)] == 255);
    CHECK_EQ_INT((int)notes.cut, 0);
    CHECK_EQ_INT(draw(1), 0);
    CHECK(page[dy(150)][dx(250)] == 255);               // past the clip
    int black = 0;
    for (int y = dy(100); y < dy(108); y++) for (int x = dx(100); x < dx(108); x++) black += page[y][x] == 0;
    const int all = (dy(108) - dy(100)) * (dx(108) - dx(100));
    CHECK(black > all * 45 / 100 && black < all * 55 / 100);
    CHECK(page[dy(300)][dx(50)] == 0 && page[dy(301) - 1][dx(151) - 1] == 0);
    CHECK(page[dy(301) + 1][dx(100)] == 255 && page[dy(300) - 2][dx(100)] == 255);
}

// The top of a page on its side runs down the sheet's right.
static void sideways(void)
{
    F.n = 0;
    spool_begin(&S, 1, 1);
    size_t p = page_begin(&S);
    rect(&S, 0x31, 0, 0, 10, 100);
    page_end(&S, p);
    spool_end(&S);
    CHECK_EQ_INT(draw(0), 0);
    int x0 = 2550, x1 = 0, y0 = 3300, y1 = 0;
    for (int y = 0; y < 3300; y++) for (int x = 0; x < 2550; x++) if (!page[y][x]) {
        if (x < x0) x0 = x;
        if (x > x1) x1 = x;
        if (y < y0) y0 = y;
        if (y > y1) y1 = y;
    }
    CHECK_EQ_INT(y0, dx(0));
    CHECK_EQ_INT(y1, dx(100) - 1);
    CHECK_EQ_INT(x1, 2550 - 1 - dy(0));
    CHECK_EQ_INT(x0, 2550 - dy(10));
}

static void letters(void)
{
    const int ids[1] = { 20001 };
    mk_fork(&F, ids, 1, 0);
    spool_begin(&S, 1, 0);
    size_t p = page_begin(&S);
    // Ten point: an advance of 6 on the screen and in the font, a box of 5 by 7.
    text(&S, 20001, 10, 0, 100, 100, "AAA");
    // Twelve: 7.2 in the font, 7 on the screen. The tenth letter is where the screen had it.
    text(&S, 20001, 12, 0, 200, 100, "AAAAAAAAAA");
    text(&S, 20001, 72, 0, 400, 100, "B");
    text(&S, 777, 10, 0, 500, 100, "A");                // a font the Mac did not send
    page_end(&S, p);
    spool_end(&S);
    CHECK_EQ_INT(draw(0), 0);
    CHECK(page[dy(100) - 1][dx(100)] == 0 && page[dy(100) + 1][dx(100)] == 255);
    CHECK(page[dy(93) + 1][dx(100) + 1] == 0 && page[dy(93) - 2][dx(100) + 1] == 255);
    CHECK(page[dy(97)][dx(105) + 1] == 255 && page[dy(97)][dx(106) + 1] == 0);
    CHECK(page[dy(97)][dx(117) + 1] == 255);
    const int tenth = dx(100 + 9 * 7);
    CHECK(page[dy(197)][tenth + 2] == 0 && page[dy(197)][tenth - 3] == 255);
    // The circle: its middle in, its corners out.
    CHECK(page[dy(382)][dx(118)] == 0);
    CHECK(page[dy(400) - 4][dx(100) + 4] == 255 && page[dy(364) + 4][dx(136) - 4] == 255);
    CHECK_EQ_INT((int)notes.no_font, 1);
    CHECK(page[dy(497)][dx(102)] == 0);                 // and drawn all the same
}

// The stream urf_decode reads is the rows.
static void as_urf(void)
{
    qdp_t *q = qdp_open(S.b, S.n, F.b, F.n, NULL);
    urf_t u;
    CHECK(q != NULL);
    CHECK_EQ_INT(urf_open(&u, qdp_urf_read, q), URF_OK);
    CHECK_EQ_INT(urf_next_page(&u), URF_OK);
    CHECK(u.page.width == 2550 && u.page.height == 3300 && u.page.res_x == 300 && u.page.bits_per_pixel == 8);
    int bad = 0;
    for (int r = 0; r < 3300; r++) {
        const uint8_t *row;
        if (urf_next_row(&u, &row) != URF_OK || memcmp(row, page[r], 2550)) bad++;
    }
    CHECK_EQ_INT(bad, 0);
    // The page again: its header and the same rows, and the second copy still follows.
    CHECK_EQ_INT(qdp_urf_again(q), 0);
    u.pages_seen--;
    CHECK_EQ_INT(urf_next_page(&u), URF_OK);
    for (int r = 0; r < 3300; r++) {
        const uint8_t *row;
        if (r == 7) CHECK_EQ_INT(qdp_urf_again(q), -1);  // not in the middle of one
        if (urf_next_row(&u, &row) != URF_OK || memcmp(row, page[r], 2550)) bad++;
    }
    CHECK_EQ_INT(bad, 0);
    CHECK_EQ_INT(urf_next_page(&u), URF_OK);            // the second copy
    urf_free(&u);
    qdp_free(q);
}

static uint8_t room[60000];
static int take(qdp_recv_t *r, size_t cap, size_t step)
{
    qdp_recv_init(r, room, cap);
    qdp_recv_begin(r, 0, (uint32_t)S.n);
    for (size_t i = 0; i < S.n; i += step) qdp_recv_data(r, S.b + i, S.n - i < step ? S.n - i : step);
    if (qdp_recv_end(r)) return -1;
    qdp_recv_begin(r, 1, (uint32_t)F.n);
    for (size_t i = 0; i < F.n; i += step) qdp_recv_data(r, F.b + i, F.n - i < step ? F.n - i : step);
    return qdp_recv_end(r);
}

// Drawn from what is kept as from what was sent, whatever is left out of it on the way in.
static void repeats(int hints)
{
    hinted = hints;
    static uint8_t want[3300][2550];
    static const int ids[6] = { 20001, 20002, 20003, 20004, 20005, 20006 };
    mk_fork(&F, ids, 6, 1);                             // five the same, and one a byte away
    spool_begin(&S, 1, 0);
    size_t p = page_begin(&S);
    for (int i = 0; i < 6; i++) text(&S, ids[i], 20, 0, 100 + 40 * i, 100, "AB");
    page_end(&S, p);
    spool_end(&S);
    CHECK_EQ_INT(draw(0), 0);
    CHECK_EQ_INT((int)notes.no_font, 0);
    memcpy(want, page, sizeof want);
    static uint8_t f[4000];
    const size_t one = mk_sfnt(f, 0) + 4;
    size_t steps[] = { 1, 7, 572, 60000 }, had = 0;
    for (int k = 0; k < 4; k++) {
        static qdp_recv_t r;
        CHECK_EQ_INT(take(&r, sizeof room, steps[k]), 0);
        CHECK_EQ_INT((int)(r.dropped - r.slimmed), (int)(4 * one));
        CHECK((int)r.slimmed >= (hints ? 2 * (300 + 16 + 48) : 0));
        size_t sn, fn;
        const uint8_t *s = qdp_recv_file(&r, 0, &sn), *g = qdp_recv_file(&r, 1, &fn);
        CHECK(s && g && sn == S.n && fn == F.n - r.dropped);
        if (k) CHECK_EQ_INT((int)r.used, (int)had);
        had = r.used;
        qdp_t *q = qdp_open(s, sn, g, fn, NULL);
        CHECK(q != NULL);
        int bad = 0;
        for (uint32_t y = 0; y < 3300; y++) bad += memcmp(qdp_row(q, 0, y), want[y], 2550) != 0;
        CHECK_EQ_INT(bad, 0);
        qdp_notes_t n;
        qdp_notes(q, &n);
        CHECK_EQ_INT((int)n.no_font, 0);
        qdp_free(q);
        // It fits in what it takes and a font more, and is refused with less than it takes.
        CHECK_EQ_INT(take(&r, had + one, steps[k]), 0);
        CHECK_EQ_INT(take(&r, had - 1, steps[k]), -1);
    }
    hinted = 0;
}

static uint32_t rnd(void);

// ---- Color images, made gray on the way in
// One 32 or 16-bit image: noise, with some runs in it.
static void picture(out_t *o, int size, int pack, int comps, int w, int h, int rgn, int top)
{
    const int rb = w * size / 8, planar = size == 32 && (pack == 4 || !pack);
    const int raw = pack == 1 || pack == 2;
    w16(o, rgn ? 0x9B : 0x9A);
    w32(o, 0xFF);
    w16(o, 0x8000 | rb);
    w16(o, 0); w16(o, 0); w16(o, h); w16(o, w);
    w16(o, 0); w16(o, pack); w32(o, 0); w32(o, 72 << 16); w32(o, 72 << 16);
    w16(o, 16); w16(o, size); w16(o, comps); w16(o, size == 32 ? 8 : 5);
    w32(o, 0); w32(o, 0); w32(o, 0);
    w16(o, 0); w16(o, 0); w16(o, h); w16(o, w);
    w16(o, top); w16(o, 20); w16(o, top + h * 2); w16(o, 20 + w * 2);
    w16(o, 0);
    if (rgn) { w16(o, 10); w16(o, top); w16(o, 25); w16(o, top + h); w16(o, 20 + w); }
    const int unit = size == 16 ? 2 : 1;
    const int bytes = planar ? w * comps : pack == 2 ? w * 3 : rb;
    for (int y = 0; y < h; y++) {
        const size_t at = o->n;
        if (!raw) { w8(o, 0); if (rb > 250) w8(o, 0); }
        const size_t from = o->n;
        for (int i = 0; i < bytes;) {
            if (raw) { w8(o, rnd() >> 7 & 255); i++; continue; }
            int k = 1 + (int)(rnd() >> 9) % 20;             // units
            if (k > (bytes - i) / unit) k = (bytes - i) / unit;
            if (k > 1 && rnd() & 64) {
                w8(o, 257 - (unsigned)k);
                for (int j = 0; j < unit; j++) w8(o, rnd() >> 7 & 255);
            } else {
                w8(o, (unsigned)k - 1);
                for (int j = 0; j < k * unit; j++) w8(o, rnd() >> 7 & 255);
            }
            i += k * unit;
        }
        const size_t n = o->n - from;
        o->n = at;
        if (!raw) { if (rb > 250) w16(o, (int)n); else w8(o, (unsigned)n); }
        o->n = from + n;
    }
    o->n += o->n & 1;
}

// Three pages of them among other drawing; the page `broken`, if any, cannot be followed to its
// end. Every page is drawn the same from what is kept.
static void colour(int broken)
{
    static uint8_t want[3][3300][2550];
    F.n = 0;
    spool_begin(&S, 3, 0);
    for (int p = 0; p < 3; p++) {
        const size_t at = page_begin(&S);
        picture(&S, 32, 4, 3, 101, 9, 0, 10 + p);
        w16(&S, 0xA1); w16(&S, 100); w16(&S, 301); S.n += 301; S.n += S.n & 1;      // a comment
        rect(&S, 0x31, 40, 10, 44, 300);
        picture(&S, 32, 4, 4, 60, 7, 1, 60);
        picture(&S, 16, 3, 3, 77, 8, 0, 90);
        picture(&S, 32, 0, 3, 31, 5, 1, 120);
        w16(&S, 0x28); w16(&S, 150); w16(&S, 20); w8(&S, 1); w8(&S, 'A');
        picture(&S, 32, 1, 3, 20, 5, 0, 160);
        picture(&S, 32, 2, 3, 21, 5, 0, 180);
        picture(&S, 16, 1, 3, 30, 5, 0, 200);
        picture(&S, 32, 4, 3, 5, 5, 0, 220);                // too narrow to bother with
        if (broken == p + 1) {                              // a bitmap of no width
            w16(&S, 0x90); w16(&S, 4); w32(&S, 0); w32(&S, 0); S.n += 18;
        }
        rect(&S, 0x31, 240, 10, 244, 300);
        page_end(&S, at);
    }
    spool_end(&S);
    for (int p = 0; p < 3; p++) {
        CHECK_EQ_INT(draw(p), 0);
        memcpy(want[p], page, sizeof page);
    }
    int ink = 0;
    for (int i = 0; i < 2550; i++) ink += want[2][dy(20)][i] != 255;
    CHECK(ink > 400);
    static const size_t steps[] = { 1, 7, 572, sizeof S.b };
    for (int k = 0; k < 4; k++) {
        static qdp_recv_t r;
        static uint8_t big[sizeof S.b];
        size_t sn = 0;
        for (int pass = 0; pass < 2; pass++) {              // room to spare; less than it takes
            qdp_recv_init(&r, big, pass ? sn - 1 : sizeof big);
            qdp_recv_begin(&r, 0, (uint32_t)S.n);
            for (size_t i = 0; i < S.n; i += steps[k])
                qdp_recv_data(&r, S.b + i, S.n - i < steps[k] ? S.n - i : steps[k]);
            CHECK_EQ_INT(qdp_recv_end(&r), pass ? -1 : 0);
            if (pass) continue;
            const uint8_t *s = qdp_recv_file(&r, 0, &sn);
            CHECK(s && sn == S.n - (size_t)r.grayed);
            CHECK(r.grayed > 2000 * (broken ? broken : 3));
            qdp_t *q = qdp_open(s, sn, NULL, 0, NULL);
            CHECK(q != NULL);
            if (!q) continue;
            int bad = 0;
            for (int p = 0; p < 3; p++)
                for (uint32_t y = 0; y < 3300; y++) bad += memcmp(qdp_row(q, p, y), want[p][y], 2550) != 0;
            CHECK_EQ_INT(bad, 0);
            qdp_free(q);
        }
    }
}

// Those jobs with bytes changed or cut short: what is kept of them is opened and drawn.
static void damage_colour(void)
{
    static out_t s0;
    static uint8_t big[sizeof s0.b];
    s0 = S;
    for (int k = 0; k < 600; k++) {
        S = s0;
        for (int i = 0; i < 1 + k % 6; i++) S.b[120 + rnd() % (S.n - 120)] = (uint8_t)(rnd() >> 5);
        if (k % 5 == 0) S.n = 1 + rnd() % S.n;
        static qdp_recv_t r;
        qdp_recv_init(&r, big, k % 3 ? sizeof big : rnd() % S.n);
        qdp_recv_begin(&r, 0, (uint32_t)S.n);
        const size_t n = 1 + rnd() % 900;
        for (size_t i = 0; i < S.n; i += n) qdp_recv_data(&r, S.b + i, S.n - i < n ? S.n - i : n);
        if (qdp_recv_end(&r)) continue;
        size_t sn;
        const uint8_t *s = qdp_recv_file(&r, 0, &sn);
        qdp_t *q = qdp_open(s, sn, NULL, 0, NULL);
        if (!q) continue;
        for (uint32_t y = 100; y < 1100; y += 144) qdp_row(q, k % 3, y);
        qdp_free(q);
    }
}

static uint32_t rnd(void)
{
    static uint32_t x = 12345;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return x;
}

// Jobs with bytes changed, cut short, and none at all: nothing read or written out of place
// (run it under -fsanitize=address,undefined), and never a hang.
static void damage(void)
{
    static out_t s0, f0;
    s0 = S;
    f0 = F;
    int opened = 0;
    for (int k = 0; k < 400; k++) {
        S = s0;
        F = f0;
        for (int i = 0; i < 1 + k % 12; i++) {
            const uint32_t which = rnd(), at = rnd(), v = rnd();
            if (which & 1) S.b[140 + at % (S.n - 140)] = (uint8_t)v;
            else F.b[at % F.n] = (uint8_t)v;
        }
        // Where its one page starts stays right in most, or none of it would be drawn.
        if (k % 4) memcpy(S.b + S.n - 4, s0.b + S.n - 4, 4);
        if (k % 5 == 0) S.n = rnd() % S.n;
        if (k % 7 == 0) F.n = rnd() % F.n;
        static qdp_recv_t r;
        if (F.n) take(&r, sizeof room, 1 + rnd() % 600);
        qdp_t *q = qdp_open(S.b, S.n, F.b, F.n, NULL);
        if (!q) continue;
        opened++;
        for (uint32_t y = 200; y < 1400; y += 48) qdp_row(q, 0, y);
        qdp_free(q);
    }
    CHECK(opened > 250);
    CHECK(!qdp_open(NULL, 0, NULL, 0, NULL));
}

// A file whose pages can't all be found is not opened, or the lost ones would print blank.
static void lost_pages(void)
{
    spool_begin(&S, 3, 0);
    size_t at[3];
    for (int i = 0; i < 3; i++) page_end(&S, at[i] = page_begin(&S));
    spool_end(&S);
    int err = QDP_OK;
    qdp_t *q = qdp_open(S.b, S.n, NULL, 0, &err);
    CHECK(q);
    qdp_free(q);
    const size_t n = S.n;
    for (size_t cut = 1; cut < n - at[0]; cut += 7) {
        CHECK(!qdp_open(S.b, n - cut, NULL, 0, &err));
        CHECK_EQ_INT(err, QDP_E_FILE);
    }
    at32(&S, at[2] - 4, 7);                             // page 2's start, before the first page
    CHECK(!qdp_open(S.b, n, NULL, 0, &err));
    CHECK_EQ_INT(err, QDP_E_FILE);
    for (int i = 0; i < 3; i++) {                       // in the file, but not where a page is
        const size_t from = i < 2 ? at[i + 1] - 4 : n - 4;
        at32(&S, at[2] - 4, (uint32_t)at[1]);
        at32(&S, from, (uint32_t)at[i] + 2);
        CHECK(!qdp_open(S.b, n, NULL, 0, &err));
        CHECK_EQ_INT(err, QDP_E_FILE);
        at32(&S, from, (uint32_t)at[i]);
    }
    at32(&S, 8, 4);                                     // one more than there are
    CHECK(!qdp_open(S.b, n, NULL, 0, &err));
    CHECK_EQ_INT(err, QDP_E_FILE);
}

// Drawn in memory of the caller's, or partly, a page is the same, and nothing past it is touched.
static void in_a_room(void)
{
    pages_and_shapes();                 // its job, still in S
    static uint8_t mem[400000];
    static const size_t caps[] = { 0, 100, 40000, sizeof mem - 9 };
    CHECK(!draw(0));
    for (size_t k = 0; k < sizeof caps / sizeof caps[0]; k++) {
        memset(mem, 0xA5, sizeof mem);
        int err;
        qdp_t *q = qdp_open_in(S.b, S.n, NULL, 0, mem + 1, caps[k], &err);
        CHECK(q);
        if (!q) continue;
        qdp_info_t i;
        qdp_info(q, &i);
        CHECK(i.room <= caps[k] && i.rows == QDP_BAND);
        CHECK(k < 3 || i.room > 48 * 2550);
        int same = 1;
        for (uint32_t r = 0; r < 3300; r++) same &= !memcmp(page[r], qdp_row(q, 0, r), 2550);
        CHECK(same);
        qdp_free(q);
        same = mem[0] == 0xA5;
        for (size_t n = 1 + i.room; n < sizeof mem; n++) same &= mem[n] == 0xA5;
        CHECK(same);
    }
}

int main(void)
{
    pages_and_shapes();
    in_a_room();
    sideways();
    letters();
    as_urf();
    lost_pages();
    repeats(0);
    repeats(1);
    damage();
    for (int i = 0; i < 4; i++) colour(i);
    damage_colour();
    TEST_END;
}
