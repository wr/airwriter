// SPDX-License-Identifier: GPL-3.0-or-later
#include "ipp_attrs.h"
#include <stdio.h>
#include <string.h>

static const char *const k_ipp_versions[]  = { "1.1", "2.0" };
static const char *const k_charset[]       = { "utf-8" };
static const char *const k_language[]      = { "en-us" };
static const char *const k_doc_formats[]   = { "image/urf", "application/octet-stream" };
static const char *const k_compression[]   = { "none" };
static const char *const k_media_source[]  = { "main" };
static const char *const k_media_type[]    = { "stationery" };
static const char *const k_sides[]         = { "one-sided" };
static const char *const k_color_modes[]   = { "monochrome" };
static const char *const k_color_modes_colour[] = { "monochrome", "color" };
static const char *const k_output_bin[]    = { "face-up" };
static const char *const k_uri_auth[]      = { "none" };
static const char *const k_uri_security[]  = { "none" };
static const char *const k_features[]      = { "ipp-everywhere" };
static const char *const k_which_jobs[]    = { "completed", "not-completed" };

static const char *const k_job_creation[] = {
    "copies", "media", "media-col", "print-color-mode", "print-quality",
    "printer-resolution", "sides", "job-name"
};

// Print-Job only, no Create-Job / Send-Document: with those two advertised
// the iPhone held every job at "Waiting" and never submitted it, re-polling
// Get-Printer-Attributes instead (W-1040 bench, 2026-10-15). Print-Job needs
// neither: iOS and macOS find the job with Get-Jobs while it uploads.
static const int32_t k_operations[] = {
    IPP_OP_PRINT_JOB, IPP_OP_VALIDATE_JOB, IPP_OP_CANCEL_JOB,
    IPP_OP_GET_JOB_ATTRIBUTES, IPP_OP_GET_JOBS, IPP_OP_GET_PRINTER_ATTRIBUTES
};

// 3 draft, 4 normal, 5 high. An ImageWriter prints each its own way, up to the
// quality its page allows (imagewriter.h iw_quality_for_job); every other printer
// has one mode, so all three map to the same output. iOS wants the choice to exist.
static const int32_t k_qualities[] = { 3, 4, 5 };
static const int32_t k_finishings[] = { 3 };   // 'none'

#define NELEM(a) (sizeof (a) / sizeof (a)[0])

// The sheet sizes a printer lists (W-1103): its media list, or for a printer
// with none (the ImageWriter, a LaserWriter) the one sheet the scalar fields name.
static size_t n_sheets(const printer_caps_t *c) { return c->n_media ? c->n_media : 1; }

static printer_media_t sheet(const printer_caps_t *c, size_t i)
{
    if (c->n_media) return c->media_list[i];
    printer_media_t m = {
        .media = c->media, .x = c->media_x, .y = c->media_y,
        .margin_l = c->margin_l, .margin_r = c->margin_r,
        .margin_t = c->margin_t, .margin_b = c->margin_b,
    };
    return m;
}

// media-col is how IPP Everywhere carries a sheet size together with the
// margins that apply to it. iOS lays out against these, so they have to agree
// with the flat media-*-margin-supported values below. Margins and sizes are
// the printer's caps (printer_caps.h; the ImageWriter's say why its are what
// they are). The first value of an attribute carries its name; with `first`
// clear this is a later value of the same attribute.
// W-1173: a `y_max` past m->y makes the length a range, m->y to y_max: the roll's.
static void write_media_col(ipp_enc_t *e, const char *name, const printer_media_t *m,
                            int32_t y_max, int first)
{
    ipp_col_begin(e, first ? name : NULL);

    ipp_col_member(e, "media-size");
    ipp_col_begin(e, NULL);                  // nested collection, no name
    ipp_col_member(e, "x-dimension");
    ipp_addl_int(e, IPP_TAG_INTEGER, m->x);
    ipp_col_member(e, "y-dimension");
    if (y_max > m->y) ipp_attr_range(e, "", m->y, y_max);   // nameless: the member's value
    else              ipp_addl_int(e, IPP_TAG_INTEGER, m->y);
    ipp_col_end(e);

    ipp_col_member(e, "media-bottom-margin");
    ipp_addl_int(e, IPP_TAG_INTEGER, m->margin_b);
    ipp_col_member(e, "media-top-margin");
    ipp_addl_int(e, IPP_TAG_INTEGER, m->margin_t);
    ipp_col_member(e, "media-left-margin");
    ipp_addl_int(e, IPP_TAG_INTEGER, m->margin_l);
    ipp_col_member(e, "media-right-margin");
    ipp_addl_int(e, IPP_TAG_INTEGER, m->margin_r);

    ipp_col_member(e, "media-source");
    ipp_addl_str(e, IPP_TAG_KEYWORD, "main");
    ipp_col_member(e, "media-type");
    ipp_addl_str(e, IPP_TAG_KEYWORD, "stationery");

    ipp_col_end(e);
}

