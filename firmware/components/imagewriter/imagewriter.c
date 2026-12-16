// SPDX-License-Identifier: GPL-3.0-or-later
#include "imagewriter.h"
#include <string.h>

void iw_transpose(const uint8_t *rows[8], uint8_t *cols, uint32_t width_dots)
{
    memset(cols, 0, width_dots);
    for (uint32_t r = 0; r < 8; r++) {
        const uint8_t *src = rows[r];
        if (!src) continue;
        for (uint32_t x = 0; x < width_dots; x++)
            if (src[x >> 3] & (0x80 >> (x & 7)))
                cols[x] |= (uint8_t)(1u << r);   // r == 0 is the top pin
    }
}

void iw_init(iw_t *w, uint32_t width_dots, iw_out_fn out, void *ctx)
{
    memset(w, 0, sizeof *w);
    w->width_dots = width_dots > IW_MAX_DOTS ? IW_MAX_DOTS : width_dots;
    w->out = out;
    w->ctx = ctx;
}

// A page's first bytes: reset, the dots an inch across, the line feed. `half`: the head steps
// half a strip (Best, and Darkness at any quality).
static void page_init(iw_out_fn out, void *ctx, int quality, int half)
{
    uint8_t init[] = { 0x1B, 'c', 0x1B, 'p', 0x1B, 'T', '1', '6' };
    if (quality == IW_Q_DRAFT) init[3] = 'n';                       // 72 dots an inch
    if (half) { init[6] = '0'; init[7] = '8'; }
    out(ctx, init, sizeof init);
}

// Woven pass k holds rows 4k to 4k+7 and keeps the dots where column + row + k is even: a
// row's two passes are k and k+1, so between them they print every dot once. The first pass
// prints its top four rows whole; no pass comes before it.
static void weave_mask(uint8_t *cols, uint32_t width_dots, uint32_t pass)
{
    uint8_t keep[2] = { 0, 0 };              // by column parity: the pins to keep
    for (uint32_t i = 0; i < 8; i++) {
        if (!pass && i < 4) { keep[0] |= (uint8_t)(1u << i); keep[1] |= (uint8_t)(1u << i); }
        else keep[i & 1] |= (uint8_t)(1u << i);   // 4k + i + k is even when i + k is
    }
    for (uint32_t x = 0; x < width_dots; x++) cols[x] &= keep[(x + pass) & 1];
}

// The first pass's top four rows, struck by no pass before it: what a dark page prints again.
static void top_rows(uint8_t *cols, uint32_t width_dots)
{
    for (uint32_t x = 0; x < width_dots; x++) cols[x] &= 0x0F;
}

// One pass: n columns, and the CR that leaves the head over the same rows.
static void send_pass(iw_out_fn out, void *ctx, const uint8_t *cols, uint32_t n)
{
    const uint8_t hdr[6] = { 0x1B, 'G',
                             (uint8_t)('0' + (n / 1000) % 10), (uint8_t)('0' + (n / 100) % 10),
                             (uint8_t)('0' + (n / 10) % 10),   (uint8_t)('0' + n % 10) };
    static const uint8_t cr[] = { '\r' };
    out(ctx, hdr, sizeof hdr);
    out(ctx, cols, n);
    out(ctx, cr, sizeof cr);
}

void iw_set_quality(iw_t *w, iw_quality_t q) { w->quality = q; }

void iw_set_dark(iw_t *w, int on) { w->dark = !!on; }

iw_quality_t iw_quality_of_ipp(int ipp_quality)
{
    return ipp_quality == 3 ? IW_Q_DRAFT : ipp_quality == 5 ? IW_Q_BEST : IW_Q_NORMAL;
}

void iw_begin_page(iw_t *w)
{
    page_init(w->out, w->ctx, w->quality, w->quality == IW_Q_BEST || w->dark);
    w->pass    = 0;
    w->nrows   = 0;
    w->held_lf = 0;
}

