// SPDX-License-Identifier: GPL-3.0-or-later
//
// A Mac's print job as its LaserWriter 300 driver hands it to a printer another Mac shares
// (W-1301): a spool file, each page a QuickDraw picture, and a resource file with the fonts
// the pages use. The Mac that shares the printer draws the pages; here AirWriter does.
//
// qdp_open takes both files whole, in memory. qdp_urf_read then gives the job as the URF stream
// a phone would have sent (8-bit gray, 300 dpi, the whole sheet), so the rip, its screens and
// the printer's page stage take it as they take AirPrint. A page is drawn a band at a time, the
// whole picture played for each, so nothing holds a page.
//
// Every byte here came off the network: each read is bounded, and a picture that breaks off
// leaves what it had drawn. Pure C, no state of its own; tools/rip builds it on the host.
//
// The spool file, from captures of driver 1.2 (big-endian):
//   0   u16 1, u32 the file's length, 2 bytes, u32 pages
//   12  the print record, 120 bytes (TPrint): page and paper in 1/72 in, copies
//   132 each page: a u32 0, a version 2 PICT, then a u32: where the page starts
// Its text is placed on a 72 dpi grid, with the fonts' widths at that size.
#pragma once
#include <stddef.h>
#include <stdint.h>

#define QDP_OK        0
#define QDP_E_FILE   -1      // not a spool file, or one whose pages are not where it says
#define QDP_E_NOMEM  -2

#define QDP_DPI      300
#define QDP_BAND     48      // rows drawn at a time

typedef struct {
    int      pages;
    int      copies;             // the print record's
    int      landscape;
    int      percent;            // Page Setup's Scale
    uint32_t sheet_w, sheet_h;   // dots, as printed: portrait
} qdp_info_t;

// What a job asked for that was not drawn as the Mac would: for the log.
typedef struct {
    uint32_t no_font;            // text runs whose font was not in the file, drawn in another
    uint32_t no_glyph;           // characters left out
    uint32_t skipped;            // QuickTime images, and picture data that made no sense
    uint32_t cut;                // pages whose picture broke off
} qdp_notes_t;

typedef struct qdp qdp_t;

// Both files stay the caller's, and must outlive the job. fonts may be NULL. NULL on a bad
// file or no memory, the reason in *err (may be NULL).
qdp_t *qdp_open(const uint8_t *spool, size_t spool_len, const uint8_t *fonts, size_t fonts_len,
                int *err);
void   qdp_free(qdp_t *q);
void   qdp_info(const qdp_t *q, qdp_info_t *o);
void   qdp_notes(const qdp_t *q, qdp_notes_t *o);

// urf_decode.h's urf_read_fn; ctx is the qdp_t. The job once through, copies not repeated.
int    qdp_urf_read(void *ctx, uint8_t *buf, size_t n);

// One row of the page being read, for a host tool: draws page `page` from the top when row is 0,
// and gives sheet_w gray bytes, 0 black. Rows in order. NULL past the end.
const uint8_t *qdp_row(qdp_t *q, int page, uint32_t row);