// W-1173: the roll as a sheet whose length is its shortest, for the lists below; its longest
// is c->roll->len_max.
static printer_media_t roll_sheet(const printer_caps_t *c)
{
    const printer_roll_t *r = c->roll;
    printer_media_t m = {
        .media = r->ready_kw, .x = r->x, .y = r->len_min,
        .margin_l = r->margin_l, .margin_r = r->margin_r, .margin_t = 0, .margin_b = 0,
    };
    return m;
}

// Every sheet, then the roll, as a media-col value of `name`; the default's alone when `all`
// is clear.
static void write_media_cols(ipp_enc_t *e, const char *name, const printer_caps_t *c, int all)
{
    size_t n = all ? n_sheets(c) : 1;
    for (size_t i = 0; i < n; i++) {
        printer_media_t m = sheet(c, i);
        write_media_col(e, name, &m, 0, i == 0);
    }
    if (all && c->roll) {
        printer_media_t m = roll_sheet(c);
        write_media_col(e, name, &m, c->roll->len_max, 0);
    }
}

// The sheets' media keywords as the values of `name`, then the roll's: its least and
// greatest sizes for media-supported (`ready` clear), the one loaded for media-ready.
static void write_media_names(ipp_enc_t *e, const char *name, const printer_caps_t *c, int ready)
{
    for (size_t i = 0; i < n_sheets(c); i++) {
        printer_media_t m = sheet(c, i);
        if (i == 0) ipp_attr_str(e, IPP_TAG_KEYWORD, name, m.media);
        else        ipp_addl_str(e, IPP_TAG_KEYWORD, m.media);
    }
    if (!c->roll) return;
    if (ready) {
        ipp_addl_str(e, IPP_TAG_KEYWORD, c->roll->ready_kw);
    } else {
        ipp_addl_str(e, IPP_TAG_KEYWORD, c->roll->min_kw);
        ipp_addl_str(e, IPP_TAG_KEYWORD, c->roll->max_kw);
    }
}

// The distinct values of one margin over the sheets and the roll, in the order first met.
// `which` picks the margin: 'l', 'r', 't' or 'b'.
static void write_margins(ipp_enc_t *e, const char *name, const printer_caps_t *c, char which)
{
    int32_t seen[8];
    size_t n = 0, sheets = n_sheets(c) + (c->roll ? 1 : 0);
    for (size_t i = 0; i < sheets && n < sizeof seen / sizeof seen[0]; i++) {
        printer_media_t m = i < n_sheets(c) ? sheet(c, i) : roll_sheet(c);
        int32_t v = which == 'l' ? m.margin_l : which == 'r' ? m.margin_r
                  : which == 't' ? m.margin_t : m.margin_b;
        size_t k = 0;
        while (k < n && seen[k] != v) k++;
        if (k == n) seen[n++] = v;
    }
    ipp_attr_ints(e, IPP_TAG_INTEGER, name, seen, n);
}

void ipp_write_op_attrs(ipp_enc_t *e)
{
    ipp_group(e, IPP_TAG_OPERATION);
    ipp_attr_str(e, IPP_TAG_CHARSET,  "attributes-charset",          "utf-8");
    ipp_attr_str(e, IPP_TAG_LANGUAGE, "attributes-natural-language", "en-us");
}

