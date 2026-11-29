// SPDX-License-Identifier: GPL-3.0-or-later
// Anonymous statistics (W-1161), the board's side: the counts of
// stats_core.h, kept in RAM and saved to NVS when no job is on, and handed to
// fw_update's task as a report. What is counted and sent, and what never is:
// docs/SPEC.md 3.21.
#pragma once
#include <stddef.h>
#include "esp_err.h"
#include "stats_core.h"

// Reads what was saved. `on` is the stored setting; `busy` says a job is on
// or just ended, when flash is left alone (the log's rule). Call once, before
// any job can end.
esp_err_t stats_start(int on, int (*busy)(void));
// Share anonymous statistics was checked or unchecked. Unchecked, nothing is
// counted and what was counted is thrown away, in RAM and in NVS.
void stats_set_on(int on);
int  stats_is_on(void);

// A job ended. From any task, never from an interrupt; takes no flash and no
// lock a job holds. Nothing when unchecked, or with no model.
void stats_note(const char *model, int appletalk, int pages, stats_end_t end, stats_why_t why);

// Saves the counts if they changed and no job is on. fw_update's task calls
// it at each tick.
void stats_tick(void);

// The report as it stands, and the copy stats_report_done needs to take it
// away again. The body's length, or -1 when unchecked.
int  stats_report_begin(const char *fw, const char *board, char *body, size_t cap, stats_t *sent);
// The server took it and answered with its day number.
void stats_report_done(const stats_t *sent, uint32_t day);
