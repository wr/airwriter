// SPDX-License-Identifier: GPL-3.0-or-later
//
// Grayscale to 1bpp. Input is luminance, 0 = black. Output bit set = ink.
//
// Two kinds of screen. The error-diffusion ones (Atkinson, Floyd-Steinberg)
// carry what a pixel could not print to its neighbours and scan serpentine,
// each row the other way, so no diagonal worm can form. The mask screens
// (Bayer, blue noise, Apple's) compare each pixel with a fixed tile and carry
// nothing, so type stays exactly where it was drawn; the blue-noise tile has no
// weave. Apple's is the 16 x 16 pattern the Color StyleWriter drivers print flat
// colour and text with (apple_tables.h).
//
// A dot on this printer is as wide as its row, so neighbours overlap and a
// tint prints darker than its bits: ht_set_gain puts a tone curve ahead of
// every screen that asks for fewer dots in the midtones to make up for it.
#pragma once
#include <stdint.h>
#include <stddef.h>

// Screens are stored by name ("apple" and the rest, ht_algo_from_name), so the order
// is only a convention: new ones go last.
// HT_APPLE_LW (W-1102) is Apple's 8 x 8 clustered-dot screen for the Personal LaserWriter
// 300 (apple_tables_lw.h): a QuickDraw LaserWriter's "Apple" screen. It has no name of its
// own: a record that stores "apple" gets it through its family, never ht_algo_from_name.
typedef enum { HT_THRESHOLD, HT_ATKINSON, HT_FLOYD, HT_BAYER, HT_BLUENOISE, HT_APPLE,
               HT_APPLE_LW } ht_algo_t;

typedef struct {
    ht_algo_t algo;
    uint32_t  width;
    int16_t  *err;      // 3 rows of width and 2 columns' slack a side, a ring by row index % 3;
                        // Atkinson's and Floyd-Steinberg's only, NULL for a mask screen
    uint32_t  y;
    uint8_t   tone[256];    // the curve every gray goes through; identity until ht_set_tone or ht_set_gain
    const uint8_t *tone_base;   // ht_set_tone's curve, which tone[] is the gain curve put on top of
    int       gain_pct;         // ht_set_gain's
    uint32_t  phase_x, phase_y; // where in its tile a mask screen starts
    int       invert;       // mask screen read upside down (255 - t; Apple's, 254 - t)
} ht_t;

int  ht_init(ht_t *h, ht_algo_t algo, uint32_t width);
void ht_row(ht_t *h, const uint8_t *gray, uint8_t *bits);
void ht_free(ht_t *h);
int  ht_algo_from_name(const char *name, ht_algo_t *out);

// Dot gain at a 50% tint, in percent: 20 means a tint asked at half prints
// at seventy. The curve asks for the number of dots that will read right
// once they have spread; 0 and 255 stay themselves. 0 removes the curve.
void ht_set_gain(ht_t *h, int gain_pct);

// W-1174: the curve for a laser whose toner spreads (a QuickDraw LaserWriter), for
// ht_set_tone: ht_set_gain's law at gain_pct for the grays between, 24 and under solid so
// black type and a QR code's squares print black, eased into the law over 25 to 39 so a dark
// picture has no step, and 253 and over paper so a page's near-white prints nothing.
void ht_toner_curve(uint8_t curve[256], int gain_pct);

// A tone curve ahead of every screen: each gray, 0 black to 255 white, goes through
// curve[] first (Apple's GAMA curves, apple_tables.h). NULL is none. The curve is
// kept, not copied, so it has to outlive the halftoner. ht_set_gain puts the dot
// gain curve on top of it, whichever of the two is set first: tone[v] is the gain
// curve at curve[v]. HT_APPLE_LW ignores it: that screen has its own curve.
void ht_set_tone(ht_t *h, const uint8_t curve[256]);

// Mask screens only: start the tile dx, dy in, and read it upside down if
// asked. Two inks on the same tile upside down to each other never share a
// dot in a light tint; two on tiles far apart share them only by chance. Apple's
// tile reads "upside down" as the Color StyleWriter drivers' black ink does: its
// threshold mirrored about 254, the tile's largest (halftone.c).
void ht_set_phase(ht_t *h, uint32_t dx, uint32_t dy, int invert);

// As ht_row, but where `avoid` has a bit set (an earlier ink's dot) this
// pixel has to be a quarter darker to print; what it then does not print is
// carried on by the error diffusion, so the tint stays right and the dots
// spread out. Mask screens keep inks apart by phase and ignore it. NULL
// avoid is ht_row.
void ht_row_avoid(ht_t *h, const uint8_t *gray, const uint8_t *avoid, uint8_t *bits);

// As ht_row_avoid, but where `under` has a bit set (a dot of an ink that hides
// this one, black) this ink prints nothing and the pixel is no part of its
// picture: `gray` there is ignored, and the error diffusion carries what
// reached it on whole. So `gray` is the tint wanted in the room the other ink
// leaves, not on the whole page. NULL under is ht_row_avoid.
void ht_row_under(ht_t *h, const uint8_t *gray, const uint8_t *avoid, const uint8_t *under,
                  uint8_t *bits);

// Test hooks: error carried for a row `ahead` rows from now, at column x; the
// blue-noise tile at x, y.
int16_t ht_peek_err(const ht_t *h, uint32_t ahead, uint32_t x);
uint8_t ht_bluenoise_at(uint32_t x, uint32_t y);