int ipp_names_has(const ipp_names_t *names, const char *name)
{
    if (!names || !names->n) return 0;
    size_t want = strlen(name), pos = 0;
    while (pos + 3 <= names->len) {
        size_t nlen = (size_t)((names->p[pos + 1] << 8) | names->p[pos + 2]);
        pos += 3 + nlen;                       // tag, name-length, name
        if (pos + 2 > names->len) break;
        size_t vlen = (size_t)((names->p[pos] << 8) | names->p[pos + 1]);
        pos += 2;
        if (pos + vlen > names->len) break;
        if (vlen == want && memcmp(names->p + pos, name, want) == 0) return 1;
        pos += vlen;
    }
    return 0;
}

// Which requested-attributes group an attribute answers to (RFC 8011 5.2 and
// 5.4). EXPLICIT is sent only when named.
enum { PD, JT, EXPLICIT };

typedef struct {
    ipp_enc_t         *e;
    const ipp_names_t *req;      // NULL: no list, everything but EXPLICIT
    int                pd, jt;   // the list names 'all' or the group
    int                opened;   // printer-attributes delimiter written
} sel_t;

static int want(sel_t *s, const char *name, int group)
{
    int yes = !s->req ? group != EXPLICIT
            : ipp_names_has(s->req, name) || (group == PD && s->pd)
                                          || (group == JT && s->jt);
    if (yes && !s->opened) {
        ipp_group(s->e, IPP_TAG_PRINTER);
        s->opened = 1;
    }
    return yes;
}

// A Mac's Supply Levels panel (W-1137): one row for each marker-names value, in the colour
// and to the level at the same place in the other lists. Colours run together make stripes.
// Only what is in the printer goes here: any bar in that panel reads as how much is left.
// macOS warns at or below a row's low level and always at 0, and forces names to title case.
#define MARKERS_MAX  4              // a colour cartridge's inks
#define SUPPLY_LOW   10
#define INK_BLACK    "#1C1C1E"
#define INK_CYAN     "#0A84C6"
#define INK_MAGENTA  "#D6187F"
#define INK_YELLOW   "#FFCC00"

typedef struct {
    const char *names[MARKERS_MAX], *colours[MARKERS_MAX], *types[MARKERS_MAX];
    int32_t     levels[MARKERS_MAX], lows[MARKERS_MAX], highs[MARKERS_MAX];
    size_t      n;
} markers_t;

static void add_row(markers_t *m, const char *name, const char *colour, const char *type,
                    int32_t level, int32_t low)
{
    if (m->n == MARKERS_MAX) return;
    m->names[m->n] = name;
    m->colours[m->n] = colour;
    m->types[m->n] = type;
    m->levels[m->n] = level;
    m->lows[m->n] = low;
    m->highs[m->n] = 100;
    m->n++;
}

// "Toner, 10,291 Pages Printed", or "Toner" with no count from its printer.
#define TONER_NAME_MAX 36           // the longest count is 13 characters with its commas
static void toner_name(char out[TONER_NAME_MAX], int32_t pages)
{
    if (pages <= 0) {
        strcpy(out, "Toner");
        return;
    }
    char digits[12];
    int d = snprintf(digits, sizeof digits, "%ld", (long)pages);
    size_t o = (size_t)snprintf(out, TONER_NAME_MAX, "Toner, ");
    for (int i = 0; i < d; i++) {
        out[o++] = digits[i];
        if (i != d - 1 && (d - i - 1) % 3 == 0) out[o++] = ',';
    }
    strcpy(out + o, " Pages Printed");
}

