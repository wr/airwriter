// SPDX-License-Identifier: GPL-3.0-or-later
#include "ink.h"
#include "bigmem.h"
#include "ribbon_black.h"
#include "ribbon_tone.h"
#include <stdlib.h>
#include <string.h>

// An inkjet's split (ink_screens_set_inkjet): a colour prints in its own inks, so a red or a blue
// has no black dots in it and a navy stays blue. Black takes a pixel's gray (the least of cyan,
// magenta and yellow): all of it for a gray, less the more colourful it is, none at
// INKJET_CHROMA from gray; and in a dark colour more again, none at INKJET_DEEP and all of it at
// full black, so the darkest colours keep some depth. The colour inks print what lies above that
// gray at its full strength, as if no darker than its hue, and less so the nearer gray. Wells
// chose this on paper on a Color StyleWriter 2500 (2026-11-20, version F): it still prints a very
// dark colour lighter than it is, a chocolate brown as a deep orange (SPEC 3.16).
#define INKJET_CHROMA 96
#define INKJET_DEEP 96
static void split_inkjet(const uint8_t *rgb, uint32_t w, const uint8_t *tone,
                         uint8_t *const planes[IW_INKS])
{
    for (uint32_t x = 0; x < w; x++, rgb += 3) {
        uint8_t r = rgb[0], g = rgb[1], b = rgb[2];
        if (tone) { r = tone[r]; g = tone[g]; b = tone[b]; }
        int c = 255 - r, m = 255 - g, y = 255 - b;
        int lo = c < m ? (c < y ? c : y) : (m < y ? m : y);
        int hi = c > m ? (c > y ? c : y) : (m > y ? m : y);
        int chroma = hi - lo;
        int gray = chroma >= INKJET_CHROMA ? 0 : (INKJET_CHROMA - chroma) * 256 / INKJET_CHROMA;
        int deep = lo <= INKJET_DEEP ? 0 : (lo - INKJET_DEEP) * 256 / (255 - INKJET_DEEP);
        int k = lo * (gray > deep ? gray : deep) / 256;
        int full = lo >= 255 ? 0 : 255 * 256 / (255 - lo);          // 8.8
        int f = 256 + (full - 256) * (256 - gray) / 256;
        int cc = (c - lo) * f / 256, mm = (m - lo) * f / 256, yy = (y - lo) * f / 256;
        planes[IW_BLACK][x]   = (uint8_t)(255 - k);
        planes[IW_CYAN][x]    = (uint8_t)(255 - (cc > 255 ? 255 : cc));
        planes[IW_MAGENTA][x] = (uint8_t)(255 - (mm > 255 ? 255 : mm));
        planes[IW_YELLOW][x]  = (uint8_t)(255 - (yy > 255 ? 255 : yy));
    }
}

void ink_screens_set_inkjet(ink_screens_t *s, int on)
{
    s->inkjet = on;
}

// tone, if there is one, goes on each channel first: it is a curve on light, so it
// goes before the split.
//
// A colour's dark comes from its own inks, not from black. The ribbon's black dots are
// wider than their cells: two thirds of black on a dark green left no paper for its cyan and
// yellow and it printed gray (bench strips on an ImageWriter II, 2026-12-07). So each ink is
// the colour at full strength, (mx - channel) / mx, and black takes only the gray that is in
// the colour, (255 - mx) * mn / mx: a gray is all black as before, a pure colour has none.
//
// A colour still has to darken on its way to black, and the black that takes is measured
// (ribbon_black.h, tools/chart/black.py from print chart 4, 2026-12-08): a colour is to print
// as dark as a gray of the same lightness does. Yellow's and magenta's inks are light, so a
// dark yellow, red or magenta needs much more black than a dark green, cyan or blue, whose own
// inks are darker: W-1269's one black for every hue printed dark yellows, reds, magentas and
// browns 5 to 20 L* lighter than grays of the same lightness on chart 4, and photos lost their
// contrast (2026-12-10). No hue takes less than that
// black, which kept a dark green green, and none at full strength. The table is by hue, six of
// them; a colour between two takes theirs by how far it is between them, as HSV's hue is
// reckoned. A colour part gray takes its gray's black and this by how gray it is.
static unsigned hue_black(unsigned r, unsigned g, unsigned b, unsigned mx, unsigned mn)
{
    unsigned d = mx - mn, h, f;
    if (!d) return 0;                                      // a gray: all its black is its gray's
    if (r == mx && b == mn)      { h = 0; f = g - mn; }    // red to yellow
    else if (g == mx && b == mn) { h = 1; f = mx - r; }    // yellow to green
    else if (g == mx && r == mn) { h = 2; f = b - mn; }    // green to cyan
    else if (b == mx && r == mn) { h = 3; f = mx - g; }    // cyan to blue
    else if (b == mx && g == mn) { h = 4; f = r - mn; }    // blue to magenta
    else                         { h = 5; f = mx - b; }    // magenta to red
    return (ribbon_black[h][mx] * (d - f) + ribbon_black[h == 5 ? 0 : h + 1][mx] * f + d / 2) / d;
}