static void flush(iw_t *w)
{
    const uint8_t *rows[8];
    for (uint32_t i = 0; i < 8; i++)
        rows[i] = i < w->nrows ? w->rows[i] : NULL;   // pad short strips blank

    iw_transpose(rows, w->cols, w->width_dots);
    int half = w->quality == IW_Q_BEST || w->dark, first = half && !w->pass;
    if (half) {
        // The bottom four rows are the next pass's top four.
        if (!w->dark) weave_mask(w->cols, w->width_dots, w->pass);
        w->pass++;
        memcpy(w->rows[0], w->rows[4], 4 * sizeof w->rows[0]);
    }
    uint32_t left = half && w->nrows > 4 ? w->nrows - 4 : 0;

    // The LF that separates this strip from the next is held back until a
    // strip below it prints: emit the LFs owed so far now, immediately
    // before this strip's header, rather than after each strip's own CR.
    // That way the page's last strip never gets one -- at 8/72in per line
    // feed, an LF after the final strip pushes 1/9in into the next form
    // before the form feed fires, ejecting a blank sheet -- and a blank
    // strip is only its LF, not 1152 zeros at 9600 baud (a white page fed at
    // a line a second).
    uint32_t n = w->width_dots;                        // one byte per column
    int blank = 1;
    for (uint32_t x = 0; x < n && blank; x++) blank = !w->cols[x];
    w->nrows = left;
    if (blank) {
        w->held_lf++;
        return;
    }
    static const uint8_t lf[] = { '\n' };
    for (; w->held_lf; w->held_lf--) w->out(w->ctx, lf, sizeof lf);

    send_pass(w->out, w->ctx, w->cols, n);
    if (w->dark && first) {
        top_rows(w->cols, n);
        blank = 1;
        for (uint32_t x = 0; x < n && blank; x++) blank = !w->cols[x];
        if (!blank) send_pass(w->out, w->ctx, w->cols, n);
    }
    w->held_lf = 1;
}

void iw_row(iw_t *w, const uint8_t *bits)
{
    memcpy(w->rows[w->nrows], bits, (w->width_dots + 7) / 8);
    if (++w->nrows == 8) flush(w);
}

void iw_end_page(iw_t *w)
{
    // Half a strip a step: the rows held are owed their second pass, and a part strip below them
    // its first.
    while (w->nrows) flush(w);
    // The widely reported "you have to press Select to make it print" is
    // almost always a missing form feed, not a hardware fault.
    static const uint8_t ff[] = { 0x0C };
    w->out(w->ctx, ff, sizeof ff);
}

static const char k_ink_digit[IW_INKS] = { '1', '2', '3', '0' };

void iwc_init(iwc_t *w, uint32_t width_dots, iw_out_fn out, void *ctx)
{
    memset(w, 0, sizeof *w);
    w->width_dots = width_dots > IW_MAX_DOTS ? IW_MAX_DOTS : width_dots;
    w->out = out;
    w->ctx = ctx;
    w->ink = -1;
}

void iwc_set_quality(iwc_t *w, iw_quality_t q) { w->quality = q; }

void iwc_set_dark(iwc_t *w, int on) { w->dark = !!on; }

void iwc_begin_page(iwc_t *w)
{
    page_init(w->out, w->ctx, w->quality, w->quality == IW_Q_BEST || w->dark);
    w->pass    = 0;
    w->nrows   = 0;
    w->held_lf = 0;
    w->ink     = -1;     // ESC c selects black, but only once it has run
}

static void select_ink(iwc_t *w, int ink)
{
    if (w->ink == ink) return;
    const uint8_t sel[3] = { 0x1B, 'K', (uint8_t)k_ink_digit[ink] };
    w->out(w->ctx, sel, sizeof sel);
    w->ink = ink;
}

