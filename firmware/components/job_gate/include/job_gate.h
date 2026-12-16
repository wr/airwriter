// SPDX-License-Identifier: GPL-3.0-or-later
// How anything but a print job takes the job lock (main.c's), pure C: an update, a tap of the
// test button, the settings page's actions. A print job never waits for it: AirPrint and
// vintage Macs are told busy and ask again.
//
// A failed take is not a job. The lock is held by jobs, test pages and cleanings, and for
// moments with nothing printing: the port task's questions to the printer port, 0.25 s every
// 5 s or so while a listed StyleWriter doesn't answer, about 2.3 s for a status it leaves
// unanswered, and 18.5 s for the question that resets it.
#pragma once
#include <stdint.h>

typedef struct {
    int  (*try_lock)(void);             // without waiting: 1 if taken
    void (*unlock)(void);
    int  (*job_on)(void);               // a job, test page or cleaning is under way
    // For an update, which a job turned away meanwhile goes ahead of: a job found the lock
    // taken since the last clear. Both NULL for anything a person asked for.
    int  (*job_waiting)(void);
    void (*job_waiting_clear)(void);
    void (*rest)(uint32_t ms);          // never called for a wait of 0
} job_gate_t;

typedef enum {
    JOB_GATE_TAKEN,         // the lock is the caller's
    JOB_GATE_JOB,           // a job is on
    JOB_GATE_JOB_CAME,      // a job was turned away meanwhile and will ask again: it goes first
    JOB_GATE_HELD,          // no job, but the lock stayed taken for wait_ms
} job_gate_res_t;

// Takes the job lock. A real job refuses it at once; a lock held with none on is waited for, up
// to wait_ms, with a look every JOB_GATE_REST_MS. It looks rather than queues on the lock, so a
// job that asks as the lock comes free is never behind it. The lock is held on return only for
// JOB_GATE_TAKEN.
enum { JOB_GATE_REST_MS = 50 };
job_gate_res_t job_gate_take(const job_gate_t *g, uint32_t wait_ms);

// The same for the test button, whose poll task must go on timing the button: the tap is
// remembered instead, and looked at again at each poll. Zero-initialise it; zero it to forget
// the tap.
typedef struct {
    uint8_t  on;            // a tap is waiting
    uint32_t t0;            // since when
} job_tap_t;

// A tap. One more while one waits changes nothing: it is the same wish, made again because
// nothing had happened yet.
void job_tap(job_tap_t *t, uint32_t now_ms);

// One look, never resting, while t->on. JOB_GATE_HELD with t->on still set: not yet, look again
// at the next poll. Any other answer is the tap's last, and t->on is 0.
job_gate_res_t job_tap_look(job_tap_t *t, const job_gate_t *g, uint32_t now_ms, uint32_t wait_ms);