static void split(const uint8_t *rgb, uint32_t w, const uint8_t *tone, uint8_t *const planes[IW_INKS])
{
    for (uint32_t x = 0; x < w; x++, rgb += 3) {
        uint8_t r = rgb[0], g = rgb[1], b = rgb[2];
        if (tone) { r = tone[r]; g = tone[g]; b = tone[b]; }
        unsigned mx = r > g ? (r > b ? r : b) : (g > b ? g : b);
        unsigned mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
        if (!mx) {
            planes[IW_BLACK][x] = 0;
            planes[IW_CYAN][x] = planes[IW_MAGENTA][x] = planes[IW_YELLOW][x] = 255;
            continue;
        }
        unsigned k = ((255u - mx) * mn + hue_black(r, g, b, mx, mn) * (mx - mn) + mx / 2) / mx;
        planes[IW_BLACK][x]   = (uint8_t)(255u - k);
        unsigned c = ((mx - r) * 255u + mx / 2) / mx, m = ((mx - g) * 255u + mx / 2) / mx;
        // The ribbon's cyan and magenta at full make purple, not blue (print chart 3: 40 to
        // 70 degrees off). Magenta gives up half of what it shares with cyan, which is all of
        // a blue's and none of a magenta's or a red's; the two meet only between cyan and
        // magenta, where there is no yellow.
        m -= (c < m ? c : m) / 2;
        planes[IW_CYAN][x]    = (uint8_t)(255u - c);
        planes[IW_MAGENTA][x] = (uint8_t)(255u - m);
        planes[IW_YELLOW][x]  = (uint8_t)(255u - ((mx - b) * 255u + mx / 2) / mx);
    }
}

void ink_split(const uint8_t *rgb, uint32_t w, uint8_t *const planes[IW_INKS])
{
    split(rgb, w, NULL, planes);
}

void ink_gray(const uint8_t *rgb, uint32_t w, uint8_t *gray)
{
    for (uint32_t x = 0; x < w; x++, rgb += 3)
        gray[x] = (uint8_t)((77u * rgb[0] + 150u * rgb[1] + 29u * rgb[2] + 128u) >> 8);
}

static const iw_ink_t ink_order[IW_INKS] = { IW_BLACK, IW_CYAN, IW_MAGENTA, IW_YELLOW };
typedef struct { uint32_t dx, dy; int invert; } ink_phase_t;
static const ink_phase_t ink_phase[IW_INKS] = {
    [IW_BLACK]   = {  0,  0, 0 },
    [IW_CYAN]    = {  0,  0, 1 },
    [IW_MAGENTA] = { 36, 36, 0 },
    [IW_YELLOW]  = { 36, 36, 1 },
};
// Apple's 16-pixel tile is not placed by hand: the drivers read it from its corner
// for cyan, magenta and yellow, and turned over for black (halftone.c, HT_APPLE).
static const ink_phase_t apple_phase[IW_INKS] = {
    [IW_BLACK]   = { 0, 0, 1 },
    [IW_CYAN]    = { 0, 0, 0 },
    [IW_MAGENTA] = { 0, 0, 0 },
    [IW_YELLOW]  = { 0, 0, 0 },
};

void ink_screen_phase(ht_t *h, iw_ink_t ink)
{
    const ink_phase_t *p = h->algo == HT_APPLE ? &apple_phase[ink] : &ink_phase[ink];
    ht_set_phase(h, p->dx, p->dy, p->invert);
}

