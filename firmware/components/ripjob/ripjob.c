// SPDX-License-Identifier: GPL-3.0-or-later
#include "ripjob.h"
#include "bigmem.h"
#include "resample.h"
#include "lineart.h"

#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <stdarg.h>

// The page's width at rip dpi names a sheet of the caps' list when it is within
// this many dots of its page_w: a phone rounds an A4 page by a dot or two.
#define MEDIA_SLACK 2

typedef struct {
    const ripjob_cfg_t *cfg;
    ht_t      ht;
    iw_t      iw;
    uint8_t  *bits;
    uint32_t  dst_w;
    uint32_t  y;
    // A colour page (W-1064): the ink screens (ink.h) and a 1bpp row per ink.
    iwc_t    *iwc;
    ink_screens_t inks;
    uint8_t  *ibits[IW_INKS];
    uint8_t  *gray;          // an RGB row as gray, for a black ribbon
    uint32_t  skip;          // rows of this page still to drop (top_margin < 0)
    // W-1174: text and thin lines (cfg->lineart, a gray page): rows go through it first.
    la_t      la;
    int       la_on;
    // A colour page's text and lines (W-1178): its RGB rows held while the gray goes through,
    // LA_DELAY + 1 of them, and the gray of the row going in.
    uint8_t  *la_rgb;
    uint8_t  *la_gray;
    int32_t   la_in;                    // RGB rows taken, and rows the text and lines gave back
    int32_t   la_out;
    uint32_t  room;          // W-1173: rows the roll has left for this page; UINT32_MAX off it
    int       spilled;       // W-1173: rows came past the roll's end
    // W-1143: this page's time in each part, in us (ripjob.h), while cfg->clock_us is set.
    uint32_t  t_read, t_scale, t_screen, t_second, t_out, t_emit, t_line;
} pipe_t;

static inline uint32_t clk(const pipe_t *p)
{
    return p->cfg->clock_us ? p->cfg->clock_us() : 0;
}

static void say(const ripjob_cfg_t *cfg, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));

static void say(const ripjob_cfg_t *cfg, const char *fmt, ...)
{
    if (!cfg->log) return;
    char msg[160];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    cfg->log(cfg->log_ctx, msg);
}

// One page row, its text and lines decided: halftone it, hand it to the printer stage, and
// show it to whoever asked for rows.
static void screen_row(pipe_t *p, const uint8_t *row, uint32_t w)
{
    uint32_t t0 = clk(p), t1 = t0, t2;
    if (p->cfg->stage && p->cfg->stage->gray_row) {
        p->cfg->stage->gray_row(p->cfg->stage->ctx, row, w);
        t1 = clk(p);
    }
    ht_row(&p->ht, row, p->bits);
    t2 = clk(p);
    if (p->cfg->row) p->cfg->row(p->cfg->row_ctx, p->bits, w, p->y);
    if (p->cfg->stage) p->cfg->stage->row(p->cfg->stage->ctx, p->bits);
    else if (p->skip) p->skip--;
    else if (!p->room) p->spilled = 1;
    else { iw_row(&p->iw, p->bits); p->room--; }
    p->y++;
    uint32_t t3 = clk(p);
    p->t_second += t1 - t0;
    p->t_screen += t2 - t1;
    p->t_out    += t3 - t2;
    p->t_emit   += t3 - t0;
}

// One resampled row: through the text and lines (W-1174), which hands back the row ten above
// it once there is one, then to its screen.
static void on_row(void *ctx, const uint8_t *row, uint32_t w)
{
    pipe_t *p = (pipe_t *)ctx;
    if (p->la_on) {
        uint32_t t0 = clk(p);
        row = la_push(&p->la, row);
        uint32_t t1 = clk(p);
        p->t_line += t1 - t0;
        p->t_emit += t1 - t0;
        if (!row) return;
    }
    screen_row(p, row, w);
}


