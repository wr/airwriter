// SPDX-License-Identifier: GPL-3.0-or-later
// The settings page's Print Jobs, pure C: the job printing now and the last JOBS_KEEP
// before it. No ESP-IDF and no state of its own; jobs.c keeps the struct in RAM, so a
// restart empties it. The names in it are people's: they go to the settings page and
// never to the log, the statistics or flash.
#pragma once
#include <stddef.h>
#include <stdint.h>

#define JOBS_KEEP     20
#define JOBS_NAME_MAX 64
#define JOBS_FROM_MAX 100
// Room for jobs_json's longest answer: every name full, and every byte of it escaped.
#define JOBS_JSON_MAX ((JOBS_KEEP + 1) * (2 * (2 * JOBS_NAME_MAX + JOBS_FROM_MAX) + 160) + 32)

typedef enum { JOBS_PRINTING, JOBS_DONE, JOBS_CANCELED, JOBS_FAILED } jobs_state_t;

typedef struct {
    uint32_t id;                    // the board's own count, from 1; 0 for none
    int      printer;               // its record in the printer list, 0 for none
    char     pname[JOBS_NAME_MAX];  // that printer's name then: the record may go
    char     name[JOBS_NAME_MAX];   // the document's, "" for none
    char     from[JOBS_FROM_MAX];   // who sent it, "" for AirWriter itself
    int      pages;                 // printed so far; 0 also for a job nobody counts
    uint8_t  state;                 // jobs_state_t
    uint8_t  canceling;             // the page asked for its end, and it has not come yet
    const char *why;                // a failed job's reason, a literal; NULL for none
    uint32_t ended_s;               // uptime
} jobs_rec_t;

typedef struct {
    jobs_rec_t now;                 // id 0 for none
    jobs_rec_t past[JOBS_KEEP];     // newest first
    int        n;
    uint32_t   last_id;
} jobs_t;

// A job starts. One prints at a time, so one still open is let go. Returns its id.
uint32_t jobs_core_start(jobs_t *j, int printer, const char *pname, const char *name, const char *from);
// `pages` of it have printed; only ever up.
void     jobs_core_pages(jobs_t *j, int pages);
// It ended. Nothing with no job open, so an end told twice counts once.
void     jobs_core_end(jobs_t *j, jobs_state_t state, int pages, const char *why, uint32_t now_s);
// It was no job after all (a Mac that opened and closed): not kept.
void     jobs_core_drop(jobs_t *j);
// The page's Cancel on job `id`: 1 if that is the one printing and it was not asked before.
int      jobs_core_cancel(jobs_t *j, uint32_t id);
void     jobs_core_clear(jobs_t *j);          // the past ones; the one printing stays

// {"now":{..}|null,"recent":[..]}, `ago` in seconds. The length, or -1 if cap is short.
int      jobs_json(const jobs_t *j, uint32_t now_s, char *out, size_t cap);

// Who sent an AirPrint job: the kind of device its User-Agent names and, for a computer, its
// requesting-user-name: "iPhone", "Mac (anna)". The user alone for a client that does not say
// what it is, and "AirPrint" with neither.
void     jobs_from_client(const char *agent, const char *user, char *out, size_t cap);

// A document's name as its app gave it: CUPS puts its own job number in front ("332 - Letter").
const char *jobs_doc_name(const char *agent, const char *name);

// POST /api/jobs: {"cancel":N} or {"clear":true}. 1 and the id, 2, or 0 for neither.
int      jobs_parse(const char *body, uint32_t *id);
