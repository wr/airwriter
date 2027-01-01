// SPDX-License-Identifier: GPL-3.0-or-later
//
// A shared QuickDraw LaserWriter, as Apple's own LaserWriter 300 driver finds one in the Chooser
// and prints to it (W-1301, QuickDraw LaserWriters design, "Vintage Macs"). On a network of Macs
// the far end is the Mac the printer is plugged into; here it is the board. One per AppleTalk
// link, riding the link's node as sw_adapter.h's does. Pure C, no state of its own: the owner
// allocates an lw_share_t (PSRAM on the board) and the host tests in tools/rip drive it.
//
// Worked out from the driver's own traffic; no code or data of Apple's is here.
//
// - Up to SWA_NAMES printers, each under its own name and the type LWSelect300, with a listening
//   socket of its own, LWS_SOCK(i). A Mac opens an ADSP connection there for each question it has.
// - A request is ten bytes (command, a byte of anything, a long the answer repeats, a long of
//   how many bytes follow) and its body; an answer is the command + 1, 0, that long, the length
//   of its body, a word of result (0, or a Mac OS error) and the body. One at a time.
// - 00 hello. 02 goodbye. 06 Gestalt, of which `qd  ` must say Color QuickDraw. 08 which of the
//   Mac's fonts are here: none, so the driver sends those the job uses. 12 an unused resource ID
//   to send one under. 10 a resource of the driver's own file.
// - 0A starts a job, 0E is one of its two files (the pages, then the fonts), 0C ends it. The
//   printer is taken at 0A and is the Mac's until 0C is answered; what it prints is its owner's.
//   With the printer busy, 0A is answered once it is free: the Mac waits with its own message up.
// - One job at a time. A job ends at 0C, or cut short: its connection closed or silent, or
//   LWS_QUIET_MS with nothing from the Mac.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include "lt_proto.h"
#include "lt_node.h"
#include "adsp.h"

#define LWS_TYPE      "LWSelect300"
#define LWS_WINDOW    4096                // a connection's receive window
#define LWS_FONTS     256                 // whose script codes are kept for an answer
#define LWS_QUIET_MS  120000              // a job with nothing from its Mac
#define LWS_RETRY_MS  500                 // how often a waiting Mac's printer is asked for again
#define LWS_FIRST_ID  20001               // the resource IDs given out for fonts, up

enum { LWS_HELLO = 0x00, LWS_BYE = 0x02, LWS_PASSWORD = 0x04, LWS_GESTALT = 0x06, LWS_HAVE_FONTS = 0x08,
       LWS_JOB = 0x0A, LWS_JOB_END = 0x0C, LWS_FILE = 0x0E, LWS_RESOURCE = 0x10, LWS_NEW_ID = 0x12,
       LWS_SEND_RESOURCE = 0x16 };

// The results the Mac hears, Mac OS's own.
enum { LWS_OK = 0, LWS_E_PARAM = -50, LWS_E_MEM = -108, LWS_E_NO_RES = -192,
       LWS_E_GESTALT = -5551 };

typedef struct {
    void  *ctx;
    void (*send)(void *ctx, const lt_route_t *to, uint8_t src_sock, const uint8_t *p, size_t n);
    void (*log)(void *ctx, const char *line);
    // Take the printer of record id for the Mac at `from`, which may have asked a while ago: 0
    // taken, nonzero busy. Must not wait.
    int  (*job_begin)(void *ctx, uint8_t id, const lt_route_t *from);
    // A file of the job: 0 its pages, 1 its fonts; then its bytes in order; then 0 when it is
    // kept whole, nonzero when there was no room for it.
    void (*job_file)(void *ctx, int which, uint32_t len);
    void (*job_data)(void *ctx, const uint8_t *d, size_t n);
    int  (*job_filed)(void *ctx);
    // Once per job_begin that returned 0. ok: the Mac ended it with both its files kept.
    void (*job_end)(void *ctx, int ok);
} lws_ops_t;

typedef struct {
    uint8_t  open;
    uint8_t  name;                        // which printer it was opened to
    uint8_t  hdr[10], got;                // the request coming in
    uint8_t  body[16];                    // its body, or the fixed start of it
    uint8_t  fixed, body_got;
    uint32_t tail;                        // of what follows the fixed start, still to come
    uint32_t tail_len;
    uint8_t  out[64];                     // the answer, less what it says of each font
    uint8_t  out_n, out_at;
    uint16_t fonts, fonts_at;             // fonts answered for in it, and said so far
    uint16_t font;                        // the font whose entry is coming in
    uint8_t  font_got, font_len;          // of its entry
    uint8_t  bye;                         // close once the answer is out
    uint8_t  waits;                       // for the printer, its job not answered yet
    uint64_t asked;                       // when it was last asked for
    uint16_t script[LWS_FONTS];
} lws_conn_t;

struct lw_share {
    lws_ops_t  ops;
    swa_name_t names[SWA_NAMES];
    int8_t     job;                       // the connection printing, or -1
    uint8_t    job_id;                    // its record
    uint8_t    filed;                     // files kept, a bit each
    uint8_t    failed;                    // one was not
    uint16_t   next_id;
    uint64_t   now, heard;                // when the job's Mac last sent anything
    lws_conn_t conn[ADSP_CONNS];
    adsp_t     adsp;
};
typedef struct lw_share lw_share_t;

void lws_init(lw_share_t *s, const lws_ops_t *ops, uint32_t seed);
void lws_reset(lw_share_t *s);            // the node was re-made: a job ends cut short
// The names to answer for, n of them. A record keeps the socket it has while it is offered; one
// that went has its connections closed and its job ended.
void lws_offer(lw_share_t *s, const swa_name_t *names, int n, uint64_t now);
int  lws_lookup(const lw_share_t *s, const nbp_tuple_t *q, int from, swa_name_t const **hit);
void lws_rx(lw_share_t *s, const ddp_t *d, uint64_t now);      // a type 7 datagram to LWS_SOCK(i)
void lws_tick(lw_share_t *s, uint64_t now);
void lws_stop(lw_share_t *s, uint64_t now);                    // the board ends the job
int  lws_job(const lw_share_t *s);        // a Mac is sending one
