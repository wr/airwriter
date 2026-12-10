// SPDX-License-Identifier: GPL-3.0-or-later
#include "halftone.h"
#include "bigmem.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "bluenoise64.h"
#include "apple_tables.h"
#include "apple_tables_lw.h"

// The error rows carry ERR_PAD columns of slack on each side: a kernel tap past either edge of
// the page lands there, where no pixel reads it and its row's clearing wipes it, so no tap
// needs a check (W-1143).
#define ERR_PAD 2

// Bill Atkinson's kernel, written for the Macintosh in the same years the
// ImageWriter shipped. It spreads only 6/8 of the error on purpose, which is
// why it holds contrast on a bilevel device with no ink density control.
static const uint8_t bayer8[8][8] = {
    {  0, 32,  8, 40,  2, 34, 10, 42 },
    { 48, 16, 56, 24, 50, 18, 58, 26 },
    { 12, 44,  4, 36, 14, 46,  6, 38 },
    { 60, 28, 52, 20, 62, 30, 54, 22 },
    {  3, 35, 11, 43,  1, 33,  9, 41 },
    { 51, 19, 59, 27, 49, 17, 57, 25 },
    { 15, 47,  7, 39, 13, 45,  5, 37 },
    { 63, 31, 55, 23, 61, 29, 53, 21 },
};

int ht_init(ht_t *h, ht_algo_t algo, uint32_t width)
{
    memset(h, 0, sizeof *h);
    if (!width) return -1;
    h->algo  = algo;
    h->width = width;
    for (int v = 0; v < 256; v++) h->tone[v] = (uint8_t)v;
    // Only error diffusion carries error: a mask screen holds none (W-1174: a Personal
    // LaserWriter 300's page has two halftoners, and 14 KB each counts there).
    if (algo != HT_ATKINSON && algo != HT_FLOYD) return 0;
    h->err   = big_calloc((size_t)(width + 2 * ERR_PAD) * 3, sizeof *h->err);
    return h->err ? 0 : -1;
}

void ht_free(ht_t *h) { free(h->err); h->err = NULL; }

int ht_algo_from_name(const char *name, ht_algo_t *out)
{
    if (!name) return -1;
    if (!strcmp(name, "threshold")) { *out = HT_THRESHOLD; return 0; }
    if (!strcmp(name, "atkinson"))  { *out = HT_ATKINSON;  return 0; }
    if (!strcmp(name, "floyd"))     { *out = HT_FLOYD;     return 0; }
    if (!strcmp(name, "bayer"))     { *out = HT_BAYER;     return 0; }
    if (!strcmp(name, "bluenoise")) { *out = HT_BLUENOISE; return 0; }
    if (!strcmp(name, "apple"))     { *out = HT_APPLE;     return 0; }
    return -1;
}

// A dot's printed area over its cell's, as a power: dots laid at random
// cover 1 - (1 - a)^k of the paper for a of them per cell. The gain asked
// for at a half tint fixes k, and the curve is that law run backwards, so
// the dots asked for are the ones that will read right once they have
// spread. Gray is paper-fraction, so the curve lifts the midtones.
static void gain_curve(int gain_pct, uint8_t curve[256])
{
    if (gain_pct <= 0 || gain_pct >= 50) {
        for (int v = 0; v < 256; v++) curve[v] = (uint8_t)v;
        return;
    }
    double k = log(1.0 / (0.5 - gain_pct / 100.0)) / log(2.0);
    for (int v = 0; v < 256; v++) {
        double t = 255.0 * pow(v / 255.0, 1.0 / k) + 0.5;
        curve[v] = (uint8_t)(t > 255 ? 255 : t);
    }
    curve[0] = 0;
    curve[255] = 255;
}

void ht_toner_curve(uint8_t curve[256], int gain_pct)
{
    gain_curve(gain_pct, curve);            // in place: no table on the caller's stack
    for (int v = 0; v < 256; v++) {
        int c = curve[v];
        if (v <= 24) c = 0;
        else if (v < 40) c = (c * (v - 24) + 8) / 16;     // from solid to the law
        else if (v >= 253) c = 255;
        // A gray that isn't paper prints a dot somewhere: 255 would print none.
        if (v < 253 && c > 254) c = 254;
        curve[v] = (uint8_t)c;
    }
}