// One RGB page row, its text and lines decided: split it into inks, halftone each,
// and hand the four rows to the colour strip writer, or to a stage that takes them.
static void screen_rgb_row(pipe_t *p, const uint8_t *row, uint32_t w)
{
    uint32_t t0 = clk(p);
    ink_screens_row(&p->inks, row, p->ibits);
    uint32_t t1 = clk(p);
    const uint8_t *const *bits = (const uint8_t *const *)p->ibits;
    if (p->cfg->ink_row) p->cfg->ink_row(p->cfg->row_ctx, bits, w, p->y);
    if (p->cfg->stage) p->cfg->stage->ink_row(p->cfg->stage->ctx, bits);
    else if (p->skip) p->skip--;
    else if (!p->room) p->spilled = 1;
    else { iwc_row(p->iwc, bits); p->room--; }
    p->y++;
    uint32_t t2 = clk(p);
    p->t_screen += t1 - t0;
    p->t_out    += t2 - t1;
    p->t_emit   += t2 - t0;
}

// W-1178: a colour row's text and lines. Where the gray came out decided (`dec`, lineart.h)
// and the pixel is a gray (black text, a gray line), it becomes that black or paper; a
// coloured pixel keeps its colour, so blue text stays blue.
#define LA_NEUTRAL 48
static void la_apply_rgb(uint8_t *rgb, const uint8_t *dec, uint32_t w)
{
    for (uint32_t x = 0; x < w; x++, rgb += 3) {
        uint8_t r = rgb[0], g = rgb[1], b = rgb[2];
        uint8_t hi = r > g ? (r > b ? r : b) : (g > b ? g : b);
        uint8_t lo = r < g ? (r < b ? r : b) : (g < b ? g : b);
        if (hi - lo >= LA_NEUTRAL) continue;
        uint8_t was = (uint8_t)((77u * r + 150u * g + 29u * b + 128u) >> 8);
        if (dec[x] == was) continue;
        rgb[0] = rgb[1] = rgb[2] = dec[x];
    }
}

static uint8_t *la_rgb_row(const pipe_t *p, int32_t y, uint32_t w)
{
    return p->la_rgb + (size_t)(y % (LA_DELAY + 1)) * w * 3;
}

// One resampled RGB row: through the text and lines when the page has them (its gray decides,
// ten rows behind), then to its screens.
static void on_rgb_row(void *ctx, const uint8_t *row, uint32_t w)
{
    pipe_t *p = (pipe_t *)ctx;
    if (!p->la_rgb) {
        screen_rgb_row(p, row, w);
        return;
    }
    uint32_t t0 = clk(p);
    memcpy(la_rgb_row(p, p->la_in, w), row, (size_t)w * 3);
    ink_gray(row, w, p->la_gray);
    const uint8_t *dec = la_push(&p->la, p->la_gray);
    p->la_in++;
    int32_t y = dec ? p->la_out++ : 0;        // a row comes back for each taken, in order
    if (dec) la_apply_rgb(la_rgb_row(p, y, w), dec, w);
    uint32_t t1 = clk(p);
    p->t_line += t1 - t0;
    p->t_emit += t1 - t0;
    if (dec) screen_rgb_row(p, la_rgb_row(p, y, w), w);
}

// The page's last rows, held for the ten below them.
static void la_end(pipe_t *p, uint32_t w)
{
    for (;;) {
        uint32_t t0 = clk(p);
        const uint8_t *row = la_flush(&p->la);
        int32_t y = row ? p->la_out++ : 0;    // counted as they come: a page under ten rows
        if (row && p->la_rgb) la_apply_rgb(la_rgb_row(p, y, w), row, w);   // gives fewer
        p->t_line += clk(p) - t0;
        if (!row) break;
        if (p->la_rgb) screen_rgb_row(p, la_rgb_row(p, y, w), w);
        else screen_row(p, row, w);
    }
}

// Apple's drivers start a page on the screen's second row (apple_tables.h).
static void apple_page_start(ht_t *h)
{
    ht_set_phase(h, h->phase_x, h->phase_y + 1, h->invert);
}

static int near(uint32_t a, uint32_t b)
{
    int32_t d = (int32_t)a - (int32_t)b;
    return d >= -MEDIA_SLACK && d <= MEDIA_SLACK;
}