// A supply shows as installed, full, until its printer says otherwise. A printer that
// isn't answering, or has no cartridge, has nothing to show.
static void add_supplies(markers_t *m, const ipp_printer_t *p, char toner[TONER_NAME_MAX])
{
    const char *why = p->state_reason ? p->state_reason : "none";
    if (!strcmp(why, "offline-report") || !strcmp(why, "marker-supply-missing-error")) return;
    int32_t level = !strcmp(why, "toner-low-warning") ? SUPPLY_LOW
                  : !strcmp(why, "toner-empty-error") || !strcmp(why, "marker-supply-empty-error") ? 0
                  : 100;
    switch (p->supply) {
    case IPP_SUPPLY_BLACK_RIBBON:
        add_row(m, "Black Ribbon", INK_BLACK, "ink-ribbon", level, SUPPLY_LOW);
        break;
    case IPP_SUPPLY_COLOUR_RIBBON:
        add_row(m, "Color Ribbon", INK_YELLOW INK_MAGENTA INK_CYAN INK_BLACK, "ink-ribbon",
                level, SUPPLY_LOW);
        break;
    case IPP_SUPPLY_COLOUR_INK:
        add_row(m, "Black Ink", INK_BLACK, "ink-cartridge", level, SUPPLY_LOW);
        add_row(m, "Cyan Ink", INK_CYAN, "ink-cartridge", level, SUPPLY_LOW);
        add_row(m, "Magenta Ink", INK_MAGENTA, "ink-cartridge", level, SUPPLY_LOW);
        add_row(m, "Yellow Ink", INK_YELLOW, "ink-cartridge", level, SUPPLY_LOW);
        break;
    case IPP_SUPPLY_BLACK_INK:
        add_row(m, "Black Ink", INK_BLACK, "ink-cartridge", level, SUPPLY_LOW);
        break;
    case IPP_SUPPLY_TONER:
        toner_name(toner, p->pages);
        add_row(m, toner, INK_BLACK, "toner", level, SUPPLY_LOW);
        break;
    case IPP_SUPPLY_NONE:
        break;
    }
}

static void write_markers(sel_t *s, const ipp_printer_t *p)
{
    markers_t m = { .n = 0 };
    char toner[TONER_NAME_MAX];
    add_supplies(&m, p, toner);
    if (!m.n) return;

    ipp_enc_t *e = s->e;
    if (want(s, "marker-names", EXPLICIT))
        ipp_attr_strs(e, IPP_TAG_NAME, "marker-names", m.names, m.n);
    if (want(s, "marker-colors", EXPLICIT))
        ipp_attr_strs(e, IPP_TAG_NAME, "marker-colors", m.colours, m.n);
    if (want(s, "marker-types", EXPLICIT))
        ipp_attr_strs(e, IPP_TAG_KEYWORD, "marker-types", m.types, m.n);
    if (want(s, "marker-levels", EXPLICIT))
        ipp_attr_ints(e, IPP_TAG_INTEGER, "marker-levels", m.levels, m.n);
    if (want(s, "marker-low-levels", EXPLICIT))
        ipp_attr_ints(e, IPP_TAG_INTEGER, "marker-low-levels", m.lows, m.n);
    if (want(s, "marker-high-levels", EXPLICIT))
        ipp_attr_ints(e, IPP_TAG_INTEGER, "marker-high-levels", m.highs, m.n);
    if (want(s, "printer-supply-info-uri", PD))
        ipp_attr_str(e, IPP_TAG_URI, "printer-supply-info-uri", p->adminurl);
}

