// SPDX-License-Identifier: GPL-3.0-or-later
//
// An ImageWriter's print quality (imagewriter.h iw_quality_t). Best weaves a page: the same
// dots as Normal on the same paper, each printed once, every row by two passes half a strip
// apart. Draft rips a page half as wide (ESC n), the rows and the paper's length as they were.
// Darkness (iw_set_dark) strikes every black dot twice at any of them, and the colour inks once.
// SPEC 3.8.
#include "test_util.h"
#include "ripjob.h"
#include <stdlib.h>

enum { W = 96, H = 64, INKS = IW_INKS };

static uint8_t stream[1 << 17];
static size_t  stream_n;
static void collect(void *ctx, const uint8_t *b, size_t n)
{
    (void)ctx;
    if (stream_n + n <= sizeof stream) memcpy(stream + stream_n, b, n);
    stream_n += n;
}

/* The paper a stream leaves: hits per ink at each dot, a row every 2/144 in. A line feed
 * that is not a whole row, or a dot off the paper, is counted as bad. */
typedef struct {
    uint8_t hit[INKS][H][W];
    uint8_t pins[H][W];             /* the pins that struck a black dot, a bit each */
    int passes, lf, feed, across, bad, ff;
    int alone;      /* passes with two dots side by side in a row, or a pin and the next in a column */
} paper_t;

static void run(paper_t *p)
{
    memset(p, 0, sizeof *p);
    int y = 0, ink = IW_BLACK;
    for (size_t i = 0; i < stream_n;) {
        uint8_t c = stream[i++];
        if (c == '\n') { y += p->feed; p->lf++; continue; }
        if (c == 0x0C) { p->ff++; continue; }
        if (c != 0x1B) continue;
        uint8_t k = stream[i++];
        if (k == 'p' || k == 'n') p->across = k;
        else if (k == 'T') { p->feed = (stream[i] - '0') * 10 + stream[i + 1] - '0'; i += 2; }
        else if (k == 'K') { static const int of[] = { IW_BLACK, IW_YELLOW, IW_MAGENTA, IW_CYAN };
                             ink = of[stream[i++] - '0']; }
        else if (k == 'G') {
            int n = (stream[i] - '0') * 1000 + (stream[i + 1] - '0') * 100 +
                    (stream[i + 2] - '0') * 10 + (stream[i + 3] - '0');
            i += 4;
            p->passes++;
            if (y & 1) p->bad++;
            int side = 0;
            for (int x = 0; x < n; x++)
                for (int r = 0; r < 8; r++) {
                    if (!(stream[i + x] >> r & 1)) continue;
                    int row = y / 2 + r;
                    if (row >= H || x >= W) { p->bad++; continue; }
                    p->hit[ink][row][x]++;
                    if (ink == IW_BLACK) p->pins[row][x] |= (uint8_t)(1u << r);
                    if (x && (stream[i + x - 1] >> r & 1)) side = 1;
                    if (r && (stream[i + x] >> (r - 1) & 1)) side = 1;
                }
            p->alone += side;
            i += (size_t)n;
        }
    }
}

/* A page of `rows` rows through the black writer or the colour one, every dot set where
 * dot() says. */
static int dot(int ink, int y, int x) { return ((x * 7 + y * 13 + ink * 5) % 11) < 6; }

static int dark;                    /* Darkness, for print() */

static void print(int colour, iw_quality_t q, int rows)
{
    static iw_t w;
    static iwc_t c;
    uint8_t bits[INKS][W / 8];
    stream_n = 0;
    if (colour) { iwc_init(&c, W, collect, NULL); iwc_set_quality(&c, q); iwc_set_dark(&c, dark);
                  iwc_begin_page(&c); }
    else        { iw_init(&w, W, collect, NULL);  iw_set_quality(&w, q);  iw_set_dark(&w, dark);
                  iw_begin_page(&w); }
    for (int y = 0; y < rows; y++) {
        memset(bits, 0, sizeof bits);
        for (int i = 0; i < INKS; i++)
            for (int x = 0; x < W; x++)
                if (dot(i, y, x)) bits[i][x >> 3] |= (uint8_t)(0x80 >> (x & 7));
        if (colour) {
            const uint8_t *const b[INKS] = { bits[0], bits[1], bits[2], bits[3] };
            iwc_row(&c, b);
        } else iw_row(&w, bits[IW_BLACK]);
    }
    if (colour) iwc_end_page(&c); else iw_end_page(&w);
}

