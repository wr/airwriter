// SPDX-License-Identifier: GPL-3.0-or-later
#include "test_util.h"
#include "ink.h"
#include "apple_tables.h"
#include "../../../firmware/components/ripjob/ribbon_tone.h"
#include <stdlib.h>

/* What Apple's tile should print at an amount of 128: a cell inks where the amount is
 * over its threshold, the threshold mirrored about 254 for black. Compared a row
 * at a time (see test_halftone.c). */
static int apple_amount = 128;       /* the amount of ink apple_row screens */
static void apple_row(uint8_t *out, int w, int y, int black)
{
    memset(out, 0, (size_t)(w + 7) / 8);
    for (int x = 0; x < w; x++) {
        int t = apple_screen16[(y & 15) * 16 + (x & 15)];
        if (black) t = 254 - t;
        if (apple_amount > t) out[x >> 3] |= (uint8_t)(0x80 >> (x & 7));
    }
}

/* Splits one RGB pixel and returns its four planes, Y M C K. */
static void split1(uint8_t r, uint8_t g, uint8_t b, uint8_t out[IW_INKS])
{
    const uint8_t rgb[3] = { r, g, b };
    uint8_t p[IW_INKS][1];
    uint8_t *const planes[IW_INKS] = { p[0], p[1], p[2], p[3] };
    ink_split(rgb, 1, planes);
    for (int i = 0; i < IW_INKS; i++) out[i] = p[i][0];
}

/* W-1177: the inkjet's split of one pixel, through a set of screens with no tone curve. */
static void jet1(uint8_t r, uint8_t g, uint8_t b, uint8_t out[IW_INKS])
{
    ink_screens_t s;
    const uint8_t rgb[3] = { r, g, b };
    uint8_t bits[IW_INKS][1];
    uint8_t *const rows[IW_INKS] = { bits[0], bits[1], bits[2], bits[3] };
    CHECK_EQ_INT(ink_screens_init(&s, HT_BLUENOISE, 0, 1), 0);
    ink_screens_set_inkjet(&s, 1);
    ink_screens_row(&s, rgb, rows);
    for (int i = 0; i < IW_INKS; i++) out[i] = s.plane[i][0];
    ink_screens_free(&s);
}

static void test_inkjet_split(void)
{
    uint8_t o[IW_INKS];
    jet1(255, 255, 255, o);                         /* white: nothing */
    CHECK_EQ_INT(o[IW_BLACK], 255); CHECK_EQ_INT(o[IW_CYAN], 255);
    CHECK_EQ_INT(o[IW_MAGENTA], 255); CHECK_EQ_INT(o[IW_YELLOW], 255);
    jet1(0, 0, 0, o);                               /* black: black alone */
    CHECK_EQ_INT(o[IW_BLACK], 0); CHECK_EQ_INT(o[IW_CYAN], 255);
    CHECK_EQ_INT(o[IW_MAGENTA], 255); CHECK_EQ_INT(o[IW_YELLOW], 255);
    jet1(128, 128, 128, o);                         /* a gray: black alone, as much as it is */
    CHECK_EQ_INT(o[IW_BLACK], 128); CHECK_EQ_INT(o[IW_CYAN], 255);
    CHECK_EQ_INT(o[IW_MAGENTA], 255); CHECK_EQ_INT(o[IW_YELLOW], 255);
    jet1(229, 72, 77, o);                           /* the logo's red: no black dots in it */
    CHECK_EQ_INT(o[IW_BLACK], 255); CHECK_EQ_INT(o[IW_CYAN], 255);
    CHECK(o[IW_MAGENTA] < 90 && o[IW_YELLOW] < 95);
    jet1(40, 70, 170, o);                           /* a blue under 40% dark: no black, */
    CHECK_EQ_INT(o[IW_BLACK], 255);                 /* no yellow, cyan and magenta at full */
    CHECK_EQ_INT(o[IW_YELLOW], 255);
    CHECK_EQ_INT(o[IW_CYAN], 255 - (215 - 85) * (255 * 256 / 170) / 256);
    CHECK_EQ_INT(o[IW_MAGENTA], 255 - (185 - 85) * (255 * 256 / 170) / 256);
    jet1(30, 58, 138, o);                           /* the navy, 46% dark: cyan and magenta at */
    CHECK_EQ_INT(o[IW_YELLOW], 255);                /* full, no yellow, a little black */
    CHECK_EQ_INT(o[IW_BLACK], 255 - 117 * ((117 - 96) * 256 / 159) / 256);
    CHECK(o[IW_BLACK] > 230);
    CHECK_EQ_INT(o[IW_CYAN], 255 - (225 - 117) * (255 * 256 / 138) / 256);
    CHECK_EQ_INT(o[IW_MAGENTA], 255 - (197 - 117) * (255 * 256 / 138) / 256);
    jet1(0, 66, 37, o);                             /* racing green: more black than its gray */
    CHECK(o[IW_BLACK] < 255 - 189 * ((96 - 66) * 256 / 96) / 256);  /* alone gives it */
    jet1(10, 10, 40, o);                            /* a deep shadow keeps some black */
    CHECK(o[IW_BLACK] < 160);
    /* The ribbon's split is still the ribbon's: the navy takes black there. */
    uint8_t rgb[3] = { 30, 58, 138 }, p[IW_INKS][1];
    uint8_t *const planes[IW_INKS] = { p[0], p[1], p[2], p[3] };
    ink_split(rgb, 1, planes);
    CHECK(p[IW_BLACK][0] < 255);
}

