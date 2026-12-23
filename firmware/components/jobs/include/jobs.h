// SPDX-License-Identifier: GPL-3.0-or-later
// The settings page's Print Jobs, the board's side: jobs_core.h's list in PSRAM behind a
// mutex, held for a few ms at most. Every call is for a task.
#pragma once
#include "jobs_core.h"

void jobs_init(void);                         // once, before any job can start
void jobs_start(int printer, const char *pname, const char *name, const char *from);
void jobs_pages(int pages);
void jobs_end(jobs_state_t state, int pages, const char *why);
void jobs_drop(void);
int  jobs_cancel(uint32_t id);
void jobs_clear(void);
void jobs_web_json(char *out, size_t cap);    // "" with no memory
