// SPDX-License-Identifier: GPL-3.0-or-later
//
// The AppleTalk printers (W-1082, W-1088 printers design): the board's side of
// lw_core's policy. It looks for LaserWriters and ImageWriters on every
// running link and tells the printer list what it hears; for the printers the
// list gives it (targets) it keeps their state with SendStatus, runs the
// LaserWriter query job, pushes each shared one's state to its AirPrint slot,
// and prints a job through one PAP client and a spool between the rip and it:
// a LaserWriter's ps_page PostScript, or (W-1090) an ImageWriter's own stream
// to one with the LocalTalk Option Card. The printer list owns the records, the
// slots and what is stored; nothing here is in NVS but what W-1082 left
// (laser_saved, read once to carry a board over).
//
// LaserWriters are untested on a real printer: the laser printers design's
// "What only a printer settles" lists what a bench must check.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include "esp_err.h"
#include "ipp_server.h"
#include "job_pipe.h"
#include "lw_query.h"
#include "testpage.h"

// W-1098: where a printer answered its query (at_link_t, its net and node)
// and the page count it gave (-1 none): how a renamed one is told.
typedef struct laser_at {
    int      link;
    uint16_t net;
    uint8_t  node;
    int32_t  pages;
} laser_at_t;

typedef struct {
    const char *version;          // %%Creator: AirWriter <version>
    // The first look this long after start (10 s with Wi-Fi up, for its TLS
    // handshakes; 0 in setup mode, where the page waits on it).
    uint32_t    first_look_ms;
    // Which links the printers need running (one is on each): main.c starts
    // the cable's node and sets EtherTalk roles from it.
    void (*links)(int cable, int tunnel, int radio);
    // A printer heard (once): its link (at_link_t), NBP name and type, Pascal.
    // W-1186: twin: the same name still answers on the other cable (lwc_want_t.tell_twin).
    void (*found)(int link, const uint8_t *name, const uint8_t *type, int twin);
    // The query job for target `id` ended: answered (info, and where: at)
    // or not (both NULL).
    void (*queried)(int id, int ok, const lw_info_t *info, const laser_at_t *at);
    // A shared printer's readiness changed (laser_ready): the panel may follow.
    void (*changed)(void);
    // W-1088: a Mac's job relayed to a printer on another link takes the job
    // lock as any job does (1, without waiting: 0, or nonzero when the box is
    // busy) and gives it back (0) when both ends are done.
    int  (*relay)(int take);
} laser_cfg_t;

// After ipp_server_start, with the network up.
esp_err_t laser_start(const laser_cfg_t *cfg);

// A printer of the list's on AppleTalk.
enum { LASER_KIND_LW = 1, LASER_KIND_IW = 2 };
typedef struct {
    uint8_t   id, kind;
    int8_t    where;              // at_link_t it is reached on, the list's
    uint8_t   any_cable;          // W-1186: on a cable, which one not known yet
    int8_t    slot;               // its AirPrint printer (1 to IPP_PRINTERS-1), or -1 not shared
    uint8_t   name[33];           // NBP, Pascal, MacRoman
    char      dither[12];
    uint8_t   gain;
    uint8_t   dark;               // an ImageWriter's Darkness (imagewriter.h iw_set_dark)
    uint8_t   have_info;          // a LaserWriter's query answers (or the defaults)
    lw_info_t info;
} laser_target_t;
void      laser_set_targets(const laser_target_t *t, int n);
// "Look for printers": lookups every 30 s again for five minutes.
void      laser_look_now(void);

// Any target shared; the first shared one's line for the panel: -1 none
// shared, 0 stopped or offline, 1 ready. W-1090: while a job holds a target,
// laser_ready is that target's line, and changed says when it changes.
int       laser_shared(void);
int       laser_ready(void);
// Target id's line: -1 no such target, 0 stopped or offline, 1 ready. For the
// panel from a job's start, before the job holds its target (W-1090).
int       laser_ready_for(int id);
// A target's state now: 0, or -1 for no such target.
typedef struct { uint8_t online, ready, printing, stopped, busy; } laser_state_t;
int       laser_state(int id, laser_state_t *out);

