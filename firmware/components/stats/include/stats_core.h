// SPDX-License-Identifier: GPL-3.0-or-later
// Anonymous statistics (W-1161), pure C: what a board counts as it prints,
// the report built from the counts, and what a report the server accepted
// takes away. No ESP-IDF and no state of its own; stats.c keeps the structs
// in NVS and fw_update.c sends the report.
//
// A report holds printer models and counts and nothing else. No name a person
// typed can reach it: the only strings that go in are the `model` the caller
// passes (the board's own model table, or a LaserWriter's product name) and
// the firmware version and board the build carries.
#pragma once
#include <stddef.h>
#include <stdint.h>

#define STATS_SLOTS      6      // models with something to report; a seventh waits for the next report
#define STATS_SEEN       16     // models this board has reported a printed page on
#define STATS_MODEL_MAX  33     // 32 characters and the end
#define STATS_BODY_MAX   2000   // holds six full slots; the server takes 2 KB
#define STATS_SAT        65535

typedef enum { STATS_DONE, STATS_CANCELED, STATS_FAILED } stats_end_t;
typedef enum { STATS_WHY_PAPER, STATS_WHY_JAM, STATS_WHY_CARTRIDGE, STATS_WHY_COVER,
               STATS_WHY_OFFLINE, STATS_WHY_CUT_SHORT, STATS_WHY_ERROR, STATS_WHY_N } stats_why_t;

typedef struct {
    char     model[STATS_MODEL_MAX];    // "" for a free slot
    uint8_t  appletalk;                 // 0 the printer port, 1 AppleTalk
    uint8_t  first;                     // a printed page on a model not in the seen list
    uint16_t pages, done, canceled;
    uint16_t failed[STATS_WHY_N];
} stats_slot_t;

// The counts since the last report the server took. Stored as it is.
typedef struct {
    uint8_t      v;                     // STATS_V
    uint32_t     last_day;              // the server's day number from that report, 0 for none
    stats_slot_t s[STATS_SLOTS];
} stats_t;

// The models already reported as first. Stored as it is, and kept when
// sharing is switched off.
typedef struct {
    uint8_t v;                          // STATS_V
    uint8_t n;
    struct { char model[STATS_MODEL_MAX]; uint8_t appletalk; } e[STATS_SEEN];
} stats_seen_t;

#define STATS_V 1

void stats_reset(stats_t *t);
void stats_seen_reset(stats_seen_t *seen);
// 1 if a stored struct reads as one of ours: the version, and every string ended.
int  stats_valid(const stats_t *t);
int  stats_seen_valid(const stats_seen_t *seen);

// A job ended. `model` is cut to 32 characters, and anything in it that is
// not printable ASCII, or is a quote or a backslash, becomes '?'; NULL or ""
// counts nothing. A seventh model since the last report counts nothing.
// Every count stops at STATS_SAT.
void stats_job(stats_t *t, const stats_seen_t *seen, const char *model, int appletalk,
               int pages, stats_end_t end, stats_why_t why);

// The report, as JSON with its end. The length, or -1 if `cap` is too small
// (STATS_BODY_MAX never is). `fw` and `board` are the build's own.
int  stats_body(const stats_t *t, const char *fw, const char *board, char *out, size_t cap);

// The server took `sent`, a copy of `t` made when the report was built, and
// answered with its day number. Takes what was sent away from `t`, so a job
// that ended meanwhile stays counted; a model sent as first joins the seen
// list. Returns 1 if the seen list changed.
int  stats_sent(stats_t *t, stats_seen_t *seen, const stats_t *sent, uint32_t day);

// The day in the server's answer, {"day":N}. 1 if it is there and above 0.
int  stats_parse_day(const char *json, uint32_t *day);

// Why a failed job failed. `fault` is the printer's status as the job ended
// (printers_core.h's pr_fault_t, by number so this file needs none of it);
// with none, a printer that stopped answering, then the sender going away.
stats_why_t stats_why_of(int fault, int offline, int sender_gone);