int main(void)
{
    uint8_t o[IW_INKS];
    test_inkjet_split();

    /* Planes are halftone's convention: 255 = no ink, 0 = full ink. */
    split1(255, 255, 255, o);                       /* white: nothing */
    CHECK_EQ_INT(o[IW_YELLOW], 255); CHECK_EQ_INT(o[IW_MAGENTA], 255);
    CHECK_EQ_INT(o[IW_CYAN], 255);   CHECK_EQ_INT(o[IW_BLACK], 255);

    split1(0, 0, 0, o);                             /* black: the black band alone */
    CHECK_EQ_INT(o[IW_YELLOW], 255); CHECK_EQ_INT(o[IW_MAGENTA], 255);
    CHECK_EQ_INT(o[IW_CYAN], 255);   CHECK_EQ_INT(o[IW_BLACK], 0);

    split1(128, 128, 128, o);                       /* grey: black only */
    CHECK_EQ_INT(o[IW_YELLOW], 255); CHECK_EQ_INT(o[IW_MAGENTA], 255);
    CHECK_EQ_INT(o[IW_CYAN], 255);   CHECK_EQ_INT(o[IW_BLACK], 128);

    split1(255, 0, 0, o);                           /* red = magenta + yellow */
    CHECK_EQ_INT(o[IW_YELLOW], 0);   CHECK_EQ_INT(o[IW_MAGENTA], 0);
    CHECK_EQ_INT(o[IW_CYAN], 255);   CHECK_EQ_INT(o[IW_BLACK], 255);

    split1(255, 255, 0, o);                         /* yellow alone */
    CHECK_EQ_INT(o[IW_YELLOW], 0);   CHECK_EQ_INT(o[IW_MAGENTA], 255);
    CHECK_EQ_INT(o[IW_CYAN], 255);   CHECK_EQ_INT(o[IW_BLACK], 255);

    split1(0, 255, 255, o);                         /* cyan alone */
    CHECK_EQ_INT(o[IW_YELLOW], 255); CHECK_EQ_INT(o[IW_MAGENTA], 255);
    CHECK_EQ_INT(o[IW_CYAN], 0);     CHECK_EQ_INT(o[IW_BLACK], 255);

    split1(0, 0, 128, o);                           /* navy: a pure colour half way to black */
    CHECK_EQ_INT(o[IW_BLACK], 255 - 30);            /* takes a little black for its depth, */
    CHECK_EQ_INT(o[IW_YELLOW], 255);                /* and magenta gives up half of what it */
    CHECK_EQ_INT(o[IW_MAGENTA], 127);               /* shares with cyan, so blue is not purple */
    CHECK_EQ_INT(o[IW_CYAN], 0);

    split1(255, 0, 255, o);                         /* magenta alone shares nothing: all of it */
    CHECK_EQ_INT(o[IW_MAGENTA], 0); CHECK_EQ_INT(o[IW_CYAN], 255);

    split1(54, 87, 6, o);                           /* a dark green: its own inks at full strength */
    CHECK_EQ_INT(o[IW_BLACK], 255 - 107);           /* the gray in it and its depth's black, a */
                                                    /* yellow-green's: 41% of the way from */
                                                    /* yellow's (ribbon_black.h) to green's */
    CHECK_EQ_INT(o[IW_YELLOW], 255 - 237); CHECK_EQ_INT(o[IW_MAGENTA], 255);
    CHECK_EQ_INT(o[IW_CYAN], 255 - 97);

    /* A colour's black for its depth is its hue's (ribbon_black.h): yellow's and magenta's
     * inks are light, so a dark red, olive or brown takes far more black than a dark green or
     * navy of the same depth, which keep W-1269's. Every hue at full strength takes none,
     * and the black runs smoothly round the hues, with no step where two tables meet. */
    {
        uint8_t red[IW_INKS], olive[IW_INKS], green[IW_INKS], navy[IW_INKS], brown[IW_INKS];
        split1(128, 0, 0, red);
        split1(128, 128, 0, olive);
        split1(0, 128, 0, green);
        split1(0, 0, 128, navy);
        split1(115, 82, 68, brown);                 /* the ColorChecker's dark skin */
        CHECK_EQ_INT(green[IW_BLACK], 255 - 30);    /* W-1269's black, as the navy above */
        CHECK(255 - red[IW_BLACK] > 2 * (255 - green[IW_BLACK]));
        CHECK(255 - olive[IW_BLACK] > 2 * (255 - green[IW_BLACK]));
        CHECK(255 - brown[IW_BLACK] >= 98 + 20);    /* W-1269 gave it 98, the gray in it 83 */
        CHECK_EQ_INT(navy[IW_BLACK], 255 - 30);

        int worst = 0, at_full = 0;
        for (int mx = 64; mx <= 255; mx += 191) {   /* a quarter bright, and at full strength */
            int last = -1;
            for (int t = 0; t <= 6 * 255; t++) {    /* round the hues, red to red, a value a step */
                int up = (t % 255) * mx / 255, dn = mx - up, r, g, b;
                switch (t / 255) {
                case 0:  r = mx; g = up; b = 0;  break;         /* red to yellow */
                case 1:  r = dn; g = mx; b = 0;  break;         /* yellow to green */
                case 2:  r = 0;  g = mx; b = up; break;         /* green to cyan */
                case 3:  r = 0;  g = dn; b = mx; break;         /* cyan to blue */
                case 4:  r = up; g = 0;  b = mx; break;         /* blue to magenta */
                case 5:  r = mx; g = 0;  b = dn; break;         /* magenta to red */
                default: r = mx; g = 0;  b = 0;  break;         /* red again */
                }
                uint8_t q[IW_INKS];
                split1((uint8_t)r, (uint8_t)g, (uint8_t)b, q);
                int k = 255 - q[IW_BLACK];
                if (mx == 255 && k) at_full++;
                if (last >= 0 && abs(k - last) > worst) worst = abs(k - last);
                last = k;
            }
        }
        printf("  black round the hues: at most %d a step\n", worst);
        CHECK_EQ_INT(at_full, 0);
        CHECK(worst <= 2);
    }

    split1(0, 0, 0, o);                             /* black */
    CHECK_EQ_INT(o[IW_BLACK], 0);
    CHECK_EQ_INT(o[IW_YELLOW], 255); CHECK_EQ_INT(o[IW_MAGENTA], 255);
    CHECK_EQ_INT(o[IW_CYAN], 255);

    /* ink_gray: luma, white and black exact */
    {
        const uint8_t rgb[9] = { 255, 255, 255,  0, 0, 0,  255, 0, 0 };
        uint8_t g[3];
        ink_gray(rgb, 3, g);
        CHECK_EQ_INT(g[0], 255);
        CHECK_EQ_INT(g[1], 0);
        CHECK_EQ_INT(g[2], (77 * 255 + 128) >> 8);
    }

    /* ink_screens: a solid red row prints every magenta and yellow dot and
     * no cyan or black, through any screen */
    for (int a = HT_THRESHOLD; a <= HT_APPLE; a++) {
        enum { W = 64 };
        uint8_t rgb[W * 3];
        for (int x = 0; x < W; x++) { rgb[x * 3] = 255; rgb[x * 3 + 1] = 0; rgb[x * 3 + 2] = 0; }
        uint8_t b[IW_INKS][W / 8];
        uint8_t *const bits[IW_INKS] = { b[0], b[1], b[2], b[3] };
        ink_screens_t s;
        CHECK_EQ_INT(ink_screens_init(&s, (ht_algo_t)a, 0, W), 0);
        for (int y = 0; y < 3; y++) {
            ink_screens_row(&s, rgb, bits);
            int on[IW_INKS] = { 0 };
            for (int i = 0; i < IW_INKS; i++)
                for (int x = 0; x < W; x++) on[i] += !!(b[i][x >> 3] & (0x80 >> (x & 7)));
            CHECK_EQ_INT(on[IW_MAGENTA], W);
            CHECK_EQ_INT(on[IW_YELLOW], W);
            CHECK_EQ_INT(on[IW_CYAN], 0);
            CHECK_EQ_INT(on[IW_BLACK], 0);
        }
        ink_screens_free(&s);
    }

    /* ink_screens: a mid gray prints in black alone */
    {
        enum { W = 64 };
        uint8_t rgb[W * 3];
        memset(rgb, 128, sizeof rgb);
        uint8_t b[IW_INKS][W / 8];
        uint8_t *const bits[IW_INKS] = { b[0], b[1], b[2], b[3] };
        ink_screens_t s;
        CHECK_EQ_INT(ink_screens_init(&s, HT_BLUENOISE, 0, W), 0);
        ink_screens_row(&s, rgb, bits);
        int k = 0, other = 0;
        for (int x = 0; x < W / 8; x++) {
            k += __builtin_popcount(b[IW_BLACK][x]);
            other += __builtin_popcount(b[IW_CYAN][x] | b[IW_MAGENTA][x] | b[IW_YELLOW][x]);
        }
        CHECK(k > W / 4 && k < W * 3 / 4);
        CHECK_EQ_INT(other, 0);
        ink_screens_free(&s);
    }

    /* ink_screen_phase: cyan reads black's tile upside down, so a mid gray
     * through the two puts their dots in different places */
    {
        enum { W = 64 };
        uint8_t gray[W], bk[W / 8], cy[W / 8];
        memset(gray, 128, sizeof gray);
        ht_t hk, hc;
        ht_init(&hk, HT_BLUENOISE, W);
        ht_init(&hc, HT_BLUENOISE, W);
        ink_screen_phase(&hk, IW_BLACK);
        ink_screen_phase(&hc, IW_CYAN);
        ht_row(&hk, gray, bk);
        ht_row(&hc, gray, cy);
        int shared = 0;
        for (int x = 0; x < W / 8; x++) shared += __builtin_popcount(bk[x] & cy[x]);
        CHECK(shared < W / 8);
        ht_free(&hk);
        ht_free(&hc);
    }


    /* The Apple screen on a colour row: cyan, magenta and yellow read the tile
     * as it is, black reads it turned over (TailTalk's raster.rs, the
     * Color StyleWriter drivers' own placement), and each ink prints alone
     * where the others have no amount. Each channel is the one the ribbon's tone curve
     * (ribbon_tone.h) turns into about half, and the amount is what the curve made of it. */
    {
        enum { W = 48, R = 20 };
        for (int ink = 0; ink < IW_INKS; ink++) {
            int v = 0;
            while (v < 255 && ribbon_tone[ink][v] < 127) v++;
            apple_amount = 255 - ribbon_tone[ink][v];
            CHECK(apple_amount >= 127 && apple_amount <= 129);
            uint8_t one[3] = { 255, 255, 255 };
            if (ink == IW_BLACK) one[0] = one[1] = one[2] = (uint8_t)v;
            else one[ink == IW_CYAN ? 0 : ink == IW_MAGENTA ? 1 : 2] = (uint8_t)v;
            uint8_t rgb[W * 3];
            for (int x = 0; x < W; x++) memcpy(rgb + x * 3, one, 3);
            uint8_t b[IW_INKS][W / 8];
            uint8_t *const bits[IW_INKS] = { b[0], b[1], b[2], b[3] };
            ink_screens_t s;
            CHECK_EQ_INT(ink_screens_init(&s, HT_APPLE, 0, W), 0);
            int wrong = 0, inked = 0, others = 0;
            for (int y = 0; y < R; y++) {
                uint8_t want[W / 8];
                ink_screens_row(&s, rgb, bits);
                apple_row(want, W, y, ink == IW_BLACK);
                for (int i = 0; i < IW_INKS; i++) {
                    if (i == ink) {
                        wrong += memcmp(b[i], want, W / 8) != 0;
                        for (int k = 0; k < W / 8; k++) inked += __builtin_popcount(b[i][k]);
                    } else {
                        for (int k = 0; k < W / 8; k++) others += __builtin_popcount(b[i][k]);
                    }
                }
            }
            CHECK_EQ_INT(wrong, 0);
            CHECK(inked > R * W * 40 / 100 && inked < R * W * 60 / 100);
            CHECK_EQ_INT(others, 0);
            ink_screens_free(&s);
        }
        apple_amount = 128;
    }

    /* ink_screen_phase for the Apple tile: the tile starts at its corner for
     * every ink, and black is the one read turned over. */
    {
        for (int ink = 0; ink < IW_INKS; ink++) {
            ht_t h;
            CHECK_EQ_INT(ht_init(&h, HT_APPLE, 16), 0);
            ink_screen_phase(&h, (iw_ink_t)ink);
            CHECK_EQ_INT(h.phase_x, 0);
            CHECK_EQ_INT(h.phase_y, 0);
            CHECK_EQ_INT(h.invert, ink == IW_BLACK);
            ht_free(&h);
        }
    }

    /* ink_screens_set_tone: a curve on R, G and B ahead of the split. The threshold
     * screen prints a plane below 128, and the curve darkens 200 to 100 and 100 to 50
     * and nothing else. (These cases print the same either side of the split; the
     * block after them is the one that tells the two orders apart.) */
    {
        enum { W = 16 };
        uint8_t tone[256];
        for (int v = 0; v < 256; v++) tone[v] = (uint8_t)v;
        tone[200] = 100;
        tone[100] = 50;
        const struct { uint8_t rgb[3]; int ink[IW_INKS]; } cases[] = {
            /* untoned the planes are 200 and nothing prints; toned, a gray of 100 is black */
            { { 200, 200, 200 }, { [IW_BLACK] = 1 } },
            /* (255, 100, 255): magenta alone, its plane 100 */
            { { 255, 200, 255 }, { [IW_MAGENTA] = 1 } },
            /* a pale blue; toned it is (100, 100, 255): cyan at 155, and magenta, giving up
             * half of what it shares with cyan, at 78, too little to print */
            { { 200, 200, 255 }, { [IW_CYAN] = 1 } },
        };
        for (unsigned c = 0; c < sizeof cases / sizeof cases[0]; c++) {
            uint8_t rgb[W * 3];
            for (int x = 0; x < W; x++) memcpy(rgb + x * 3, cases[c].rgb, 3);
            uint8_t b[IW_INKS][W / 8];
            uint8_t *const bits[IW_INKS] = { b[0], b[1], b[2], b[3] };
            ink_screens_t s;
            CHECK_EQ_INT(ink_screens_init(&s, HT_THRESHOLD, 0, W), 0);

            ink_screens_row(&s, rgb, bits);             /* no curve: nothing prints */
            for (int i = 0; i < IW_INKS; i++) CHECK_EQ_INT(b[i][0] | b[i][1], 0);

            ink_screens_set_tone(&s, tone);
            ink_screens_row(&s, rgb, bits);
            for (int i = 0; i < IW_INKS; i++) {
                int want = cases[c].ink[i] ? 0xFF : 0x00;
                CHECK_EQ_INT(b[i][0], want);
                CHECK_EQ_INT(b[i][1], want);
            }

            ink_screens_set_tone(&s, NULL);             /* and NULL takes it off again */
            ink_screens_row(&s, rgb, bits);
            for (int i = 0; i < IW_INKS; i++) CHECK_EQ_INT(b[i][0] | b[i][1], 0);
            ink_screens_free(&s);
        }
    }


    /* Before the split, not after it. A curve that scales tells the two apart where the
     * one above cannot: v / 2 on (100, 200, 200) makes (50, 100, 100) before the split,
     * a dark teal, whose cyan is at full strength in the room its black leaves: cyan
     * prints and black, at 30%, does not. Split first, the planes are halved and all
     * four print. Each pixel is checked against ink_split run on
     * the toned row, and the other order is worked out too to show it would have printed
     * something else. */
    {
        enum { W = 16, N = 5 };
        uint8_t tone[256];
        for (int v = 0; v < 256; v++) tone[v] = (uint8_t)(v / 2);
        static const uint8_t px[N][3] = {
            { 100, 200, 200 }, { 255, 200, 100 }, { 240, 100, 255 }, { 200, 200, 200 }, { 90, 250, 60 },
        };
        int other_order = 0;
        for (int n = 0; n < N; n++) {
            uint8_t rgb[W * 3], toned[W * 3], untoned_planes[IW_INKS][W], toned_planes[IW_INKS][W];
            for (int x = 0; x < W; x++)
                for (int c = 0; c < 3; c++) {
                    rgb[x * 3 + c] = px[n][c];
                    toned[x * 3 + c] = tone[px[n][c]];
                }
            uint8_t *const up[IW_INKS] = { untoned_planes[0], untoned_planes[1], untoned_planes[2], untoned_planes[3] };
            uint8_t *const tp[IW_INKS] = { toned_planes[0], toned_planes[1], toned_planes[2], toned_planes[3] };
            ink_split(rgb, W, up);
            ink_split(toned, W, tp);

            uint8_t b[IW_INKS][W / 8];
            uint8_t *const bits[IW_INKS] = { b[0], b[1], b[2], b[3] };
            ink_screens_t s;
            CHECK_EQ_INT(ink_screens_init(&s, HT_THRESHOLD, 0, W), 0);
            ink_screens_set_tone(&s, tone);
            ink_screens_row(&s, rgb, bits);
            int differs = 0;
            for (int i = 0; i < IW_INKS; i++) {
                int before = tp[i][0] < 128 ? 0xFF : 0x00;
                int after = tone[up[i][0]] < 128 ? 0xFF : 0x00;     /* the planes toned after the split */
                CHECK_EQ_INT(b[i][0], before);
                CHECK_EQ_INT(b[i][1], before);
                differs |= before != after;
            }
            other_order += differs;
            if (n == 0)                                  /* only cyan prints */
                for (int i = 0; i < IW_INKS; i++) CHECK_EQ_INT(b[i][0], i == IW_CYAN ? 0xFF : 0x00);
            ink_screens_free(&s);
        }
        CHECK_EQ_INT(other_order, N);                    /* every pixel here would have gone differently */
    }

    

    /* A dark colour keeps its hue (the ribbon's split). A dark green (54, 87, 6) takes black
     * for its gray and its depth, about a quarter of the page once the ribbon's tone curve has it
     * (a yellow-green, it takes much of yellow's black, ribbon_black.h); cyan and yellow are
     * stretched into the room that leaves, so yellow is solid there.
     * No magenta, and no colour under a black dot. */
    {
        enum { W = 256, R = 64, NB = W / 8 };
        uint8_t rgb[W * 3];
        for (int x = 0; x < W; x++) { rgb[x * 3] = 54; rgb[x * 3 + 1] = 87; rgb[x * 3 + 2] = 6; }
        uint8_t b[IW_INKS][NB];
        uint8_t *const bits[IW_INKS] = { b[0], b[1], b[2], b[3] };
        ink_screens_t s;
        CHECK_EQ_INT(ink_screens_init(&s, HT_ATKINSON, 0, W), 0);
        int dots[IW_INKS] = { 0 }, under = 0;
        for (int y = 0; y < R; y++) {
            ink_screens_row(&s, rgb, bits);
            for (int i = 0; i < IW_INKS; i++)
                for (int n = 0; n < NB; n++) {
                    dots[i] += __builtin_popcount(b[i][n]);
                    if (i != IW_BLACK) under += __builtin_popcount(b[i][n] & b[IW_BLACK][n]);
                }
        }
        ink_screens_free(&s);
        const int page = W * R;
        printf("  dark green: %d black, %d cyan, %d magenta, %d yellow of %d\n",
               dots[IW_BLACK], dots[IW_CYAN], dots[IW_MAGENTA], dots[IW_YELLOW], page);
        CHECK(dots[IW_BLACK] > page * 24 / 100 && dots[IW_BLACK] < page * 30 / 100);
        CHECK(dots[IW_CYAN] > page * 52 / 100 && dots[IW_CYAN] < page * 58 / 100);
        CHECK_EQ_INT(dots[IW_YELLOW], page - dots[IW_BLACK]);
        CHECK_EQ_INT(dots[IW_MAGENTA], 0);
        CHECK_EQ_INT(under, 0);

        /* Nor on a mask screen, where cyan reads black's tile upside down and is beside its
         * dots only until the two fill the page: a navy's cyan is solid and its black is not
         * nothing, so every black dot would have had a cyan one under it. */
        static const ht_algo_t masks[] = { HT_BAYER, HT_BLUENOISE, HT_APPLE };
        for (unsigned a = 0; a < sizeof masks / sizeof masks[0]; a++) {
            for (int x = 0; x < W; x++) { rgb[x * 3] = 0; rgb[x * 3 + 1] = 0; rgb[x * 3 + 2] = 128; }
            CHECK_EQ_INT(ink_screens_init(&s, masks[a], 0, W), 0);
            int black = 0, cyan = 0;
            under = 0;
            for (int y = 0; y < R; y++) {
                ink_screens_row(&s, rgb, bits);
                for (int n = 0; n < NB; n++) {
                    black += __builtin_popcount(b[IW_BLACK][n]);
                    cyan += __builtin_popcount(b[IW_CYAN][n]);
                    for (int i = 0; i < IW_INKS; i++)
                        if (i != IW_BLACK) under += __builtin_popcount(b[i][n] & b[IW_BLACK][n]);
                }
            }
            ink_screens_free(&s);
            CHECK(black > 0);
            CHECK_EQ_INT(cyan, page - black);                /* cyan fills what black leaves */
            CHECK_EQ_INT(under, 0);
        }

        /* No black: (0, 200, 255)'s planes go to the screens as ink_split made them. */
        uint8_t sky[W * 3], pl[IW_INKS][W], want[NB];
        uint8_t *const planes[IW_INKS] = { pl[0], pl[1], pl[2], pl[3] };
        for (int x = 0; x < W; x++) { sky[x * 3] = 0; sky[x * 3 + 1] = 200; sky[x * 3 + 2] = 255; }
        ink_split(sky, W, planes);
        ht_t h;
        CHECK_EQ_INT(ht_init(&h, HT_ATKINSON, W), 0);
        ink_screen_phase(&h, IW_CYAN);
        CHECK_EQ_INT(ink_screens_init(&s, HT_ATKINSON, 0, W), 0);
        for (int y = 0; y < 8; y++) {
            ink_screens_row(&s, sky, bits);
            ht_row(&h, pl[IW_CYAN], want);
            CHECK_EQ_MEM(b[IW_CYAN], want, NB);
            CHECK_EQ_INT(b[IW_BLACK][0] | b[IW_BLACK][NB - 1], 0);
        }
        ht_free(&h);
        ink_screens_free(&s);
    }

    /* The same green in blue noise, a mask screen: black on about a third, cyan beside it,
     * and yellow on all the paper black leaves. */
    {
        enum { W = 256, R = 64, NB = W / 8 };
        uint8_t rgb[W * 3];
        for (int x = 0; x < W; x++) { rgb[x * 3] = 54; rgb[x * 3 + 1] = 87; rgb[x * 3 + 2] = 6; }
        uint8_t b[IW_INKS][NB];
        uint8_t *const bits[IW_INKS] = { b[0], b[1], b[2], b[3] };
        ink_screens_t s;
        CHECK_EQ_INT(ink_screens_init(&s, HT_BLUENOISE, 0, W), 0);
        int dots[IW_INKS] = { 0 }, under = 0;
        for (int y = 0; y < R; y++) {
            ink_screens_row(&s, rgb, bits);
            for (int i = 0; i < IW_INKS; i++)
                for (int n = 0; n < NB; n++) {
                    dots[i] += __builtin_popcount(b[i][n]);
                    if (i != IW_BLACK) under += __builtin_popcount(b[i][n] & b[IW_BLACK][n]);
                }
        }
        ink_screens_free(&s);
        const int page = W * R;
        printf("  dark green, blue noise: %d black, %d cyan, %d yellow of %d\n",
               dots[IW_BLACK], dots[IW_CYAN], dots[IW_YELLOW], page);
        CHECK(dots[IW_BLACK] > page * 29 / 100 && dots[IW_BLACK] < page * 35 / 100);
        CHECK(dots[IW_CYAN] > page * 44 / 100 && dots[IW_CYAN] < page * 50 / 100);
        CHECK_EQ_INT(dots[IW_YELLOW], page - dots[IW_BLACK]);
        CHECK_EQ_INT(under, 0);
    }

    /* The inkjet's split is its own: a colour may print under its black. */
    {
        enum { W = 64, NB = W / 8 };
        uint8_t rgb[W * 3];
        for (int x = 0; x < W; x++) { rgb[x * 3] = 40; rgb[x * 3 + 1] = 40; rgb[x * 3 + 2] = 0; }
        uint8_t b[IW_INKS][NB];
        uint8_t *const bits[IW_INKS] = { b[0], b[1], b[2], b[3] };
        ink_screens_t s;
        CHECK_EQ_INT(ink_screens_init(&s, HT_THRESHOLD, 0, W), 0);
        ink_screens_set_inkjet(&s, 1);
        ink_screens_row(&s, rgb, bits);
        CHECK_EQ_INT(b[IW_BLACK][0], 0xFF);
        CHECK_EQ_INT(b[IW_YELLOW][0], 0xFF);
        ink_screens_free(&s);
    }

TEST_END;
}