int ink_screens_init(ink_screens_t *s, ht_algo_t algo, int gain, uint32_t w)
{
    memset(s, 0, sizeof *s);
    s->w = w;
    int ready = 0;
    for (; ready < IW_INKS; ready++) {
        s->plane[ready] = big_malloc(w);
        if (!s->plane[ready] || ht_init(&s->ht[ready], algo, w)) break;
        ht_set_gain(&s->ht[ready], gain);
        ink_screen_phase(&s->ht[ready], (iw_ink_t)ready);
    }
    s->avoid = ready == IW_INKS ? big_calloc((w + 7) / 8, 1) : NULL;
    if (s->avoid) return 0;
    // A half-built set: ht_free and free both take what was never made.
    for (int i = 0; i < IW_INKS; i++) {
        if (i < ready) ht_free(&s->ht[i]);
        free(s->plane[i]);
    }
    memset(s, 0, sizeof *s);
    return -1;
}

void ink_screens_set_tone(ink_screens_t *s, const uint8_t curve[256])
{
    s->tone = curve;
}

// On a mask screen an ink that reads black's tile upside down is beside black's dots already,
// every one of its dots, until the two fill the page: cyan, and on Apple's tile all three.
static int beside_black(ht_algo_t algo, iw_ink_t i)
{
    if (algo == HT_ATKINSON || algo == HT_FLOYD || algo == HT_THRESHOLD) return 0;
    const ink_phase_t *p = algo == HT_APPLE ? apple_phase : ink_phase;
    return p[i].dx == p[IW_BLACK].dx && p[i].dy == p[IW_BLACK].dy && p[i].invert != p[IW_BLACK].invert;
}

// The ribbon's colours as tints of the room black leaves. Black's dots take 255 - mx of the
// page (mx here is black's plane) and no colour prints under one (ink_screens_row), so a colour that is to cover mx - r of
// the page covers (mx - r) / mx of what is left: a dark green's 32% of yellow is 93% of the
// third of the page its black leaves. Screened as a tint of the whole page, blue noise put two
// thirds of that yellow under black dots, where it does not show, and Atkinson, which prints no
// dot under about 12%, printed none of the green's 13% of cyan. An ink that is beside black
// already stays as it is. With no black, mx is 255 and nothing changes.
static void room(uint8_t *const planes[IW_INKS], uint32_t w, ht_algo_t algo)
{
    const uint8_t *k = planes[IW_BLACK];
    for (int i = 0; i < IW_INKS; i++) {
        if (i == IW_BLACK || beside_black(algo, (iw_ink_t)i)) continue;
        uint8_t *p = planes[i];
        for (uint32_t x = 0; x < w; x++) {
            unsigned mx = k[x], ink = 255u - p[x];                     // ink is mx - channel
            if (mx == 255) continue;
            unsigned t = mx ? (ink * 255u + mx / 2) / mx : 0;          // all the room, at most
            p[x] = (uint8_t)(255u - (t > 255u ? 255u : t));
        }
    }
}

void ink_screens_row(ink_screens_t *s, const uint8_t *rgb, uint8_t *const bits[IW_INKS])
{
    if (s->inkjet) split_inkjet(rgb, s->w, s->tone, s->plane);
    else {
        split(rgb, s->w, s->tone, s->plane);
        room(s->plane, s->w, s->ht[IW_BLACK].algo);
        // Each ink's tint as the ribbon needs it asked for (ribbon_tone.h): cyan and yellow
        // print a tint about as asked, where a 50% tint has to cover 78% of the paper to look
        // 50%, and black's and magenta's wider dots get most of the way by themselves.
        for (int i = 0; i < IW_INKS; i++) {
            uint8_t *p = s->plane[i];
            const uint8_t *t = ribbon_tone[i];
            for (uint32_t x = 0; x < s->w; x++) p[x] = t[p[x]];
        }
    }
    size_t nb = (s->w + 7) / 8;
    memset(s->avoid, 0, nb);
    for (int k = 0; k < IW_INKS; k++) {
        iw_ink_t i = ink_order[k];
        // The ribbon's black hides a colour under it: the colours print beside its dots only.
        // An ink that reads black's tile upside down (beside_black) is beside them already
        // until the two fill the page, and past that (a navy's solid cyan) loses the dots
        // black covers like any other.
        const uint8_t *under = !s->inkjet && i != IW_BLACK ? bits[IW_BLACK] : NULL;
        ht_row_under(&s->ht[i], s->plane[i], s->avoid, under, bits[i]);
        for (size_t b = 0; b < nb; b++) s->avoid[b] |= bits[i][b];
    }
}

void ink_screens_free(ink_screens_t *s)
{
    for (int i = 0; i < IW_INKS; i++) {
        ht_free(&s->ht[i]);
        free(s->plane[i]);
    }
    free(s->avoid);
    memset(s, 0, sizeof *s);
}