// tone[] is the gain curve, if any, put on top of the tone curve, if any.
static void retone(ht_t *h)
{
    uint8_t gain[256];
    gain_curve(h->gain_pct, gain);
    for (int v = 0; v < 256; v++) h->tone[v] = gain[h->tone_base ? h->tone_base[v] : v];
}

void ht_set_gain(ht_t *h, int gain_pct)
{
    h->gain_pct = gain_pct;
    retone(h);
}

void ht_set_tone(ht_t *h, const uint8_t curve[256])
{
    h->tone_base = h->algo == HT_APPLE_LW ? NULL : curve;   // its own curve, in ht_row_avoid
    retone(h);
}

void ht_set_phase(ht_t *h, uint32_t dx, uint32_t dy, int invert)
{
    h->phase_x = dx;
    h->phase_y = dy;
    h->invert  = invert;
}

uint8_t ht_bluenoise_at(uint32_t x, uint32_t y)
{
    return bluenoise64[(y & 63) * 64 + (x & 63)];
}

static int16_t *errrow(const ht_t *h, uint32_t y)
{
    return h->err + (size_t)(y % 3) * (h->width + 2 * ERR_PAD) + ERR_PAD;
}

int16_t ht_peek_err(const ht_t *h, uint32_t ahead, uint32_t x)
{
    return h->err ? errrow(h, h->y + ahead)[x] : 0;
}

static inline void set_ink(uint8_t *bits, uint32_t x)
{
    bits[x >> 3] |= (uint8_t)(0x80 >> (x & 7));
}

// Atkinson or Floyd-Steinberg, serpentine: dir is +1 on a row scanned left to right and -1 on
// one scanned back, and the kernel is mirrored with it, so "ahead" is always the way the scan
// goes. Row pointers are taken once a row and the screen chosen once a row (W-1143).
// `under` marks an earlier ink's dots that hide this ink: such a pixel prints nothing and is no
// part of this ink's picture, so what was carried to it moves on whole, half along the row and
// half to the row below.
static void diffuse_row(ht_t *h, const uint8_t *gray, const uint8_t *avoid, const uint8_t *under,
                        uint8_t *bits)
{
    const int32_t w = (int32_t)h->width;
    int16_t *r0 = errrow(h, h->y), *r1 = errrow(h, h->y + 1), *r2 = errrow(h, h->y + 2);
    const uint8_t *tone = h->tone;
    const int atkinson = h->algo == HT_ATKINSON;
    const int dir = (h->y & 1) ? -1 : 1;
    int32_t x = dir > 0 ? 0 : w - 1;

    for (int32_t i = 0; i < w; i++, x += dir) {
        int v = tone[gray[x]];
        int carried = r0[x];
        if (under && (under[x >> 3] & (0x80 >> (x & 7)))) {
            r0[x + dir] += (int16_t)(carried / 2);
            r1[x]       += (int16_t)(carried - carried / 2);
            continue;
        }
        // White with nothing carried prints nothing and carries nothing on: most of a page.
        if (v == 255 && carried == 0) continue;
        // The published algorithms derive the quantisation error from the
        // unclamped accumulated value. Clamping here instead would discard
        // error whenever a pixel overshoots, which lightens or darkens the
        // result and loses detail in extremes.
        int raw = v + carried;
        int cut = (avoid && (avoid[x >> 3] & (0x80 >> (x & 7)))) ? 64 : 128;
        int out = raw < cut ? 0 : 255;
        if (!out) set_ink(bits, (uint32_t)x);
        int err = raw - out;
        if (atkinson) {
            int e = err / 8;                    // six neighbours, one eighth each
            r0[x + dir]     += (int16_t)e;
            r0[x + 2 * dir] += (int16_t)e;
            r1[x - dir]     += (int16_t)e;
            r1[x]           += (int16_t)e;
            r1[x + dir]     += (int16_t)e;
            r2[x]           += (int16_t)e;
        } else {                                // Floyd-Steinberg
            r0[x + dir] += (int16_t)(err * 7 / 16);
            r1[x - dir] += (int16_t)(err * 3 / 16);
            r1[x]       += (int16_t)(err * 5 / 16);
            r1[x + dir] += (int16_t)(err * 1 / 16);
        }
    }

    // This row's error slot is finished with; clear it, slack and all, for reuse two rows on.
    memset(r0 - ERR_PAD, 0, (size_t)(w + 2 * ERR_PAD) * sizeof *r0);
}

