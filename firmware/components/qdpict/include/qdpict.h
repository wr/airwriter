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
#define QDP_BAND     48      // rows drawn at a time, or fewer with less memory: 24, 16 or 8

typedef struct {
    int      pages;
    int      copies;             // the Print dialog's
    int      landscape;
    int      percent;            // Page Setup's Scale
    uint32_t sheet_w, sheet_h;   // dots, as printed: portrait
    int      rows;              // drawn at a time
    size_t   room;              // qdp_open_in's, taken
} qdp_info_t;

// What a job asked for that was not drawn as the Mac would: for the log.
typedef struct {
    uint32_t no_font;            // text runs whose font was not in the file, drawn in another
    uint32_t no_glyph;           // characters left out
    uint32_t skipped;            // QuickTime images, and picture data that made no sense
    uint32_t cut;                // pages whose picture broke off
} qdp_notes_t;

typedef struct qdp qdp_t;

// ---- Taking the files off the network
// They go one after the other into one buffer. The driver writes a font into the fonts file
// again for every page that names it (nine copies of Charcoal for a nine-page Read Me, 1.1 MB in
// all), so a resource the same as one already here is not kept twice, and never takes room. An
// outline font is cut down to what is drawn from as soon as it is in (qdp_slim.c), so one sent
// again takes room until its last byte, when it is known by its length and a sum over it.
typedef struct {
    uint8_t *buf;
    size_t   cap, used;
    size_t   at[2], len[2];         // the spool file and the fonts file, as kept
    uint8_t  have[2];
    uint8_t  full;                  // something did not fit: the job cannot be printed
    // The file coming in.
    int      which;                 // -1 none, 0 the spool file, 1 the fonts
    uint32_t want, got;
    uint32_t data_off, map_off;     // a resource file's own, as sent
    uint8_t  plain;                 // kept as it comes: not laid out as expected
    uint32_t left;                  // of the resource coming in; 0 before its length
    uint32_t res_len, res_got;
    uint32_t res_at;                // where it was in the file as sent, from data_off
    uint8_t  lenb[4], len_got;
    size_t   cand;                  // a kept one it matches so far, or 0
    uint32_t dropped;               // bytes not kept
    struct { uint32_t at, as, before; } same[96];   // where one was, the one it is, dropped ahead of it
    int      n_same;
    struct { uint64_t sum; uint32_t len, as; } slim[32];    // fonts cut down, as they were sent
    int      n_slim;
    uint32_t slimmed;               // of dropped, what that saved
    // The spool file's color images, made gray (qdp_gray.c).
    uint8_t  state;
    size_t   scan;                  // gone through up to here
    int32_t  grayed;                // bytes that saved
    uint32_t page_at, page_was;     // the page it is in: where it is, and where it was sent
    int      g_w, g_rows, g_size, g_pack, g_comps, g_bytes, g_count;
    uint8_t  row[0x4000], gray[4096], enc[4096 + 64];
} qdp_recv_t;

// The next pixel image in a spool file, whole or cut short, from *at on, as a line for the log;
// 0 when there are no more.
int qdp_pics(const uint8_t *d, size_t n, size_t *at, char *line, size_t cap);

void qdp_recv_init(qdp_recv_t *r, uint8_t *buf, size_t cap);
// A file of len bytes follows: 0 the spool file, 1 the fonts. Of two of a kind the last counts.
void qdp_recv_begin(qdp_recv_t *r, int which, uint32_t len);
void qdp_recv_data(qdp_recv_t *r, const uint8_t *d, size_t n);
// Every byte of it is in. 0, or -1 when it was cut short or did not fit.
int  qdp_recv_end(qdp_recv_t *r);
const uint8_t *qdp_recv_file(const qdp_recv_t *r, int which, size_t *len);  // NULL when none came

// The Mac asked for every sheet to be fed by hand.
int    qdp_by_hand(const uint8_t *spool, size_t spool_len);

// Both files stay the caller's, and must outlive the job. fonts may be NULL. NULL on a bad
// file or no memory, the reason in *err (may be NULL).
qdp_t *qdp_open(const uint8_t *spool, size_t spool_len, const uint8_t *fonts, size_t fonts_len,
                int *err);
// The same, its memory out of `room` as far as that goes (info's `room` says how much of it, from
// the start), which is the caller's again after qdp_free.
qdp_t *qdp_open_in(const uint8_t *spool, size_t spool_len, const uint8_t *fonts, size_t fonts_len,
                   void *room, size_t room_len, int *err);
void   qdp_free(qdp_t *q);
void   qdp_info(const qdp_t *q, qdp_info_t *o);
void   qdp_notes(const qdp_t *q, qdp_notes_t *o);

// urf_decode.h's urf_read_fn; ctx is the qdp_t. The whole job for each copy.
int    qdp_urf_read(void *ctx, uint8_t *buf, size_t n);
// Back to the start of the page whose last row was just read: its header comes next, and then
// the same rows. 0, or -1 anywhere else in the stream.
int    qdp_urf_again(void *ctx);

// One row of the page being read, for a host tool: draws page `page` from the top when row is 0,
// and gives sheet_w gray bytes, 0 black. Rows in order. NULL past the end.
const uint8_t *qdp_row(qdp_t *q, int page, uint32_t row);
