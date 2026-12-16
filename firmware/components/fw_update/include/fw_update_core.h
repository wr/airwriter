// SPDX-License-Identifier: GPL-3.0-or-later
// The firmware-update core (W-1048), pure C: release versions, the manifest
// a release carries, the URLs built from it, and when auto-update acts. No
// ESP-IDF here; fw_update.c does the fetching, the flashing and the clock. And
// how an update takes the job lock.
//
// Nothing read from the network goes into a URL unchecked, and nothing here
// is trusted for safety: the image's signature, checked by esp_ota_end, is
// what decides whether it installs.
#pragma once
#include <stddef.h>
#include <stdint.h>

typedef struct { int maj, min, pat; } fwu_ver_t;

// 1 if `s` starts with vX.Y.Z (each part 1-4 digits) followed by its end or
// a '-' (git describe's dev suffix); otherwise 0, with 0.0.0 in `out`.
int fwu_parse_version(const char *s, fwu_ver_t *out);
// Exactly vX.Y.Z: what a release build's version reads.
int fwu_is_release(const char *s);
// A tag an owner may install by name: a release, or one with a -suffix of
// letters, digits and dots (a prerelease). Under 32 characters.
int fwu_valid_tag(const char *s);
// A release asset's file name: 1-64 of [A-Za-z0-9._-], not starting with '.'.
int fwu_valid_file(const char *s);
// 1 if `latest` is a release whose version is past `running`'s. A dev build
// past v0.1.0 (v0.1.0-3-g...) counts as v0.1.0, so v0.1.0 is not offered to it.
int fwu_newer(const char *latest, const char *running);

// W-1156: the first release with sign-in. A board with a password that runs
// it or later won't take an image older than it, which would come up with an
// open setup network and no sign-in. The release that first ships sign-in
// sets this to its own tag (AGENTS.md).
#define FWU_SIGNIN_FLOOR "v0.5.0"
// 1 when `running` reads at or past `floor` and `incoming` reads before it.
// A dev build below the floor has none, so a bench board moves between
// builds; an incoming version that doesn't read is left to the signature.
int fwu_floor_refuses(const char *running, const char *incoming, const char *floor);

typedef enum {
    FWU_M_OK,
    FWU_M_BAD,              // not a manifest, or a version or file name that fails the checks
    FWU_M_NO_TARGET,        // a good manifest with no image for this chip
} fwu_manifest_t;

// The release's airwriter.json, a flat object: {"version":"v0.1.1",
// "esp32s3":"airwriter-esp32s3.bin"}. `target` is the chip's name.
fwu_manifest_t fwu_parse_manifest(const char *json, const char *target,
                                  char *ver, size_t vcap, char *file, size_t fcap);

// Both return 0, leaving `out` unusable, if a part fails its check or the
// URL does not fit.
int fwu_manifest_url(char *out, size_t cap, const char *repo);
int fwu_asset_url(char *out, size_t cap, const char *repo, const char *tag, const char *file);

// The job lock, as an update takes it (main.c's). It is held by jobs, test pages and
// cleanings, and for moments with nothing printing: the port task's questions to the
// printer port, 0.25 s every 5 s or so while a listed StyleWriter doesn't answer, and 18.5 s
// for the one that resets it.
typedef struct {
    int  (*try_lock)(void);             // without waiting: 1 if taken
    void (*unlock)(void);
    int  (*job_on)(void);               // a job, test page or cleaning is under way
    int  (*job_waiting)(void);          // a job found the lock taken since the last clear
    void (*job_waiting_clear)(void);
    void (*rest)(uint32_t ms);
} fwu_gate_t;

typedef enum {
    FWU_GATE_TAKEN,         // the lock is the update's
    FWU_GATE_JOB,           // a job is on
    FWU_GATE_JOB_CAME,      // a job was turned away meanwhile and will ask again: it goes first
    FWU_GATE_HELD,          // no job, but the lock stayed taken for wait_ms
} fwu_gate_res_t;

// Takes the job lock for an update. A real job refuses it at once; a lock held with none on
// is waited for, up to wait_ms, with a look every FWU_GATE_REST_MS. It looks rather than
// queues on the lock, so a job that asks as the lock comes free is never behind the update.
// The lock is held on return only for FWU_GATE_TAKEN.
enum { FWU_GATE_REST_MS = 50 };
fwu_gate_res_t fwu_gate_take(const fwu_gate_t *g, uint32_t wait_ms);

typedef struct {
    int64_t first_s;        // after the first Wi-Fi join, the first check
    int64_t interval_s;     // between checks
    int64_t retry_s;        // after a check that failed
    int64_t idle_s;         // no job begun or ended for this long before an install
} fwu_timing_t;

// Times are uptime seconds; -1 is never.
typedef struct {
    int auto_on;            // the owner's setting
    int setup_mode;         // on the setup access point: no internet
    int key_ok;             // the running image is signed with the release key
    int on_trial;           // the last update is still being checked (W-1046)
    int busy;               // a job holds the job lock
    int running_release;    // the running version is a release, not a dev build
    int known_newer;        // the last check found a newer release
    int newer_rolled_back;  // and it is the version the bootloader last rolled back
    int install_tried;      // an install was tried since the last check
    int check_failed;       // the last check got no answer
    int stats_on;           // W-1161: Share anonymous statistics is checked
    int stats_any_build;    // a bench build with a statistics server of its own
    int stats_failed;       // the last report got no answer
    int stats_busy;         // a job is on, or an update or upload is running
    int64_t now_s, joined_s, last_check_s, last_job_s;
    int64_t last_stats_s;   // the last report tried, -1 none since the restart
} fwu_inputs_t;

typedef enum { FWU_WAIT, FWU_CHECK, FWU_INSTALL, FWU_STATS } fwu_action_t;

// What the task does now. Auto-update, when it is on: a check when one is
// due, an install when the board is idle. It never replaces a dev build,
// never retries the version that rolled back, and tries an install once per
// check; off, a person checks from the web page.
//
// W-1161: when auto-update has nothing to do, the statistics report, on the
// same clock: first_s after the join, then every interval_s (retry_s after
// one that failed), and only with no job for idle_s. It goes whether or not
// auto-update is on, and only from a release signed with the release key (or
// a bench build with a server of its own), so a dev build or a fork's is
// never counted as an AirWriter in use.
fwu_action_t fwu_policy(const fwu_inputs_t *in, const fwu_timing_t *tm);