void ht_row(ht_t *h, const uint8_t *gray, uint8_t *bits)
{
    ht_row_avoid(h, gray, NULL, bits);
}

void ht_row_avoid(ht_t *h, const uint8_t *gray, const uint8_t *avoid, uint8_t *bits)
{
    ht_row_under(h, gray, avoid, NULL, bits);
}

void ht_row_under(ht_t *h, const uint8_t *gray, const uint8_t *avoid, const uint8_t *under,
                  uint8_t *bits)
{
    const uint32_t w = h->width;
    memset(bits, 0, (w + 7) / 8);

    if (h->algo == HT_ATKINSON || h->algo == HT_FLOYD) {
        diffuse_row(h, gray, avoid, under, bits);
        h->y++;
        return;
    }

    const uint8_t *tone = h->tone;
    const uint32_t ty = h->y + h->phase_y, px = h->phase_x;
    switch (h->algo) {
    case HT_THRESHOLD:
        for (uint32_t x = 0; x < w; x++)
            if (tone[gray[x]] < 128) set_ink(bits, x);
        break;
    case HT_BAYER: {
        int t8[8];
        for (int j = 0; j < 8; j++) {
            int t = (bayer8[ty % 8][j] * 255) / 64;
            t8[j] = h->invert ? 251 - t : t;
        }
        for (uint32_t x = 0; x < w; x++)
            if (tone[gray[x]] <= t8[(x + px) % 8]) set_ink(bits, x);
        break;
    }
    case HT_BLUENOISE: {
        // 16 cells of the tile at each level, so a flat v prints
        // (256 - v) / 256 of them; bare paper prints none at all.
        const uint8_t *row = bluenoise64 + (ty & 63) * 64;
        for (uint32_t x = 0; x < w; x++) {
            int v = tone[gray[x]];
            int t = row[(x + px) & 63];
            if (h->invert) t = 255 - t;
            if (v < 255 && v <= t) set_ink(bits, x);
        }
        break;
    }
    case HT_APPLE: {
        // The Color StyleWriter drivers' pattern: an ink prints where its
        // amount (255 less v) is over the tile's threshold. Cyan, magenta
        // and yellow read the tile as it is, black reads it mirrored about
        // 254, so black dots fall where colour dots are least likely.
        const uint8_t *row = apple_screen16 + ((ty & 15) << 4);
        for (uint32_t x = 0; x < w; x++) {
            int t = row[(x + px) & 15];
            if (h->invert) t = 254 - t;
            if (255 - tone[gray[x]] > t) set_ink(bits, x);
        }
        break;
    }
    case HT_APPLE_LW: {
        // W-1102: the Personal LaserWriter 300 driver's screen. Each gray goes through
        // its curve (GAMA 3, 0 to 33) after the gain, and prints where the tile's
        // threshold (1 to 32) is over it. A page starts on the tile's first row: where
        // Apple's driver starts it is not known.
        const uint8_t *row = apple_lw_screen8 + ((ty & 7) << 3);
        for (uint32_t x = 0; x < w; x++)
            if (row[(x + px) & 7] > apple_lw_tone[tone[gray[x]]]) set_ink(bits, x);
        break;
    }
    default:
        break;
    }
    if (under)
        for (uint32_t b = 0; b < (w + 7) / 8; b++) bits[b] &= (uint8_t)~under[b];
    h->y++;
}