void ipp_write_printer_attrs(ipp_enc_t *e, const ipp_printer_t *p,
                             const ipp_names_t *requested)
{
    const printer_caps_t *c = p->caps ? p->caps : &printer_caps_imagewriter;
    sel_t s = { .e = e, .req = (requested && requested->n) ? requested : NULL };
    if (s.req) {
        int all = ipp_names_has(s.req, "all");
        s.pd = all || ipp_names_has(s.req, "printer-description");
        s.jt = all || ipp_names_has(s.req, "job-template");
    }
#define W(name, group) want(&s, name, group)

    if (W("printer-uri-supported", PD))
        ipp_attr_str(e, IPP_TAG_URI, "printer-uri-supported", p->uri);
    if (W("uri-authentication-supported", PD))
        ipp_attr_strs(e, IPP_TAG_KEYWORD, "uri-authentication-supported",
                      k_uri_auth, NELEM(k_uri_auth));
    if (W("uri-security-supported", PD))
        ipp_attr_strs(e, IPP_TAG_KEYWORD, "uri-security-supported",
                      k_uri_security, NELEM(k_uri_security));

    if (W("printer-name", PD))
        ipp_attr_str(e, IPP_TAG_NAME, "printer-name", p->name);
    if (W("printer-info", PD))
        ipp_attr_str(e, IPP_TAG_TEXT, "printer-info", p->info);
    if (W("printer-location", PD))
        ipp_attr_str(e, IPP_TAG_TEXT, "printer-location", p->location);
    if (W("printer-make-and-model", PD))
        ipp_attr_str(e, IPP_TAG_TEXT, "printer-make-and-model", c->make_model);
    if (W("printer-uuid", PD))
        ipp_attr_str(e, IPP_TAG_URI, "printer-uuid", p->uuid);
    if (W("printer-more-info", PD))
        ipp_attr_str(e, IPP_TAG_URI, "printer-more-info", p->adminurl);

    // The Mac takes its picture of the printer from these when it is added
    // (IPP Everywhere orders them small, large, extra large).
    size_t n_icons = 0;
    while (n_icons < NELEM(p->icons) && p->icons[n_icons]) n_icons++;
    if (n_icons && W("printer-icons", PD))
        ipp_attr_strs(e, IPP_TAG_URI, "printer-icons", p->icons, n_icons);

    // 1284 device id. Some clients match on this instead of the model string.
    if (W("printer-device-id", PD))
        ipp_attr_str(e, IPP_TAG_TEXT, "printer-device-id", c->device_id);

    if (W("printer-state", PD))
        ipp_attr_int(e, IPP_TAG_ENUM, "printer-state", p->state);
    if (W("printer-state-reasons", PD))
        ipp_attr_str(e, IPP_TAG_KEYWORD, "printer-state-reasons", p->state_reason);
    if (p->state_message && p->state_message[0] && W("printer-state-message", PD))
        ipp_attr_str(e, IPP_TAG_TEXT, "printer-state-message", p->state_message);
    write_markers(&s, p);
    if (W("printer-is-accepting-jobs", PD))
        ipp_attr_bool(e, "printer-is-accepting-jobs", p->accepting_jobs);
    if (W("queued-job-count", PD))
        ipp_attr_int(e, IPP_TAG_INTEGER, "queued-job-count", p->queued_jobs);
    if (W("printer-up-time", PD))
        ipp_attr_int(e, IPP_TAG_INTEGER, "printer-up-time", (int32_t)p->uptime_s);

    if (W("ipp-versions-supported", PD))
        ipp_attr_strs(e, IPP_TAG_KEYWORD, "ipp-versions-supported",
                      k_ipp_versions, NELEM(k_ipp_versions));
    if (W("ipp-features-supported", PD))
        ipp_attr_strs(e, IPP_TAG_KEYWORD, "ipp-features-supported",
                      k_features, NELEM(k_features));
    if (W("operations-supported", PD))
        ipp_attr_ints(e, IPP_TAG_ENUM, "operations-supported",
                      k_operations, NELEM(k_operations));

    if (W("charset-configured", PD))
        ipp_attr_str(e, IPP_TAG_CHARSET, "charset-configured", "utf-8");
    if (W("charset-supported", PD))
        ipp_attr_strs(e, IPP_TAG_CHARSET, "charset-supported", k_charset, NELEM(k_charset));
    if (W("natural-language-configured", PD))
        ipp_attr_str(e, IPP_TAG_LANGUAGE, "natural-language-configured", "en-us");
    if (W("generated-natural-language-supported", PD))
        ipp_attr_strs(e, IPP_TAG_LANGUAGE, "generated-natural-language-supported",
                      k_language, NELEM(k_language));

    if (W("document-format-default", PD))
        ipp_attr_str(e, IPP_TAG_MIMETYPE, "document-format-default", "image/urf");
    if (W("document-format-supported", PD))
        ipp_attr_strs(e, IPP_TAG_MIMETYPE, "document-format-supported",
                      k_doc_formats, NELEM(k_doc_formats));
    if (W("compression-supported", PD))
        ipp_attr_strs(e, IPP_TAG_KEYWORD, "compression-supported",
                      k_compression, NELEM(k_compression));
    // urf-supported carries the same capabilities as the TXT record's URF
    // key, split one keyword per value. AirPrint clients read this one.
    if (W("urf-supported", PD)) {
        const char *kw[9];
        size_t n = printer_caps_urf_keywords(c, p->colour, kw);
        ipp_attr_strs(e, IPP_TAG_KEYWORD, "urf-supported", kw, n);
    }

    if (W("media-default", JT)) {
        printer_media_t m = sheet(c, 0);
        ipp_attr_str(e, IPP_TAG_KEYWORD, "media-default", m.media);
    }
    if (W("media-supported", JT)) write_media_names(e, "media-supported", c, 0);
    if (W("media-ready", JT))     write_media_names(e, "media-ready", c, 1);
    if (W("media-source-supported", JT)) {
        if (c->n_sources)                              // W-1102: the printer's own sources
            ipp_attr_strs(e, IPP_TAG_KEYWORD, "media-source-supported", c->sources, c->n_sources);
        else
            ipp_attr_strs(e, IPP_TAG_KEYWORD, "media-source-supported",
                          k_media_source, NELEM(k_media_source));
    }
    if (W("media-type-supported", JT))
        ipp_attr_strs(e, IPP_TAG_KEYWORD, "media-type-supported",
                      k_media_type, NELEM(k_media_type));

    if (W("media-col-default", JT))  write_media_cols(e, "media-col-default", c, 0);
    if (W("media-col-ready", JT))    write_media_cols(e, "media-col-ready", c, 1);
    if (W("media-col-database", EXPLICIT)) write_media_cols(e, "media-col-database", c, 1);

    if (W("media-size-supported", JT)) {
        for (size_t i = 0; i < n_sheets(c); i++) {
            printer_media_t m = sheet(c, i);
            ipp_col_begin(e, i == 0 ? "media-size-supported" : NULL);
            ipp_col_member(e, "x-dimension");
            ipp_addl_int(e, IPP_TAG_INTEGER, m.x);
            ipp_col_member(e, "y-dimension");
            ipp_addl_int(e, IPP_TAG_INTEGER, m.y);
            ipp_col_end(e);
        }
        if (c->roll) {                                     // W-1173: the roll's lengths
            ipp_col_begin(e, NULL);
            ipp_col_member(e, "x-dimension");
            ipp_addl_int(e, IPP_TAG_INTEGER, c->roll->x);
            ipp_col_member(e, "y-dimension");
            ipp_attr_range(e, "", c->roll->len_min, c->roll->len_max);
            ipp_col_end(e);
        }
    }

    if (W("media-left-margin-supported", JT))   write_margins(e, "media-left-margin-supported", c, 'l');
    if (W("media-right-margin-supported", JT))  write_margins(e, "media-right-margin-supported", c, 'r');
    if (W("media-top-margin-supported", JT))    write_margins(e, "media-top-margin-supported", c, 't');
    if (W("media-bottom-margin-supported", JT)) write_margins(e, "media-bottom-margin-supported", c, 'b');

    // The ImageWriter's 144 dpi across, 72 down: one pass, bit 0 of a
    // graphics byte is the top pin of eight. SPEC.md 3.8.
    if (W("printer-resolution-default", JT))
        ipp_attr_res(e, "printer-resolution-default", c->res_x, c->res_y);
    if (W("printer-resolution-supported", JT))
        ipp_attr_res(e, "printer-resolution-supported", c->res_x, c->res_y);

    if (W("print-color-mode-default", JT))
        ipp_attr_str(e, IPP_TAG_KEYWORD, "print-color-mode-default",
                     p->colour ? "color" : "monochrome");
    if (W("print-color-mode-supported", JT))
        ipp_attr_strs(e, IPP_TAG_KEYWORD, "print-color-mode-supported",
                      p->colour ? k_color_modes_colour : k_color_modes,
                      p->colour ? NELEM(k_color_modes_colour) : NELEM(k_color_modes));
    if (W("print-quality-default", JT))
        ipp_attr_int(e, IPP_TAG_ENUM, "print-quality-default",
                     p->quality_default ? p->quality_default : 4);
    if (W("print-quality-supported", JT))
        ipp_attr_ints(e, IPP_TAG_ENUM, "print-quality-supported",
                      k_qualities, NELEM(k_qualities));
    if (W("sides-default", JT))
        ipp_attr_str(e, IPP_TAG_KEYWORD, "sides-default", "one-sided");
    if (W("sides-supported", JT))
        ipp_attr_strs(e, IPP_TAG_KEYWORD, "sides-supported", k_sides, NELEM(k_sides));
    if (W("output-bin-supported", JT))
        ipp_attr_strs(e, IPP_TAG_KEYWORD, "output-bin-supported",
                      k_output_bin, NELEM(k_output_bin));
    if (W("finishings-default", JT))
        ipp_attr_int(e, IPP_TAG_ENUM, "finishings-default", 3);
    if (W("finishings-supported", JT))
        ipp_attr_ints(e, IPP_TAG_ENUM, "finishings-supported",
                      k_finishings, NELEM(k_finishings));

    if (W("copies-default", JT))
        ipp_attr_int(e, IPP_TAG_INTEGER, "copies-default", 1);
    if (W("copies-supported", JT))
        ipp_attr_range(e, "copies-supported", 1, 99);
    if (W("color-supported", PD))
        ipp_attr_bool(e, "color-supported", p->colour ? 1 : 0);
    if (W("pages-per-minute", PD))
        ipp_attr_int(e, IPP_TAG_INTEGER, "pages-per-minute", c->ppm);
    if (W("pdl-override-supported", PD))
        ipp_attr_str(e, IPP_TAG_KEYWORD, "pdl-override-supported", "attempted");
    if (W("multiple-document-jobs-supported", PD))
        ipp_attr_bool(e, "multiple-document-jobs-supported", 0);
    if (W("job-creation-attributes-supported", PD))
        ipp_attr_strs(e, IPP_TAG_KEYWORD, "job-creation-attributes-supported",
                      k_job_creation, NELEM(k_job_creation));
    if (W("which-jobs-supported", PD))
        ipp_attr_strs(e, IPP_TAG_KEYWORD, "which-jobs-supported",
                      k_which_jobs, NELEM(k_which_jobs));
#undef W
}

