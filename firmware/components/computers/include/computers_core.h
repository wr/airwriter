// SPDX-License-Identifier: GPL-3.0-or-later
// The settings page's Computers (W-1299), pure C: every vintage computer an AppleTalk link has
// heard, kept until a person removes it. No ESP-IDF and no state of its own; computers.c keeps
// the struct in PSRAM and its blob in NVS. The names in it are people's: they go to the
// settings page and flash, never to the log or the statistics.
#pragma once
#include <stddef.h>
#include <stdint.h>

#define CP_MAX       24
#define CP_GONE_MAX  80             // every computer the five links can list at once
#define CP_NAME_MAX  97             // 32 MacRoman characters as UTF-8, and a NUL
#define CP_ADDR_MAX  24
#define CP_KEY       6
#define CP_HERE_S    80             // quiet longer, past a check and its repeats: not there
#define CP_START_S   60             // the links find the ones that are there in this
#define CP_SETTLE_S  30             // one with no name waits this long: a printer starting up is
                                    // heard before the board knows it for one
#define CP_LIVE_S    600            // a link's own "lately" (LT_SEEN_MS)
// Room for cp_json's longest answer, every byte of each name escaped.
#define CP_JSON_MAX  (CP_MAX * (2 * CP_NAME_MAX + CP_ADDR_MAX + 176) + 64)
#define CP_BLOB_MAX  (6 + CP_MAX * (15 + CP_NAME_MAX - 1))

// The link a computer came in on, and (rev 2026.11) the port: the page's `where`. Stored: add at
// the end only. CP_PORT is a serial cable (W-1241).
typedef enum { CP_CABLE, CP_NETWORK, CP_TUNNEL, CP_ZONE, CP_PORT, CP_WHERE_N } cp_where_t;

// Its picture, as the page's `kind`. Stored: add at the end only.
typedef enum { CP_KIND_NONE, CP_MAC_COMPACT, CP_MAC_AIO, CP_MAC_MODULAR, CP_MAC_TOWER, CP_POWERBOOK,
               CP_LISA, CP_IIGS, CP_IIE, CP_IIC, CP_OTHER, CP_BASILISK, CP_INFINITE_MAC,
               CP_KIND_N } cp_kind_t;

enum { CP_NAMED = 1,                // the computer gave its name itself
       CP_KNOWN = 2,                // it or its link gave its kind
       CP_KEPT  = 4,                // a person set something: never dropped to make room
       CP_ANSWERS = 16,             // it answers its link's checks, so silence says it has gone
       CP_READ  = 8 };              // its kind is from its model, and a person may pick another

// One computer as its link heard it lately.
typedef struct {
    uint8_t  key[CP_KEY];           // the cable's node, then zeros; EtherTalk's MAC
    uint32_t ago_s;
    char     name[CP_NAME_MAX];     // its Macintosh name, UTF-8, "" for none
    char     addr[CP_ADDR_MAX];     // for the page
    uint8_t  iigs;                  // it looked for the type Apple IIgs
    uint8_t  rom, model;            // a Mac's ROM version and Gestalt machine type, or 0s
    // Its link checks one that goes quiet, about once a minute:
    uint8_t  answers, mute;         // it has answered; or the last few checks went unanswered
    uint8_t  printer;               // not a computer after all: address alone
    uint8_t  fresh;                 // first heard under CP_SETTLE_S ago
    uint8_t  called;                // only answers have come from it since the board started
    uint8_t  asked;                 // its last word was an answer, and its last unasked one
    uint32_t said_s;                //   this long ago
} cp_item_t;

typedef struct {
    uint32_t id;                    // from 1, never used again
    uint8_t  where, port;           // port 0: the board has one
    uint8_t  kind, flags;
    uint8_t  key[CP_KEY];
    char     name[CP_NAME_MAX];
    // Since start-up only:
    char     addr[CP_ADDR_MAX];
    uint8_t  heard, taken;          // taken: matched in this cp_hear
    uint8_t  mute;                  // its link's checks go unanswered
    uint32_t heard_s;               // uptime
    uint32_t since_s;               // when it was first heard at this address
    // Where it was before key and port, and when it moved: its link lists it there a while yet.
    uint8_t  moved, was_port, was[CP_KEY];
    uint32_t moved_s;
} cp_rec_t;

typedef struct {
    cp_rec_t r[CP_MAX];
    int      n;
    uint32_t last_id;
    uint8_t  dirty;                 // CP_DIRTY_*: differs from what cp_save last wrote
    // Dropped, and not heard since: a link lists a computer for 10 minutes after its last word.
    // One a person removed (by) isn't back for answering a check either.
    struct { uint8_t where, port, by, key[CP_KEY]; uint32_t at_s; } gone[CP_GONE_MAX];
    int      n_gone;
    uint8_t  serial;                // this firmware takes a computer's jobs on a serial cable
} cp_list_t;
enum { CP_DIRTY_HEARD = 1, CP_DIRTY_PERSON = 2 };

// What one link has heard lately, all of it, at uptime now_s.
void   cp_hear(cp_list_t *l, cp_where_t where, int port, const cp_item_t *it, int n, uint32_t now_s);
// A job came in on a serial cable. It says nothing of who sent it, so a port has one row, and
// the person names it and picks its model.
void   cp_serial(cp_list_t *l, int port, uint32_t now_s);
// The case a Mac of that ROM and machine type has, or CP_KIND_NONE where that doesn't settle it.
cp_kind_t cp_mac_kind(uint8_t rom, uint8_t model);
// {"computers":[..]}, with "serial":true if l->serial. The length, or -1 if cap is short. `ago` is seconds since a computer was
// last heard, and is left out for one not heard since start-up. `here` is left out for one that
// has never answered a check: nothing says whether it is there.
int    cp_json(const cp_list_t *l, uint32_t now_s, char *out, size_t cap);
// POST /api/computers: {"id":N} with "name", "kind" or "remove":true. 0, or -1 with a sentence
// for the page. What the computer or its link gave stays as it is.
int    cp_post(cp_list_t *l, const char *body, uint32_t now_s, char *err, size_t cap);
size_t cp_save(const cp_list_t *l, uint8_t *b, size_t cap);        // 0 if cap is short
int    cp_load(cp_list_t *l, const uint8_t *b, size_t n);          // -1, and an empty list