/* A one-page URF, w x h at 144 dpi, 8-bit gray, every row a literal run. */
static size_t make_urf(uint8_t *out, uint32_t w, uint32_t h, const uint8_t *px)
{
    size_t n = 0;
    memcpy(out, "UNIRAST\0", 8); n = 8;
    out[n++] = 0; out[n++] = 0; out[n++] = 0; out[n++] = 1;
    uint8_t hdr[32] = { 0 };
    hdr[0] = 8;
    hdr[14] = (uint8_t)(w >> 8); hdr[15] = (uint8_t)w;
    hdr[18] = (uint8_t)(h >> 8); hdr[19] = (uint8_t)h;
    hdr[23] = 144;
    memcpy(out + n, hdr, 32); n += 32;
    for (uint32_t y = 0; y < h; y++) {
        out[n++] = 0;
        for (uint32_t x = 0; x < w;) {
            uint32_t run = w - x < 128 ? w - x : 128;
            out[n++] = (uint8_t)(257 - run);
            memcpy(out + n, px + (size_t)y * w + x, run);
            n += run;
            x += run;
        }
    }
    return n;
}

int main(void)
{
    static paper_t normal, best, draft;

    /* Best puts Normal's dots on the paper, each once, for a page of whole strips, one that
     * ends part way down a strip, and one shorter than a strip; black ribbon and colour. */
    static const int lengths[] = { 32, 21, 30, 3, 8, 12 };
    for (int colour = 0; colour < 2; colour++)
        for (unsigned l = 0; l < sizeof lengths / sizeof lengths[0]; l++) {
            int rows = lengths[l];
            print(colour, IW_Q_NORMAL, rows);
            run(&normal);
            print(colour, IW_Q_BEST, rows);
            run(&best);
            CHECK_EQ_INT(normal.bad, 0);
            CHECK_EQ_INT(best.bad, 0);
            CHECK_EQ_INT(normal.feed, 16);
            CHECK_EQ_INT(best.feed, 8);                 /* half a strip a step */
            CHECK_EQ_INT(best.across, 'p');
            CHECK_EQ_MEM(best.hit, normal.hit, sizeof best.hit);
            int twice = 0;
            for (size_t i = 0; i < sizeof best.hit; i++) twice += ((uint8_t *)best.hit)[i] > 1;
            CHECK_EQ_INT(twice, 0);
            CHECK_EQ_INT(best.ff, 1);
            /* The paper moves as far: one more pass than twice Normal's strips at most. */
            int inks = colour ? INKS : 1;
            CHECK(best.passes > normal.passes || rows <= 4);
            CHECK(best.passes <= (2 * normal.passes / inks + 1) * inks);
            CHECK(best.lf * 8 <= normal.lf * 16 + 8);
            /* A page of more than a strip: after the first pass no pass prints two dots side
             * by side or a pin and the pin under it, so every row took two passes. */
            if (rows >= 16) CHECK(best.alone <= inks);
        }

    /* Darkness, at every quality: each black dot twice where Normal puts it once, the colour inks
     * once, and nothing else. Below the first four rows the two strikes are two pins' four
     * apart. */
    static paper_t twice_p;
    for (int colour = 0; colour < 2; colour++)
        for (unsigned l = 0; l < sizeof lengths / sizeof lengths[0]; l++)
            for (int q = IW_Q_NORMAL; q <= IW_Q_BEST; q++) {
                int rows = lengths[l];
                print(colour, IW_Q_NORMAL, rows);
                run(&normal);
                dark = 1;
                print(colour, (iw_quality_t)q, rows);
                dark = 0;
                run(&twice_p);
                CHECK_EQ_INT(twice_p.bad, 0);
                CHECK_EQ_INT(twice_p.feed, 8);
                CHECK_EQ_INT(twice_p.across, q == IW_Q_DRAFT ? 'n' : 'p');
                CHECK_EQ_INT(twice_p.ff, 1);
                CHECK_EQ_MEM(twice_p.hit, normal.hit, IW_BLACK * sizeof normal.hit[0]);
                int wrong = 0, same_pin = 0;
                for (int y = 0; y < H; y++)
                    for (int x = 0; x < W; x++) {
                        int n = twice_p.hit[IW_BLACK][y][x];
                        wrong += n != 2 * normal.hit[IW_BLACK][y][x];
                        if (n && y >= 4) {
                            uint8_t p = twice_p.pins[y][x];
                            same_pin += p != (0x11 << (y & 3));
                        }
                    }
                CHECK_EQ_INT(wrong, 0);
                CHECK_EQ_INT(same_pin, 0);
                /* The paper moves no further than Normal's, and only the black passes double: with
                 * the first pass's top rows again, two more at most. */
                CHECK(twice_p.lf * 8 <= normal.lf * 16 + 8);
                if (!colour) CHECK(twice_p.passes <= 2 * normal.passes + 2);
                else if (q != IW_Q_BEST) CHECK(twice_p.passes <= normal.passes + normal.passes / INKS + 2);
            }

    /* A dark page blank at the top costs no second pass there, and a blank one prints nothing. */
    dark = 1;
    static iwc_t bc;
    static iw_t bw;
    static const uint8_t none[W / 8];
    const uint8_t *const nb[INKS] = { none, none, none, none };
    stream_n = 0;
    iwc_init(&bc, W, collect, NULL); iwc_set_dark(&bc, 1); iwc_begin_page(&bc);
    for (int y = 0; y < 32; y++) iwc_row(&bc, nb);
    iwc_end_page(&bc);
    run(&twice_p);
    CHECK_EQ_INT(twice_p.passes, 0);
    stream_n = 0;
    iw_init(&bw, W, collect, NULL); iw_set_dark(&bw, 1); iw_begin_page(&bw);
    for (int y = 0; y < 32; y++) iw_row(&bw, none);
    iw_end_page(&bw);
    run(&twice_p);
    CHECK_EQ_INT(twice_p.passes, 0);
    CHECK_EQ_INT(twice_p.ff, 1);
    dark = 0;

    /* Draft at the writer: 72 dots an inch across, the strips as Normal's. */
    print(0, IW_Q_DRAFT, 16);
    run(&draft);
    CHECK_EQ_INT(draft.across, 'n');
    CHECK_EQ_INT(draft.feed, 16);
    print(0, IW_Q_NORMAL, 16);
    run(&normal);
    CHECK_EQ_INT(normal.across, 'p');
    CHECK_EQ_MEM(draft.hit, normal.hit, sizeof draft.hit);

    /* Draft through ripjob: a 64 x 32 page at 144 dpi is 32 dots across and still 16 rows;
     * Best and Normal are 64 across. A black page fills every column it has. */
    static uint8_t px[64 * 32], urf[8192];
    size_t len = make_urf(urf, 64, 32, px);              /* all zeros: black */
    static const struct { iw_quality_t q; uint32_t w; int across; } k[] = {
        { IW_Q_NORMAL, 64, 'p' }, { IW_Q_DRAFT, 32, 'n' }, { IW_Q_BEST, 64, 'p' },
    };
    /* Then the same page naming no resolution, which is taken as the printer's own 144: Draft
     * is still half as wide, not the page at twice its size. */
    for (unsigned i = 0; i < 2 * sizeof k / sizeof k[0]; i++) {
        if (i == sizeof k / sizeof k[0]) urf[12 + 23] = 0;
        memsrc_t m = { urf, len, 0 };
        urf_t u;
        CHECK_EQ_INT(urf_open(&u, memsrc_read, &m), URF_OK);
        ripjob_cfg_t cfg = { .out = collect, .dither = HT_THRESHOLD, .quality = k[i % 3].q };
        ripjob_stats_t st;
        memset(&st, 0, sizeof st);
        stream_n = 0;
        CHECK_EQ_INT(ripjob_run(&u, &cfg, &st), 0);
        urf_free(&u);
        CHECK_EQ_INT((int)st.dst_w, (int)k[i % 3].w);
        CHECK_EQ_INT((int)st.dst_h, 16);
        run(&draft);
        CHECK_EQ_INT(draft.across, k[i % 3].across);
        CHECK_EQ_INT(draft.bad, 0);
        int dots = 0;
        for (int y = 0; y < 16; y++)
            for (uint32_t x = 0; x < k[i % 3].w; x++) dots += draft.hit[IW_BLACK][y][x] == 1;
        CHECK_EQ_INT(dots, 16 * (int)k[i % 3].w);
    }

    /* Darkness through ripjob: the black page again, every dot of it twice. */
    {
        urf[12 + 23] = 144;
        memsrc_t m = { urf, len, 0 };
        urf_t u;
        CHECK_EQ_INT(urf_open(&u, memsrc_read, &m), URF_OK);
        ripjob_cfg_t cfg = { .out = collect, .dither = HT_THRESHOLD, .dark = 1 };
        ripjob_stats_t st;
        memset(&st, 0, sizeof st);
        stream_n = 0;
        CHECK_EQ_INT(ripjob_run(&u, &cfg, &st), 0);
        urf_free(&u);
        run(&twice_p);
        CHECK_EQ_INT(twice_p.bad, 0);
        int dots = 0;
        for (int y = 0; y < 16; y++)
            for (int x = 0; x < 64; x++) dots += twice_p.hit[IW_BLACK][y][x] == 2;
        CHECK_EQ_INT(dots, 16 * 64);
    }

    /* A job's own print-quality decides: 3 draft, 5 high, and 4, none or anything else Normal. */
    CHECK_EQ_INT(iw_quality_of_ipp(3), IW_Q_DRAFT);
    CHECK_EQ_INT(iw_quality_of_ipp(4), IW_Q_NORMAL);
    CHECK_EQ_INT(iw_quality_of_ipp(5), IW_Q_BEST);         /* a phone's photo asks for high */
    CHECK_EQ_INT(iw_quality_of_ipp(0), IW_Q_NORMAL);       /* none named */
    CHECK_EQ_INT(iw_quality_of_ipp(9), IW_Q_NORMAL);
    CHECK_EQ_INT(iw_quality_of_ipp(-1), IW_Q_NORMAL);

    TEST_END;
}