// The print path, from main.c's sink for a LaserWriter's slot, under the job
// lock. begin opens PAP to target id (waiting out a query job), writes the
// PostScript header and fills t for job_pipe_begin_to: 0, or -1 when it is
// not shared or not heard. W-1090: for an ImageWriter (the LocalTalk Option
// Card) it writes nothing and fills t as the ImageWriter's own rip
// (job_pipe_target_t.iw), its colour from the card's word; the caller sets
// t->continuous. end (on the pipeline task, after the rip) ends the
// PostScript, gives EOF and waits for the printer (to the stall limit): 1 if
// the page printed. cancel gives EOF at once, from any task, without blocking.
int       laser_job_begin(int id, const char *name, job_pipe_target_t *t);
int       laser_job_end(int ok);
void      laser_job_cancel(void);
int       laser_job_active(void);
// W-1165: the test button stops a Mac's job the relay carries: the printer's connection is
// cancelled and the Mac's ends with it. 1 if there was one to stop. Any task, not blocking.
int       laser_relay_stop(void);
// W-1161: the relay's last connection, as the relay callback's end is called: the record it
// went to in *id, the jobs it carried (each ended by the Mac or cut), how many of them the
// printer answered, and in *gone whether the last was cut by its Mac vanishing.
int       laser_relay_last(int *id, int *answered, int *gone);
// The Mac's link (at_link_t) and the record of the job the relay callback's start is for.
void      laser_relay_job(int *link, int *id);
// W-1141: the job in progress has had a PostScript error back from the printer, which then
// reads the rest of the job and throws it away: its pages from here on do not print. Any task.
int       laser_job_ps_error(void);
// The test page (testpage.h, W-1140) to LaserWriter id, shared or not, under the
// job lock: the page drawn in its record's screen and gain and given to the
// PostScript stage as a phone's page is (lw_caps.h lw_tp_geom); info's printer,
// board and settings lines are the caller's, icon its AirPrint icon's name. 1
// if it printed. laser_job_cancel stops it.
int       laser_test_page(int id, const tp_info_t *info, const char *icon);
// W-1090: the test page to ImageWriter id (the LocalTalk Option Card), shared or not, under
// the job lock: the ImageWriter's page (info->geom, tp_iw_geom's, the caller's) through the
// ImageWriter's strips at top_margin (1/144 in, iw_stage_init's), in its record's screen and
// gain. 1 if it printed. laser_job_cancel stops it.
int       laser_iw_test_page(int id, const tp_info_t *info, int top_margin);
// W-1090: ImageWriter id's ribbon, settled from its card's words (lwc_iw_ribbon): -1 not
// known or no such ImageWriter, 0 black, 1 colour.
int       laser_iw_ribbon(int id);

// W-1099: turns LaserWriter id's start page on (1) or off (0) with a job
// that prints nothing (lw_start_page_job), on the laser task as a query is,
// and waits for the printer's answer, up to about 25 s: one waits out a busy
// printer for 8 s. The target's info, and its record (laser_cfg_t's
// queried), follows what the printer then says it does. Writes the printer's
// non-volatile memory, which wears: only on a change.
enum { LASER_SP_OK = 0, LASER_SP_BUSY, LASER_SP_REFUSED, LASER_SP_NO_ANSWER, LASER_SP_NOT_HEARD };
int       laser_set_start_page(int id, int on);

// GET /api/laser: what is heard, the targets and the last job's figures.
void      laser_json(char *buf, size_t cap);
// The "laser" member of /api/status: {"targets":N,"online":M,"job":bool}.
void      laser_status_json(char *buf, size_t cap);

// W-1088: what W-1082 kept in NVS ("laser"), for a board's first boot on the
// printer list: the shared LaserWriter, where it was heard (at_link_t, -1
// unknown), its query's answers and its screen. 0, or -1 with none shared.
typedef struct {
    uint8_t   name[33];          // Pascal, MacRoman
    int       link;
    int       have_info;
    lw_info_t info;
    char      dither[12];
    uint8_t   gain;
} laser_saved_t;
int       laser_saved(laser_saved_t *out);
