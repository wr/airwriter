// SPDX-License-Identifier: GPL-3.0-or-later
// The settings page's Computers (W-1299), the board's side: computers_core.h's list in PSRAM
// behind a mutex, filled from what the AppleTalk links have already heard. It sends nothing.
#pragma once
#include "computers_core.h"

void computers_init(int two_ports);             // once, after NVS: reads the stored list
// About once a second, from one task. The list is written to NVS here alone, never while a job
// prints (busy): at once after a person's change, else at most once a minute.
void computers_tick(int busy);
// W-1241: the firmware takes print jobs from a computer on a serial cable, so an empty page says
// so; and one began on port 1 or 2 (0 on a board with one). From any task, once per job.
void computers_takes_serial(void);
void computers_serial_job(int port);
void computers_web_json(char *out, size_t cap); // "" with no list
int  computers_post(const char *body, char *err, size_t cap);     // 0, or an HTTP status