static void flush_colour(iwc_t *w)
{
    static const uint8_t lf[] = { '\n' };
    int best = w->quality == IW_Q_BEST, half = best || w->dark;
    for (int ink = 0; ink < IW_INKS; ink++) {
        // Darkness strikes black in every pass. The other inks print once: woven at Best, else
        // whole, a strip every second step.
        int dark = w->dark && ink == IW_BLACK;
        if (half && !best && !dark && (w->pass & 1)) continue;
        const uint8_t *rows[8];
        for (uint32_t i = 0; i < 8; i++)
            rows[i] = i < w->nrows ? w->rows[ink][i] : NULL;
        iw_transpose(rows, w->cols, w->width_dots);
        if (best && !dark) weave_mask(w->cols, w->width_dots, w->pass);

        uint32_t n = w->width_dots;
        while (n && !w->cols[n - 1]) n--;
        if (!n) continue;

        for (; w->held_lf; w->held_lf--) w->out(w->ctx, lf, sizeof lf);
        select_ink(w, ink);
        send_pass(w->out, w->ctx, w->cols, n);
        if (!dark || w->pass) continue;
        top_rows(w->cols, n);
        while (n && !w->cols[n - 1]) n--;
        if (n) send_pass(w->out, w->ctx, w->cols, n);
    }
    // This strip's own LF, owed to whatever prints next; never sent after a
    // page's last strip (see flush above).
    w->held_lf++;
    if (!half) { w->nrows = 0; return; }
    // The bottom four rows are the next pass's top four.
    w->pass++;
    for (int ink = 0; ink < IW_INKS; ink++)
        memcpy(w->rows[ink][0], w->rows[ink][4], 4 * sizeof w->rows[ink][0]);
    w->nrows = w->nrows > 4 ? w->nrows - 4 : 0;
}

void iwc_row(iwc_t *w, const uint8_t *const bits[IW_INKS])
{
    for (int ink = 0; ink < IW_INKS; ink++)
        memcpy(w->rows[ink][w->nrows], bits[ink], (w->width_dots + 7) / 8);
    if (++w->nrows == 8) flush_colour(w);
}

void iwc_end_page(iwc_t *w)
{
    // Half a strip a step: the rows held are owed their second pass, and a part strip below them
    // its first.
    while (w->nrows) flush_colour(w);
    if (w->ink >= 0 && w->ink != IW_BLACK) select_ink(w, IW_BLACK);
    static const uint8_t ff[] = { 0x0C };
    w->out(w->ctx, ff, sizeof ff);
}

void iw_resync(iw_out_fn out, void *ctx)
{
    static const uint8_t nuls[128];
    for (uint32_t left = IW_RESYNC_NULS; left; ) {
        uint32_t n = left < sizeof nuls ? left : sizeof nuls;
        out(ctx, nuls, n);
        left -= n;
    }
    static const uint8_t can[] = { '.', 0x18 };   // end a tab list; CTRL-X: cancel current line
    out(ctx, can, sizeof can);
}

static int is_digit(uint8_t c) { return c >= '0' && c <= '9'; }

iw_self_id_t iw_self_id(const uint8_t *reply, size_t n)
{
    for (size_t i = 0; i + 3 <= n; i++) {
        uint8_t c[4] = { 0 };
        for (size_t k = 0; k < 4 && i + k < n; k++) c[k] = reply[i + k] & 0x7F;
        size_t w;   // just past the width
        iw_model_t m;
        if (c[0] == 'I' && c[1] == 'W' && is_digit(c[2]) && is_digit(c[3])) { w = i + 4; m = IW_MODEL_II; }
        else if (c[0] == 'L' && c[1] == 'Q' && is_digit(c[2]))               { w = i + 3; m = IW_MODEL_LQ; }
        else continue;
        // C goes straight after the width, ahead of F: a C anywhere else is
        // line noise read out after the reply, not a colour ribbon.
        return (iw_self_id_t){ m, w < n && (reply[w] & 0x7F) == 'C' ? IW_RIBBON_COLOUR
                                                                   : IW_RIBBON_BLACK };
    }
    return (iw_self_id_t){ IW_MODEL_NONE, IW_RIBBON_UNKNOWN };
}