void ipp_write_job_attrs(ipp_enc_t *e, const ipp_job_t *j)
{
    ipp_group(e, IPP_TAG_JOB);
    ipp_attr_int(e, IPP_TAG_INTEGER, "job-id", j->id);
    ipp_attr_str(e, IPP_TAG_URI, "job-uri", j->uri);
    ipp_attr_str(e, IPP_TAG_URI, "job-printer-uri", j->printer_uri);
    ipp_attr_int(e, IPP_TAG_ENUM, "job-state", j->state);
    ipp_attr_str(e, IPP_TAG_KEYWORD, "job-state-reasons", j->state_reason);
    if (j->state_message && j->state_message[0])
        ipp_attr_str(e, IPP_TAG_TEXT, "job-state-message", j->state_message);
    ipp_attr_str(e, IPP_TAG_NAME, "job-name", j->name);
    ipp_attr_str(e, IPP_TAG_NAME, "job-originating-user-name", j->user);
    // W-1141: the pages printed so far. Every printer here prints one side of a sheet, so
    // the sheets are the impressions; CUPS reads both.
    ipp_attr_int(e, IPP_TAG_INTEGER, "job-impressions-completed", j->impressions_done);
    ipp_attr_int(e, IPP_TAG_INTEGER, "job-media-sheets-completed", j->impressions_done);
    ipp_attr_int(e, IPP_TAG_INTEGER, "time-at-creation", (int32_t)j->time_at_creation);
}