// The sheet of the caps' list this page's width and height name (W-1102: Letter and Legal are
// both 2550 dots across at 300 dpi), an entry with no height matching any; else the first its
// width names; else the first.
static const printer_media_t *pick_media(const printer_caps_t *caps, uint32_t page_w, uint32_t page_h)
{
    for (size_t i = 0; i < caps->n_media; i++) {
        const printer_media_t *m = &caps->media_list[i];
        if (near(page_w, m->page_w) && (!m->page_h || near(page_h, m->page_h))) return m;
    }
    for (size_t i = 0; i < caps->n_media; i++)
        if (near(page_w, caps->media_list[i].page_w)) return &caps->media_list[i];
    return &caps->media_list[0];
}

// W-1173: whether a page prints on the caps' roll: its job asked, or it is more than 1/8 in
// longer than the sheet. A stage's printer has no roll.
static int on_roll(const ripjob_cfg_t *cfg, const printer_caps_t *caps, const urf_page_t *pg,
                   uint32_t res)
{
    if (cfg->stage || !caps->roll) return 0;
    if (cfg->continuous) return 1;
    uint64_t len = (uint64_t)pg->height * 2540 / res;            // 1/100 mm
    return len > (uint64_t)caps->media_y + PRINTER_CAPS_LEN_SLACK;
}

// URF colour spaces that are plain RGB: 1 sRGB, 3 AdobeRGB, 5 device RGB.
// 2 (CIELab) also has three colours and is not.
static int is_rgb(const urf_page_t *pg)
{
    return pg->bits_per_pixel == 24 && pg->num_colors == 3 &&
           (pg->colorspace == 1 || pg->colorspace == 3 || pg->colorspace == 5);
}