int iw_self_id_odd(const uint8_t *reply, size_t n)
{
    if (iw_self_id(reply, n).model != IW_MODEL_NONE) return 0;
    while (n && (reply[n - 1] & 0x7F) < 0x20) n--;            // the CR or LF that ends it
    int letters = 0;
    for (size_t i = 0; i < n; i++) {
        uint8_t c = reply[i] & 0x7F, next = i + 1 < n ? reply[i + 1] & 0x7F : 0;
        if (c < 0x20 || c == 0x7F || (c == 'I' && next == 'W')) return 0;
        letters += (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
    }
    return n >= 3 && letters >= 2;
}

iw_ribbon_t iw_self_id_ribbon(const uint8_t *reply, size_t n)
{
    return iw_self_id(reply, n).ribbon;
}

void iw_link_job_start(iw_link_t *l)
{
    l->started  = 0;
    l->ff_asked = 0;
}

int iw_link_need_resync(iw_link_t *l)
{
    if (l->started) return 0;
    l->started = 1;
    int need = l->dirty;
    l->dirty = 1;          // in flight: a cut from here on leaves it mid-command
    return need;
}

int iw_link_need_ff(iw_link_t *l)
{
    if (l->ff_asked) return 0;
    l->ff_asked = 1;
    int need = l->off_tof;
    l->off_tof = 1;        // in flight: until it ends clean the paper is wherever it stops
    return need;
}

int iw_link_lead(iw_link_t *l)
{
    int lead = iw_link_need_resync(l) ? IW_LEAD_RESYNC : 0;
    return iw_link_need_ff(l) ? lead | IW_LEAD_FF : lead;
}

void iw_lead(int lead, iw_out_fn out, void *ctx)
{
    static const uint8_t ff[] = { 0x0C };
    if (lead & IW_LEAD_RESYNC) iw_resync(out, ctx);
    if (lead & IW_LEAD_FF)     out(ctx, ff, sizeof ff);      // in text mode, after the resync
}

void iw_link_job_end(iw_link_t *l, int clean)
{
    iw_link_job_end_at(l, clean, clean);
}

void iw_link_job_end_at(iw_link_t *l, int clean, int at_tof)
{
    // A job that sent nothing moved nothing.
    if (l->started) {
        if (clean) l->dirty = 0;
        l->off_tof = !(clean && at_tof);
    }
    if (l->repowered) l->off_tof = 0;
    l->repowered = 0;
    l->started   = 0;
    l->ff_asked  = 0;
}

void iw_link_power_lost(iw_link_t *l)
{
    if (l->ff_asked) l->repowered = 1;   // this job's answer is given: its end settles it
    else             l->off_tof = 0;
}

void iw_link_resynced(iw_link_t *l)
{
    l->dirty = 0;
}

enum { SC_TEXT = 0, SC_ESC, SC_DIGITS, SC_SKIP, SC_LIST, SC_KEY, SC_WIDTH, SC_FEED };

#define PAGE_11IN 1584

void iw_scan_init(iw_scan_t *s)
{
    memset(s, 0, sizeof *s);
    s->spacing = 24;            // six lines an inch
    s->page    = PAGE_11IN;
}

static void feed(iw_scan_t *s, uint32_t lines)
{
    int32_t d = (int32_t)(lines * s->spacing);
    s->moved += s->reverse ? -d : d;
}

static void scan_byte(iw_scan_t *s, uint8_t b)
{
    switch (s->state) {
    case SC_TEXT:
        if (b == 0x1B) s->state = SC_ESC;
        else if (b == 0x1F) s->state = SC_FEED;                 // CTRL-_ n
        else if (b == '\n') feed(s, 1);
        else if (b == 0x0C) s->moved = 0;
        return;
    case SC_FEED:                              // n lines: '1'-'9', ':'-'?' are 1-15
        if (b > '0' && b <= '?') feed(s, (uint32_t)(b - '0'));
        s->state = SC_TEXT;
        return;
    case SC_ESC:
        s->cmd = b;
        s->num = 0;
        s->after = SC_TEXT;
        switch (b) {
        case 'A': s->spacing = 24; s->state = SC_TEXT; return;
        case 'B': s->spacing = 18; s->state = SC_TEXT; return;
        case 'r': s->reverse = 1;  s->state = SC_TEXT; return;
        case 'f': s->reverse = 0;  s->state = SC_TEXT; return;
        case 'v': s->moved = 0;    s->state = SC_TEXT; return;   // top of form, here
        case 'c':                                               // leaves top of form be
            s->spacing = 24; s->reverse = 0; s->page = PAGE_11IN;
            s->state = SC_TEXT;
            return;
        case 'G': case 'S': case 'V': case 'H': case 'F':
            s->state = SC_DIGITS; s->digits = 4; return;
        case 'g': case 'L': case 'u': case 'R':
            s->state = SC_DIGITS; s->digits = 3; return;
        case 'T':
            s->state = SC_DIGITS; s->digits = 2; return;
        case 'Z': case 'D':
            s->state = SC_SKIP; s->left = 2; return;
        case 'a': case 's': case 'l': case 'K':
            s->state = SC_SKIP; s->left = 1; return;
        case '(': case ')':
            s->state = SC_LIST; return;
        case 'I':
            s->state = SC_KEY; return;
        default:
            s->state = SC_TEXT; return;
        }
    case SC_DIGITS:
        s->num = s->num * 10 + (b >= '0' && b <= '9' ? (uint32_t)(b - '0') : 0);
        if (--s->digits) return;
        switch (s->cmd) {
        case 'G': case 'S': s->left = s->num;     break;
        case 'g':           s->left = s->num * 8; break;
        case 'V': case 'R': s->left = 1;          break;
        case 'T': s->spacing = (uint16_t)s->num; s->left = 0; break;
        case 'H': s->page    = (uint16_t)s->num; s->left = 0; break;
        default:            s->left = 0;          break;
        }
        s->state = s->left ? SC_SKIP : SC_TEXT;
        return;
    case SC_SKIP:
        if (!--s->left) s->state = s->after;
        return;
    case SC_LIST:
        if (b == '.') s->state = SC_TEXT;
        return;
    case SC_KEY:                               // a character to define, or CTRL-D
        s->state = b == 0x04 ? SC_TEXT : SC_WIDTH;
        return;
    case SC_WIDTH: {                           // its data bytes: A-P or a-p is 1-16
        uint32_t w = (b >= 'A' && b <= 'P') ? (uint32_t)(b - 'A' + 1)
                   : (b >= 'a' && b <= 'p') ? (uint32_t)(b - 'a' + 1) : 0;
        if (w) { s->state = SC_SKIP; s->left = w; s->after = SC_KEY; }
        else   s->state = SC_KEY;
        return;
    }
    }
}

void iw_scan(iw_scan_t *s, const uint8_t *buf, size_t n)
{
    // A graphics payload is most of a stream: skip it whole.
    while (n) {
        if (s->state == SC_SKIP && s->left > 1) {
            size_t k = s->left - 1 < n ? s->left - 1 : n;
            s->left -= (uint32_t)k;
            buf += k;
            n -= k;
            continue;
        }
        scan_byte(s, *buf++);
        n--;
    }
}

int iw_scan_between(const iw_scan_t *s)
{
    return s->state == SC_TEXT;
}

int iw_scan_at_tof(const iw_scan_t *s)
{
    if (!s->page) return s->moved == 0;
    return s->moved % (int32_t)s->page == 0;
}
