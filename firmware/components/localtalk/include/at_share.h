// SPDX-License-Identifier: GPL-3.0-or-later
//
// A Mac's LaserWriter 300 driver printing to the board's QuickDraw LaserWriter (W-1301,
// QuickDraw LaserWriters design, "Vintage Macs"), as every AppleTalk link shares it: each link
// has an lw_share.h riding its node, and all of them print through the one job here.
//
// The link's task takes the printer without waiting (main.c's claim: the job lock and the checks
// on the port) and then puts the job's two files in the job pool as they arrive (qdp_recv_t),
// which is only copying and comparing. A task made for the job waits for the end of them and
// hands main.c the whole job, which draws and prints it from there on the pipeline's own task.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "at_printer.h"
#include "lw_share.h"

// How the Mac's side of a job ended. The files are in the pool main.c's room gave, held bytes of
// it from the start.
typedef struct {
    int            ok;              // both files are here whole
    int            stopped;         // the board stopped it (the test button, the page's Cancel)
    int            full;            // it did not fit; the Mac was told
    const uint8_t *spool, *fonts;
    size_t         spool_len, fonts_len, held;
} at_lws_end_t;

// The port, as main.c owns it. claim, unclaim, room and begin run on a link's task with that
// link's lock held and must not wait; done runs on the job's.
typedef struct {
    void    *ctx;
    // Take the printer of record `id`, for a Mac on `link`: 0 with the job lock held, nonzero
    // for busy with nothing held. A Mac that waits is asked for again twice a second.
    int     (*claim)(void *ctx, at_link_t link, int id);
    void    (*unclaim)(void *ctx);
    uint8_t *(*room)(void *ctx, size_t *cap);       // where the files go
    void    (*begin)(void *ctx);                    // the job's books
    // Every byte is in, or no more will come. Prints it, or ends it: either way the job lock is
    // main.c's to give from here.
    void    (*done)(void *ctx, const at_lws_end_t *e);
} at_lws_port_t;

// Once, before any link starts; later calls keep the first.
void at_lws_init(const at_lws_port_t *port);

// A link's side: at_swa_owner_t's (at_adapter.h), stop being lws_stop under that link's lock.
typedef struct {
    at_link_t link;
    void     *ctx;
    void    (*send)(void *ctx, const lt_route_t *to, uint8_t src_sock, const uint8_t *p, size_t n);
    void    (*log)(void *ctx, const char *line);
    void    (*stop)(void *ctx);
    void    (*asks)(void *ctx, const lt_route_t *from);     // whose job it is: note who (at_mac_note)
} at_lws_owner_t;

// A shared printer for a link, in PSRAM; `o` must outlive it. NULL with no memory.
lw_share_t *at_lws_make(const at_lws_owner_t *o, uint32_t seed);

// Stops a job whose files are still coming: only a flag, the job's task tells the Mac. 1 if there
// was one. Any task.
int at_lws_stop(void);