int ripjob_run(urf_t *u, const ripjob_cfg_t *cfg, ripjob_stats_t *st)
{
    // Off the stack: its ImageWriter encoder and ink screens are ~3.8 KB, and
    // the rip task has 7 KB of internal RAM for its stack (W-1082 bench: a
    // LaserWriter's job left 372 bytes of it).
    pipe_t *p = big_calloc(1, sizeof *p);
    if (!p) return -1;
    p->cfg = cfg;
    const printer_caps_t *caps = cfg->caps ? cfg->caps : &printer_caps_imagewriter;
    const rip_stage_t *stage = cfg->stage;
    uint32_t dpi_x = caps->rip_dpi_x, dpi_y = caps->rip_dpi_y, max = caps->max_dots;
    const uint32_t dpi_in = dpi_x;      // what a page that names no resolution was drawn at
    // Draft: an ImageWriter's page at half the dots across (ESC n), the rows as they were.
    if (!stage && cfg->quality == IW_Q_DRAFT) { dpi_x /= 2; max /= 2; }

    int pages = 0, rc;

    while ((rc = urf_next_page(u)) == URF_OK) {
        int rgb = is_rgb(&u->page);
        if (!rgb && (u->page.bits_per_pixel != 8 || u->page.num_colors != 1)) {
            say(cfg, "page %d is %u bpp / %u colours (space %u); only 8-bit grayscale "
                     "and 24-bit RGB are supported",
                pages + 1, u->page.bits_per_pixel, u->page.num_colors, u->page.colorspace);
            rc = -1;
            break;
        }
        // With a stage, colour is the stage's to take: four rows a pixel row, or none.
        int colour = rgb && cfg->colour && (!stage || stage->ink_row);

        uint32_t res    = u->page.res_x ? u->page.res_x : dpi_in;
        uint32_t full_w = (uint32_t)((uint64_t)u->page.width * dpi_x / res);

        // SPEC.md 3.5 declares a 0.25in left/right margin to iOS, so the
        // outermost res/4 source pixels per side are white by construction.
        // A page wider than the ImageWriter's 8in / 1152 dots is US Letter
        // (8.5in) arriving at full bleed; crop the margin instead of
        // squashing the whole page down to fit. A printer with no such
        // margin (W-1082) keeps the page's left edge where it is and loses
        // what lies past its widest row: the paper is the page, top-left.
        uint32_t src_w = u->page.width, crop_left = 0, crop_per_side = 0;
        int clipped = 0;
        // A printer with sheets (W-1103) keeps its engine's printable area of the
        // sheet the page's width names: rip_w dots from rip_left, or the page's own
        // width when that is less, so a short page is never padded and a page the
        // engine cannot print wide never reaches it.
        uint32_t limit = max;
        int sheeted = caps->n_media != 0;
        if (sheeted) {
            uint32_t full_h = (uint32_t)((uint64_t)u->page.height * dpi_y / res);
            const printer_media_t *md = pick_media(caps, full_w, full_h);
            uint32_t left = md->rip_left < full_w ? md->rip_left : 0;
            uint32_t keep = md->rip_w < full_w - left ? md->rip_w : full_w - left;
            crop_left = (uint32_t)((uint64_t)left * res / dpi_x);
            src_w = (uint32_t)((uint64_t)keep * res / dpi_x);
            if (src_w > u->page.width - crop_left) src_w = u->page.width - crop_left;
            if (!src_w) src_w = 1;
            crop_per_side = crop_left;
            limit = md->rip_w;
        } else if (max && full_w > max) {
            if (caps->crop_margin) {
                uint32_t shortfall_dst  = full_w - max;
                uint32_t shortfall_src  = (uint32_t)((uint64_t)shortfall_dst * res / dpi_x);
                uint32_t max_per_side   = res / 4;             // 0.25in in source px
                crop_per_side = shortfall_src / 2;
                if (crop_per_side > max_per_side) crop_per_side = max_per_side;
                crop_left = crop_per_side;
                src_w = u->page.width - 2 * crop_per_side;
            } else {
                src_w = (uint32_t)((uint64_t)max * res / dpi_x);
                clipped = 1;
            }
        }

        uint32_t dst_w = (uint32_t)((uint64_t)src_w * dpi_x / res);
        uint32_t dst_h = (uint32_t)((uint64_t)u->page.height * dpi_y / res);

        int still_wide = 0;
        if (limit && dst_w > limit) {
            dst_w = limit;
            still_wide = 1;
        }
        // A sheeted printer's crop is how its pages are meant to go: nothing to say.
        if (!sheeted && clipped) {
            say(cfg, "page %d width %u dots exceeds %u; clipped on the right",
                pages + 1, (unsigned)full_w, (unsigned)max);
        } else if (!sheeted && (crop_per_side || still_wide)) {
            say(cfg, "page %d width %u dots exceeds %u; cropped %u source px per side "
                     "(0.25in margin)%s",
                pages + 1, (unsigned)full_w, (unsigned)max,
                (unsigned)crop_per_side, still_wide ? ", still scaled to fit" : "");
        }
        if (!dst_w || !dst_h) { say(cfg, "empty page"); rc = -1; break; }

        p->dst_w = dst_w;
        p->y     = 0;
        // A roll page has no margin of its own to drop or add to: it starts at the head.
        int roll = on_roll(cfg, caps, &u->page, res);
        int pad  = roll ? 0 : cfg->top_margin / 2;
        p->skip  = !stage && !roll && cfg->top_margin < 0 ? (uint32_t)(-cfg->top_margin / 2) : 0;
        p->room  = roll ? (uint32_t)((uint64_t)caps->roll->len_max * dpi_y / 2540) : UINT32_MAX;
        p->spilled = 0;
        if (st) { st->dst_w = dst_w; st->dst_h = dst_h; st->crop_per_side = crop_per_side; }

        if (cfg->page && cfg->page(cfg->page_ctx, pages, dst_w, dst_h)) {
            say(cfg, "page %d refused by the caller", pages + 1);
            rc = -1;
            break;
        }
        if (stage && stage->page_begin(stage->ctx, pages, dst_w, dst_h)) {
            say(cfg, "page %d refused by the output stage", pages + 1);
            rc = -1;
            break;
        }

        /* From here on, every failure jumps to page_cleanup instead of
         * breaking directly, so nothing allocated for this page is ever
         * leaked and ht_free/rs_free only run on state that was actually
         * initialised. */
        int  ht_ready = 0, inks_ready = 0, rs_ready = 0, again = 0;
        rs_t rs;

        if (colour) {
            if (!stage) {
                p->iwc = big_calloc(1, sizeof *p->iwc);
                if (!p->iwc) { rc = -1; goto page_cleanup; }
            }
            for (int i = 0; i < IW_INKS; i++)
                if (!(p->ibits[i] = big_calloc((dst_w + 7) / 8, 1))) { rc = -1; goto page_cleanup; }
            if (ink_screens_init(&p->inks, cfg->dither, cfg->gain, dst_w)) {
                rc = -1; goto page_cleanup;
            }
            inks_ready = 1;
            if (cfg->tone) ink_screens_set_tone(&p->inks, cfg->tone);
            ink_screens_set_inkjet(&p->inks, cfg->inkjet);
            if (cfg->dither == HT_APPLE)
                for (int i = 0; i < IW_INKS; i++) apple_page_start(&p->inks.ht[i]);
            if (!stage) {
                iwc_init(p->iwc, dst_w, cfg->out, cfg->out_ctx);
                iwc_set_quality(p->iwc, (iw_quality_t)cfg->quality);
                iwc_set_dark(p->iwc, cfg->dark);
                iwc_begin_page(p->iwc);
                // The margin's blank rows: ibits are still all zeros here.
                for (int r = 0; r < pad; r++)
                    iwc_row(p->iwc, (const uint8_t *const *)p->ibits);
            }
            if (rs_init_n(&rs, src_w, u->page.height, dst_w, dst_h, 3, on_rgb_row, p)) {
                rc = -1; goto page_cleanup;
            }
            // W-1178: text and lines on a colour page, last and from PSRAM only as on a gray
            // one: its gray decides, its RGB rows held meanwhile.
            if (cfg->lineart) {
                p->la_rgb = big_malloc_only((size_t)(LA_DELAY + 1) * dst_w * 3);
                p->la_gray = big_malloc_only(dst_w);
                if (!p->la_rgb || !p->la_gray || la_init(&p->la, dst_w)) {
                    free(p->la_rgb);
                    free(p->la_gray);
                    p->la_rgb = p->la_gray = NULL;
                    say(cfg, "page %d: no memory for crisp text and lines: printed without",
                        pages + 1);
                } else {
                    if (cfg->lineart_light) p->la.light = cfg->lineart_light;
                    la_page(&p->la);
                    p->la_on = 1;
                    p->la_in = p->la_out = 0;
                }
            }
        } else {
            p->bits = big_calloc((dst_w + 7) / 8, 1);
            if (!p->bits) { rc = -1; goto page_cleanup; }
            if (rgb && !(p->gray = big_malloc(src_w))) { rc = -1; goto page_cleanup; }

            if (ht_init(&p->ht, cfg->dither, dst_w)) { rc = -1; goto page_cleanup; }
            ht_ready = 1;
            ht_set_gain(&p->ht, cfg->gain);
            if (cfg->tone) ht_set_tone(&p->ht, cfg->tone);
            if (cfg->dither == HT_APPLE) {
                // One plane of gray is the black ink's: its placement, not the colour inks'.
                ink_screen_phase(&p->ht, IW_BLACK);
                apple_page_start(&p->ht);
            }
            if (!stage) {
                iw_init(&p->iw, dst_w, cfg->out, cfg->out_ctx);
                iw_set_quality(&p->iw, (iw_quality_t)cfg->quality);
                iw_set_dark(&p->iw, cfg->dark);
                iw_begin_page(&p->iw);
                for (int r = 0; r < pad; r++) iw_row(&p->iw, p->bits);   // still zeros
            }

            if (rs_init(&rs, src_w, u->page.height, dst_w, dst_h, on_row, p)) {
                rc = -1; goto page_cleanup;
            }
            // W-1174: the text and lines last, once all the page needs is had, and only from
            // PSRAM (lineart.h): no room for them costs the page its crisp edges, not the page.
            if (cfg->lineart && la_init(&p->la, dst_w))
                say(cfg, "page %d: no memory for crisp text and lines (%u bytes): printed without",
                    pages + 1, (unsigned)la_bytes(dst_w));
            else if (cfg->lineart) {
                if (cfg->lineart_light) p->la.light = cfg->lineart_light;
                la_page(&p->la);
                p->la_on = 1;
            }
        }
        rs_ready = 1;

        {
            const uint8_t *row;
            int r;
            p->t_read = p->t_scale = p->t_screen = p->t_second = p->t_out = p->t_emit = 0;
            p->t_line = 0;
            uint32_t page_t0 = clk(p), t0 = page_t0, t1, t2;
            // One byte per pixel for gray and three for RGB, so the crop is
            // that many bytes per pixel in.
            while ((r = urf_next_row(u, &row)) == URF_OK) {
                t1 = clk(p);
                p->t_read += t1 - t0;
                uint32_t emitted = p->t_emit;
                if (!rgb) {
                    rs_push(&rs, row + crop_left);
                } else if (colour) {
                    rs_push(&rs, row + crop_left * 3);
                } else {
                    ink_gray(row + crop_left * 3, src_w, p->gray);
                    rs_push(&rs, p->gray);
                }
                t2 = clk(p);
                p->t_scale += (t2 - t1) - (p->t_emit - emitted);
                t0 = t2;
            }
            t1 = clk(p);
            p->t_read += t1 - t0;
            if (r >= 0 && p->la_on) {
                la_end(p, dst_w);
                t1 = clk(p);
            }
            t0 = t1;
            if (r < 0) {
                say(cfg, "page %d incomplete, stream is truncated", pages + 1);
                rc = r;
            } else if (stage) {
                int e = stage->page_end(stage->ctx);
                if (e == RIP_PAGE_AGAIN && cfg->again && !cfg->again(cfg->again_ctx)) {
                    again = 1;
                } else if (e) {
                    say(cfg, "page %d: the output stage failed", pages + 1);
                    rc = -1;
                }
            } else if (colour) {
                iwc_end_page(p->iwc);
            } else {
                iw_end_page(&p->iw);
            }
            if (p->spilled)
                say(cfg, "page %d is longer than the roll's %u rows: the rest was dropped",
                    pages + 1, (unsigned)((uint64_t)caps->roll->len_max * dpi_y / 2540));
            if (cfg->clock_us && r >= 0) {
                t1 = clk(p);
                uint32_t end = t1 - t0;
                say(cfg, "page %d: %u ms: read %u, scale %u, screen %u, second screen %u, "
                         "out %u, end %u, lines %u", pages + 1, (unsigned)((t1 - page_t0) / 1000),
                    (unsigned)(p->t_read / 1000), (unsigned)(p->t_scale / 1000),
                    (unsigned)(p->t_screen / 1000), (unsigned)(p->t_second / 1000),
                    (unsigned)(p->t_out / 1000), (unsigned)(end / 1000),
                    (unsigned)(p->t_line / 1000));
            }
            // W-1141: the page's last byte has left the rip.
            if (rc >= 0 && !again && cfg->page_done) cfg->page_done(cfg->page_ctx, pages + 1);
        }

page_cleanup:
        if (rs_ready) rs_free(&rs);
        if (ht_ready) ht_free(&p->ht);
        if (p->la_on) la_free(&p->la);
        p->la_on = 0;
        free(p->la_rgb);
        free(p->la_gray);
        p->la_rgb = p->la_gray = NULL;
        free(p->bits);
        p->bits = NULL;
        free(p->gray);
        p->gray = NULL;
        // A colour setup that failed part way: free() takes NULL, and the
        // screens free only once made (ink_screens_init cleans up itself).
        if (inks_ready) ink_screens_free(&p->inks);
        for (int i = 0; i < IW_INKS; i++) {
            free(p->ibits[i]);
            p->ibits[i] = NULL;
        }
        free(p->iwc);
        p->iwc = NULL;

        if (again) {
            say(cfg, "page %d: read again, for its other screen", pages + 1);
            u->pages_seen--;
            continue;
        }
        pages++;
        if (rc < 0) break;
    }

    free(p);
    if (st) st->pages = pages;
    return rc < 0 ? rc : 0;
}
