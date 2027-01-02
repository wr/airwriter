// SPDX-License-Identifier: GPL-3.0-or-later
//
// The printer list on the board (W-1088). printers_core holds the rules; this
// keeps the list in PSRAM under a mutex, stores it in NVS when it changes,
// puts each shared printer on AirPrint as its record says (the oldest port
// record at printer 0, every other shared record, port or AppleTalk, at 1 to
// IPP_PRINTERS-1; W-1116), and gives laser.c the AppleTalk printers.
//
// Locks: s_apply_mx, then s_mu, then laser.c's and ipp_server's own. With s_mu
// held only port_live is called back (live_fill), which takes nothing but
// printer_state's leaf mutex.
#include "printers.h"

#include <string.h>
#include <stdio.h>
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_partition.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "imagewriter.h"
#include "laser.h"
#include "printer_caps.h"
#include "lw_caps.h"
#include "lt_proto.h"
#include "ipp_req.h"
#include "at_printer.h"
#include "lw_core.h"
#include "logbook_core.h"

static const char *TAG = "printers";
static const char *NS = "printers";

enum { BLOB_MAX = 8 + PR_PART * sizeof(pr_rec_t) + PR_NOTES_MAX * sizeof(pr_note_t), SEEN_MAX = 4 + PR_MAX * 9 };

// Every shared record has an AirPrint slot (W-1116, R14): slot 0 is the oldest port record's
// alone and stays empty while that record is not shared (or there is none), so the other
// PR_SHARE_MAX records need slots of their own.
_Static_assert(IPP_PRINTERS >= PR_SHARE_MAX + 1,
               "slot 0 is the oldest port record's alone: a slot for every other shared printer");

_Static_assert(LWC_TARGETS >= PR_MAX, "laser.c follows every record that may be on AppleTalk");

// A shared record's AirPrint slot (1 to IPP_PRINTERS-1) as it is wanted, and as it was last
// put there: a LaserWriter's, or (W-1116) a port record's other than the oldest.
typedef struct {
    uint8_t   id, kind, legacy;     // id 0: empty; legacy: answers at ipp/laser (W-1082's)
    uint8_t   model;                // a port record's pr_model_t
    char      name[PR_NAME_MAX];
    char      info[3 * 32 + 1];     // a LaserWriter's NBP name, UTF-8
    char      uuid[46];
    lw_info_t lw;
} slot_t;

// In PSRAM: internal RAM is Wi-Fi's (docs/traps.md).
typedef struct {
    pr_list_t list, scratch;        // scratch: a post works on a copy, all or nothing
    uint8_t   blob[BLOB_MAX];          // what save() and load() work in
    uint8_t  *saved[PR_PARTS];      // each part as NVS holds it, BLOB_MAX, made as one is stored
    size_t    saved_n[PR_PARTS];    // 0: no such part in NVS; 1: not known, so written again
    uint8_t   seen[SEEN_MAX], seen_saved[SEEN_MAX];   // W-1098: key "seen", beside "list"
    size_t    seen_saved_n;
    slot_t    put;                     // others_apply's, under s_apply_mx: off its callers' stacks
    slot_t   *want[IPP_PRINTERS], *now[IPP_PRINTERS];  // slot_see(); [0] unused: slot 0 is s_slot0's
    laser_target_t targets[PR_MAX];
    lw_caps_t caps;
} big_t;
static big_t *s_big;
#define s_l (&s_big->list)

static SemaphoreHandle_t s_mu, s_apply_mx;
static printers_cfg_t    s_cfg;
static int               s_started;

// What printer 0 shows, as last put there: the oldest port record (pr_port), at ipp/print
// and (W-1116, R9) at its own ipp/p<id>, so the path a phone cached before the record was
// the oldest keeps routing. Written under s_mu.
typedef struct {
    int     on;
    uint8_t id;
    uint8_t kind;                   // pr_kind_t: an ImageWriter or a StyleWriter
    uint8_t model;
    char    name[PR_NAME_MAX];
    char    uuid[46];
    char    path[16];               // "ipp/p<id>"
} slot0_t;
static slot0_t s_slot0;
static int     s_slot0_known;

static void lock(void)   { xSemaphoreTake(s_mu, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_mu); }

// ------------------------------------------------------------- NVS

int printers_stored(void)
{
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READONLY, &h) != ESP_OK) return 0;
    size_t n = 0;
    int ok = nvs_get_blob(h, "list", NULL, &n) == ESP_OK && n > 0;
    nvs_close(h);
    return ok;
}

// Part 0 is "list" in nvs, the one key before a list could be longer than PR_PART. "list2" on
// are in an NVS of their own, MORE, because 24 KB has no room for them beside the rest: 32 KB of
// `storage` past the log, which nothing used and every board's table has. A factory reset erases
// nvs alone, so a list with no "list" takes MORE with it (load).
#define MORE "printers2"
enum { MORE_AT = LB_SECTORS * LB_SECTOR_BYTES, MORE_SIZE = 32 * 1024 };
static esp_partition_t s_more;      // size 0: none

static void more_start(void)
{
    const esp_partition_t *p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA,
                                                        ESP_PARTITION_SUBTYPE_DATA_SPIFFS, "storage");
    esp_err_t err = ESP_ERR_NOT_FOUND;
    if (p && p->size >= MORE_AT + MORE_SIZE) {
        s_more = *p;
        s_more.address += MORE_AT;
        s_more.size = MORE_SIZE;
        strlcpy(s_more.label, MORE, sizeof s_more.label);
        err = nvs_flash_init_partition_ptr(&s_more);
        if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
            err = nvs_flash_erase_partition_ptr(&s_more);
            if (err == ESP_OK) err = nvs_flash_init_partition_ptr(&s_more);
        }
    }
    if (err == ESP_OK) return;
    s_more.size = 0;
    ESP_LOGE(TAG, "nowhere to store printers past the first %d: %s", PR_PART, esp_err_to_name(err));
}

static esp_err_t part_open(int part, nvs_open_mode_t mode, nvs_handle_t *h)
{
    return part ? nvs_open_from_partition(MORE, NS, mode, h) : nvs_open(NS, mode, h);
}

// The printers past the first part, when the first is gone: erased, names and all.
static void more_forget(void)
{
    nvs_handle_t h;
    if (!s_more.size || part_open(1, NVS_READONLY, &h) != ESP_OK) return;   // never written
    nvs_close(h);
    esp_err_t err = nvs_flash_erase_partition_ptr(&s_more);
    if (err == ESP_OK) err = nvs_flash_init_partition_ptr(&s_more);
    if (err != ESP_OK) ESP_LOGE(TAG, "could not erase the old list: %s", esp_err_to_name(err));
}

static const char *part_key(int part)
{
    static const char *const key[] = { "list", "list2", "list3", "list4", "list5" };
    _Static_assert(sizeof key / sizeof key[0] == PR_PARTS, "a key for each part");
    return key[part];
}

// Part k is in NVS as blob[] has it.
static void saved_is(int k, size_t n)
{
    uint8_t **p = &s_big->saved[k];
    if (!*p) *p = heap_caps_malloc(BLOB_MAX, MALLOC_CAP_SPIRAM);
    if (*p) memcpy(*p, s_big->blob, n);
    s_big->saved_n[k] = *p ? n : 1;
}

// A newer firmware's list is in NVS: nothing here writes over it (review I1).
static int s_keep;

// 0 read; -1 none stored; -2 one stored that does not read back here (a
// newer firmware's sets s_keep).
static int load(pr_list_t *l)
{
    // Until read, a part may hold anything: with no first part to go with, save() drops it.
    for (int k = 1; k < PR_PARTS; k++) s_big->saved_n[k] = s_more.size ? 1 : 0;
    nvs_handle_t h;
    esp_err_t err = nvs_open(NS, NVS_READONLY, &h);
    if (err != ESP_OK) {
        if (err == ESP_ERR_NVS_NOT_FOUND) more_forget();
        return -1;
    }
    size_t n = 0;
    err = nvs_get_blob(h, "list", NULL, &n);
    if (err == ESP_OK && n > sizeof s_big->blob) {   // bigger than this firmware stores
        nvs_close(h);
        ESP_LOGW(TAG, "the stored list (%u bytes) is a newer firmware's", (unsigned)n);
        s_keep = 1;
        return -2;
    }
    n = sizeof s_big->blob;
    if (err == ESP_OK) err = nvs_get_blob(h, "list", s_big->blob, &n);
    if (err != ESP_OK) {
        nvs_close(h);
        if (err == ESP_ERR_NVS_NOT_FOUND) more_forget();
        return -1;
    }
    if (pr_load(l, s_big->blob, n)) {
        nvs_close(h);
        s_keep = pr_blob_newer(s_big->blob, n);
        ESP_LOGE(TAG, "the stored list (%u bytes) does not read back%s", (unsigned)n,
                 s_keep ? ": a newer firmware's, kept" : "");
        return -2;
    }
    nvs_close(h);
    saved_is(0, n);
    err = s_more.size ? part_open(1, NVS_READONLY, &h) : ESP_ERR_NVS_NOT_FOUND;
    int more = err == ESP_OK;
    for (int k = 1; k < PR_PARTS; k++) {
        n = sizeof s_big->blob;
        if (more) err = nvs_get_blob(h, part_key(k), s_big->blob, &n);
        if (err == ESP_ERR_NVS_NOT_FOUND) {
            s_big->saved_n[k] = 0;
            continue;
        }
        if (err == ESP_OK) saved_is(k, n);
        if (err == ESP_OK && !pr_load_part(l, s_big->blob, n)) continue;
        int newer = err == ESP_ERR_NVS_INVALID_LENGTH || (err == ESP_OK && pr_blob_newer(s_big->blob, n));
        s_keep |= newer;
        ESP_LOGE(TAG, "the stored list's part %d does not read back%s", k + 1,
                 newer ? ": a newer firmware's, kept" : "");
    }
    if (more) nvs_close(h);
    // W-1098: where each printer last answered, and its page count. Without
    // them (a list from before, or one that won't read) none is told renamed.
    if (nvs_open(NS, NVS_READONLY, &h) != ESP_OK) return 0;
    n = sizeof s_big->seen_saved;
    err = nvs_get_blob(h, "seen", s_big->seen_saved, &n);
    nvs_close(h);
    if (err == ESP_OK && !pr_seen_load(l, s_big->seen_saved, n)) s_big->seen_saved_n = n;
    else if (err == ESP_OK) ESP_LOGW(TAG, "the stored addresses (%u bytes) do not read back", (unsigned)n);
    return 0;
}

// W-1098's addresses, if they differ from what NVS holds. Under s_mu.
static void save_seen(void)
{
    size_t n = pr_seen_save(s_l, s_big->seen, sizeof s_big->seen);
    if (!n || (n == s_big->seen_saved_n && !memcmp(s_big->seen, s_big->seen_saved, n))) return;
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) != ESP_OK) return;
    esp_err_t err = nvs_set_blob(h, "seen", s_big->seen, n);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "could not store the addresses: %s", esp_err_to_name(err));
        return;
    }
    memcpy(s_big->seen_saved, s_big->seen, n);
    s_big->seen_saved_n = n;
}

// Stores each part of the list that differs from what NVS holds, first to last, then drops
// the parts past its end: a removal moves records down a part, so one cut short by a power
// loss leaves a record in two parts (pr_load_part), never in none. Under s_mu.
static void save(void)
{
    if (s_keep) return;
    save_seen();
    nvs_handle_t h;
    esp_err_t err = ESP_OK;
    for (int k = 0; k < PR_PARTS && err == ESP_OK; k++) {
        size_t n = pr_save_part(s_l, k, s_big->blob, sizeof s_big->blob);
        if (n == s_big->saved_n[k] && (!n || !memcmp(s_big->blob, s_big->saved[k], n))) continue;
        if (!n && !k) return;
        err = part_open(k, NVS_READWRITE, &h);
        if (err != ESP_OK) break;
        err = n ? nvs_set_blob(h, part_key(k), s_big->blob, n) : nvs_erase_key(h, part_key(k));
        if (!n && err == ESP_ERR_NVS_NOT_FOUND) err = ESP_OK;
        if (err == ESP_OK) err = nvs_commit(h);
        nvs_close(h);
        if (err != ESP_OK) break;
        if (n) saved_is(k, n);
        else s_big->saved_n[k] = 0;
    }
    if (err != ESP_OK) ESP_LOGE(TAG, "could not store the list: %s", esp_err_to_name(err));
}

// ------------------------------------------------------------- the port's slot

// The printer list's links and at_printer's.
// W-1186: a cable record's link is its port's cable: port 1 J2's, port 2 (or not known) J4's.
static int at_link_of(const pr_rec_t *r)
{
    switch (r->where) {
    case PR_WHERE_CABLE:   return r->port == 1 ? AT_LINK_CABLE_P1 : AT_LINK_CABLE;
    case PR_WHERE_NETWORK: return AT_LINK_RADIO;
    case PR_WHERE_TUNNEL:  return AT_LINK_TUNNEL;
    case PR_WHERE_ZONE:    return AT_LINK_ZONE;
    default:               return -1;
    }
}

static pr_where_t where_of(int at_link)
{
    switch (at_link) {
    case AT_LINK_TUNNEL: return PR_WHERE_TUNNEL;
    case AT_LINK_ZONE:   return PR_WHERE_ZONE;
    case AT_LINK_RADIO:  return PR_WHERE_NETWORK;
    default:             return PR_WHERE_CABLE;
    }
}

// The port a cable link is on (1 J2, 2 J4), 0 for a link that is no cable.
static int cable_port_of(int at_link)
{
    int sock = at_link_cable_sock(at_link);
    return sock < 0 ? 0 : sock + 1;
}

// The record id and slot a job's sink carries in its ctx (laser_job_begin, main's
// doc_begin, ipp_server_job_done_for).
static void *slot_ctx(int slot, int id) { return (void *)(intptr_t)(slot << 8 | id); }

// A port record's AirPrint capabilities: an ImageWriter's or a StyleWriter's by model; NULL
// for a record that is neither, or a StyleWriter model with none (not shared).
static const printer_caps_t *port_caps(int kind, int model)
{
    if (kind == PR_KIND_STYLEWRITER) return sw_caps(pr_model_to_sw((pr_model_t)model));
    if (kind == PR_KIND_QDLASER) return qd_caps(pr_model_to_qd((pr_model_t)model));
    if (kind == PR_KIND_IMAGEWRITER) return printer_caps_imagewriter_model(model);
    return NULL;
}

// Printer 0 as the record says. Under s_mu.
static void slot0_want(slot0_t *w)
{
    memset(w, 0, sizeof *w);
    const pr_rec_t *p = pr_port(s_l);
    if (!p || !p->shared || !port_caps(p->kind, p->model)) return;
    w->on = 1;
    w->id = p->id;
    w->kind = p->kind;
    w->model = p->model;
    snprintf(w->name, sizeof w->name, "%s", p->name);
    snprintf(w->uuid, sizeof w->uuid, "%s", p->uuid);
    snprintf(w->path, sizeof w->path, "ipp/p%u", p->id);
}

static void slot0_cfg(const slot0_t *w, ipp_printer_cfg_t *c)
{
    const printer_caps_t *caps = port_caps(w->kind, w->model);
    *c = (ipp_printer_cfg_t){ .resource = "ipp/print", .legacy_resource = w->path,
                              .name = w->name, .info = caps->make_model, .uuid = w->uuid,
                              .caps = caps,
                              .icon = pr_icon(w->kind, w->model, NULL),
                              .sink = s_cfg.port_sink };
    c->sink.ctx = slot_ctx(0, w->id);
}

const ipp_printer_cfg_t *printers_port_ipp(void)
{
    static ipp_printer_cfg_t c;
    if (!s_started) return NULL;
    xSemaphoreTake(s_apply_mx, portMAX_DELAY);
    lock();
    slot0_want(&s_slot0);
    unlock();
    s_slot0_known = 1;
    if (s_slot0.on) slot0_cfg(&s_slot0, &c);
    int on = s_slot0.on;
    xSemaphoreGive(s_apply_mx);
    return on ? &c : NULL;
}

// A slot of want[] or now[]: empty until one is made for it (slot_make), and kept after.
static const slot_t *slot_see(slot_t *const *a, int k)
{
    static const slot_t none;
    return a[k] ? a[k] : &none;
}

static slot_t *slot_make(slot_t **a, int k)
{
    if (!a[k]) a[k] = heap_caps_calloc(1, sizeof *a[k], MALLOC_CAP_SPIRAM);
    if (!a[k]) a[k] = calloc(1, sizeof *a[k]);
    if (!a[k]) ESP_LOGE(TAG, "no memory to share printer %d", k);
    return a[k];
}

// Whether a record takes one of slots 1 to IPP_PRINTERS-1: a shared, identified LaserWriter
// or (W-1090) AppleTalk ImageWriter, or (W-1116) a shared port record other than the oldest
// (slot 0's) that has capabilities.
static int wants_slot(const pr_rec_t *r)
{
    if (!r->shared) return 0;
    if (r->where == PR_WHERE_PORT) return r != pr_port(s_l) && port_caps(r->kind, r->model) != NULL;
    return (r->kind == PR_KIND_LASERWRITER || r->kind == PR_KIND_AT_IMAGEWRITER) && r->identified;
}

// What slots 1 to IPP_PRINTERS-1 should hold: a record keeps the slot it has; others take
// the lowest free one. Under s_mu.
static void others_want(void)
{
    slot_t **want = s_big->want, **now = s_big->now;
    for (int k = 1; k < IPP_PRINTERS; k++) if (want[k]) memset(want[k], 0, sizeof *want[k]);
    for (int pass = 0; pass < 2; pass++) {
        for (int i = 0; i < s_l->n; i++) {
            const pr_rec_t *r = &s_l->r[i];
            if (!wants_slot(r)) continue;
            int k = 0, placed = 0;
            for (int j = 1; j < IPP_PRINTERS; j++) placed |= slot_see(want, j)->id == r->id;
            if (placed) continue;
            for (int j = 1; j < IPP_PRINTERS && !k; j++)
                if (pass == 0 ? slot_see(now, j)->id == r->id : !slot_see(want, j)->id) k = j;
            if (!k) continue;
            slot_t *w = slot_make(want, k);
            if (!w) return;
            w->id = r->id;
            w->kind = r->kind;
            w->model = r->model;
            snprintf(w->name, sizeof w->name, "%s", r->name);
            snprintf(w->uuid, sizeof w->uuid, "%s", r->uuid);
            if (r->kind == PR_KIND_LASERWRITER) {
                w->legacy = r->ipp_laser;
                nbp_utf8(w->info, sizeof w->info, r->nbp);
                w->lw = r->lw;
            }
        }
    }
}

// A record's slot as last put on AirPrint: 0 the oldest port record's, 1.. the others',
// -1 none (not shared, or its change still waits for a job). Under s_mu.
static int slot_of(int id)
{
    if (s_slot0.on && s_slot0.id == id) return 0;
    for (int k = 1; k < IPP_PRINTERS; k++) if (slot_see(s_big->now, k)->id == id) return k;
    return -1;
}

// The targets laser.c serves: every AppleTalk printer, with the slot it has.
// Under s_mu.
static int targets_fill(void)
{
    int n = 0;
    for (int i = 0; i < s_l->n && n < PR_MAX; i++) {
        const pr_rec_t *r = &s_l->r[i];
        if (r->where == PR_WHERE_PORT) continue;
        if (r->kind != PR_KIND_LASERWRITER && r->kind != PR_KIND_AT_IMAGEWRITER) continue;
        laser_target_t *t = &s_big->targets[n++];
        memset(t, 0, sizeof *t);
        t->id = r->id;
        t->kind = r->kind == PR_KIND_LASERWRITER ? LASER_KIND_LW : LASER_KIND_IW;
        t->where = (int8_t)at_link_of(r);
        t->any_cable = r->where == PR_WHERE_CABLE && !r->port;
        t->slot = (int8_t)slot_of(r->id);
        memcpy(t->name, r->nbp, sizeof t->name);
        snprintf(t->dither, sizeof t->dither, "%s", r->dither);
        t->gain = r->gain;
        t->dark = (uint8_t)pr_dark(r);
        t->have_info = r->identified && r->kind == PR_KIND_LASERWRITER;
        t->info = r->lw;
    }
    return n;
}

// Slots 1 to IPP_PRINTERS-1 as wanted. How many changed. Under s_apply_mx.
static int others_apply(void)
{
    int changed = 0;
    slot_t *w = &s_big->put;
    for (int k = 1; k < IPP_PRINTERS; k++) {
        lock();
        *w = *slot_see(s_big->want, k);
        int same = !memcmp(w, slot_see(s_big->now, k), sizeof *w) || !slot_make(s_big->now, k);
        unlock();
        if (same) continue;
        esp_err_t err;
        if (w->id) {
            char own[16];
            snprintf(own, sizeof own, "ipp/p%u", w->id);
            ipp_printer_cfg_t c = { .resource = own, .name = w->name, .uuid = w->uuid };
            if (w->kind == PR_KIND_LASERWRITER) {
                // W-1082's LaserWriter keeps its path, so a Mac's queue for it still prints.
                if (w->legacy) {
                    c.resource = IPP_RESOURCE_LASER;
                    c.legacy_resource = own;
                }
                lw_caps_fill(&s_big->caps, &w->lw);    // s_apply_mx held: the scratch is ours
                c.caps = &s_big->caps.caps;
                c.info = w->info;
                c.icon = pr_icon(w->kind, w->model, &w->lw);
                c.sink = s_cfg.at_sink;
            } else if (w->kind == PR_KIND_AT_IMAGEWRITER) {
                // W-1090: an ImageWriter with the LocalTalk Option Card, as an ImageWriter II
                // (an LQ's card says nothing that tells them apart), printing over AppleTalk.
                // Its colour and ribbon follow the card's word (laser.c's push_states).
                c.caps = printer_caps_imagewriter_model(PR_MODEL_IW2);
                c.info = c.caps->make_model;
                c.icon = pr_icon(w->kind, w->model, NULL);
                c.sink = s_cfg.at_sink;
            } else {
                // W-1116: a port record, as slot 0's but at its own path.
                c.caps = port_caps(w->kind, w->model);
                c.info = c.caps->make_model;
                c.icon = pr_icon(w->kind, w->model, NULL);
                c.sink = s_cfg.port_sink;
            }
            c.sink.ctx = slot_ctx(k, w->id);
            err = ipp_server_set_printer(k, &c);
        } else {
            err = ipp_server_set_printer(k, NULL);
        }
        if (err == ESP_OK) {
            lock();
            *s_big->now[k] = *w;
            if (w->id && w->kind == PR_KIND_LASERWRITER) {    // W-1137: a Mac's Supply Levels
                const pr_seen_t *seen = pr_seen_of(s_l, w->id);
                ipp_server_set_supply_for(k, IPP_SUPPLY_TONER);
                ipp_server_set_pages_for(k, seen ? seen->pages : 0);
            }
            unlock();
            changed++;
        } else {
            ESP_LOGI(TAG, "printer %d changes after its job (%s)", k, esp_err_to_name(err));
        }
    }
    return changed;
}

void printers_apply(void)
{
    if (!s_started) return;
    xSemaphoreTake(s_apply_mx, portMAX_DELAY);
    slot0_t w;
    int changed = 0;
    lock();
    slot0_want(&w);
    others_want();
    // W-1116: a port record that became the oldest (the one before it was removed) is still
    // in its old slot. It leaves that slot before it takes slot 0, under the same Bonjour
    // name; slot 0 is cleared first, and while a job holds slot 0 nothing moves (the job's
    // end applies again), so the record stays reachable where it is meanwhile. While a job
    // holds its old slot instead, slot 0 is cleared and waits empty for it.
    int moving = s_slot0_known && w.on && slot_of(w.id) > 0;
    unlock();
    if (moving && ipp_server_set_printer(0, NULL) != ESP_OK) {
        ESP_LOGI(TAG, "the port's printer moves to printer 0 after printer 0's job");
    } else {
        if (moving) {
            lock();
            memset(&s_slot0, 0, sizeof s_slot0);
            unlock();
            changed++;
        }
        if (s_slot0_known) changed += others_apply();   // ipp_server is up (printers_port_ipp)
        lock();
        int held = w.on && slot_of(w.id) > 0;      // its old slot's job keeps it there
        unlock();
        if (held) {
            ESP_LOGI(TAG, "the port's printer moves to printer 0 after its job");
        } else if (!s_slot0_known || memcmp(&w, &s_slot0, sizeof w)) {
            ipp_printer_cfg_t c;
            if (w.on) slot0_cfg(&w, &c);
            esp_err_t err = ipp_server_set_printer(0, w.on ? &c : NULL);
            if (err == ESP_OK) {
                lock();
                s_slot0 = w;
                unlock();
                s_slot0_known = 1;
                changed++;
            } else {
                ESP_LOGI(TAG, "the port's printer changes after its job (%s)", esp_err_to_name(err));
            }
        }
    }
    lock();
    int n = targets_fill();
    unlock();
    laser_set_targets(s_big->targets, n);         // s_apply_mx keeps targets[] ours
    xSemaphoreGive(s_apply_mx);
    // A slot put, moved or taken off starts with no state: what each port slot says is
    // pushed again (the slot's change may have waited for a job, with nothing else to push).
    if (changed && s_cfg.placed) s_cfg.placed();
}

// ------------------------------------------------------------- start

static void migrate(pr_legacy_t *o)
{
    char uuid[46];
    ipp_server_legacy_uuid(uuid);
    o->uuid = uuid;
    laser_saved_t *ls = heap_caps_calloc(1, sizeof *ls, MALLOC_CAP_SPIRAM);
    if (ls && laser_saved(ls) == 0) {
        o->laser_shared = 1;
        o->laser_nbp = ls->name;
        o->laser_link = ls->link;
        o->laser_info = ls->have_info ? &ls->info : NULL;
        o->laser_dither = ls->dither;
        o->laser_gain = ls->gain;
    }
    pr_migrate(s_l, o);
    for (int i = 0; i < s_l->n; i++)
        ESP_LOGI(TAG, "carried over: printer %d, %s (%s), %s", s_l->r[i].id,
                 pr_kind_name(s_l->r[i].kind), pr_where_name(s_l->r[i].where),
                 s_l->r[i].shared ? "shared" : "not shared");
    free(ls);
}

// A record of `kind` left on Atkinson, the default before, moves to blue noise, once: `key` in
// NVS says it has, so a screen picked afterwards stays picked. "w1174" the QuickDraw
// LaserWriters, "w1177" the StyleWriters. A list a newer firmware wrote is left alone (s_keep).
static void screens_once(const char *key, int kind, const char *what)
{
    if (s_keep) return;
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) != ESP_OK) return;
    uint8_t done = 0;
    if (nvs_get_u8(h, key, &done) != ESP_OK || !done) {
        int n = pr_to_bluenoise(s_l, kind);
        if (n) {
            ESP_LOGI(TAG, "%d %s%s now print%s in blue noise", n, what,
                     n == 1 ? "" : "s", n == 1 ? "s" : "");
            save();
        }
        if (nvs_set_u8(h, key, 1) == ESP_OK) nvs_commit(h);
    }
    nvs_close(h);
}

// W-1090: AppleTalk ImageWriters a board found before it could share them are shared, once:
// "w1090" in NVS says it has, so one unshared afterwards stays unshared.
static void at_imagewriters_once(void)
{
    if (s_keep) return;
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) != ESP_OK) return;
    uint8_t done = 0;
    if (nvs_get_u8(h, "w1090", &done) != ESP_OK || !done) {
        int n = pr_share_at_imagewriters(s_l);
        if (n) {
            ESP_LOGI(TAG, "%d AppleTalk ImageWriter%s now shared", n, n == 1 ? "" : "s");
            save();
        }
        if (nvs_set_u8(h, "w1090", 1) == ESP_OK) nvs_commit(h);
    }
    nvs_close(h);
}

esp_err_t printers_start(const printers_cfg_t *cfg)
{
    s_big = heap_caps_calloc(1, sizeof *s_big, MALLOC_CAP_SPIRAM);
    if (!s_big) s_big = calloc(1, sizeof *s_big);
    s_mu = xSemaphoreCreateMutex();
    s_apply_mx = xSemaphoreCreateMutex();
    if (!s_big || !s_mu || !s_apply_mx) return ESP_ERR_NO_MEM;
    s_cfg = *cfg;

    more_start();
    int rc = load(s_l);
    if (rc == 0) {
        // The MAC and epoch are the board's, whatever the blob said.
        memcpy(s_l->mac, cfg->mac, sizeof s_l->mac);
        s_l->epoch = cfg->epoch;
        ESP_LOGI(TAG, "%u printer%s", s_l->n, s_l->n == 1 ? "" : "s");
    } else {
        pr_init(s_l, cfg->mac, cfg->epoch);
        // A list this firmware can't read: the board's settings from before
        // the list are still in NVS, so its printers come back from them, the
        // port's under its old uuid (a newer firmware's list stays as it is).
        if (cfg->updated_board || rc == -2) {
            pr_legacy_t o = cfg->legacy;
            migrate(&o);
        } else {
            ESP_LOGI(TAG, "no printers yet");
        }
        save();
    }
    // W-1179: rev 2026.11's two printer sockets; every other board has one.
    s_l->n_ports = cfg->n_ports > 1 ? 2 : 1;
    s_l->port_names = cfg->port_names ? 1 : 0;
    screens_once("w1174", PR_KIND_QDLASER, "QuickDraw LaserWriter");
    screens_once("w1177", PR_KIND_STYLEWRITER, "StyleWriter");
    at_imagewriters_once();
    s_started = 1;
    return ESP_OK;
}

// ------------------------------------------------------------- the port

static pr_live_t s_live[PR_MAX];

static int n_socks(void) { return s_l->n_ports > 1 ? 2 : 1; }

// The record socket k's job was sent to (cfg.port_job), 0 for none.
static int sock_job(int k)
{
    return s_cfg.port_job ? s_cfg.port_job(k) : 0;
}

// Every record's live state; each socket's from main, to the one record it belongs to
// (pr_port_live_job: the record its job was sent to, else pr_port_live_id, W-1116): every
// other port record is offline. Under s_mu.
static void live_fill(void)
{
    memset(s_live, 0, sizeof s_live);
    for (int k = 0; k < n_socks(); k++) {
        int i = pr_index(s_l, pr_port_live_job(s_l, k, sock_job(k)));
        if (i >= 0 && s_cfg.port_live) s_cfg.port_live(k, &s_live[i]);
    }
    for (int i = 0; i < s_l->n; i++) {
        const pr_rec_t *r = &s_l->r[i];
        if (r->where == PR_WHERE_PORT) continue;
        laser_state_t st;
        if (laser_state(r->id, &st)) continue;
        s_live[i] = (pr_live_t){ .present = st.online, .ready = st.ready, .printing = st.printing,
                                 .attention = st.stopped };
        if (r->kind == PR_KIND_AT_IMAGEWRITER) {     // W-1090: its ribbon, from its card's words
            int rb = laser_iw_ribbon(r->id);
            s_live[i].ribbon = rb < 0 ? 0 : rb ? 2 : 1;
        }
    }
}

// W-1179: before an answer on a socket, whether a printer shows itself on each (pr_port_up), so
// that a record the other socket's printer holds is not taken for a moved one. Under s_mu.
static void ups_fill(void)
{
    for (int k = 0; k < n_socks(); k++) {
        pr_live_t v = { 0 };
        if (pr_port_live_id(s_l, k) > 0 && s_cfg.port_live) s_cfg.port_live(k, &v);
        pr_port_up(s_l, k, v.present);
    }
}

// Under s_mu. W-1116: the printer on the port is the current record (pr_port_current, whose
// model answered last), not the oldest; a Something else record in the list silences the port
// whatever else is there (PORT_UNKNOWN_SAID), as the design's rule 1 says. W-1179: socket k's.
static port_mode_t mode_of(int k)
{
    if (pr_port_said_other(s_l, k)) return PORT_UNKNOWN_SAID;
    const pr_rec_t *p = pr_port_current(s_l, k);
    if (!p) return PORT_NONE;
    if (p->kind == PR_KIND_IMAGEWRITER) return PORT_IMAGEWRITER;
    if (p->kind == PR_KIND_STYLEWRITER) return PORT_STYLEWRITER;
    if (p->kind == PR_KIND_QDLASER) return PORT_QDLASER;
    return p->found_auto ? PORT_UNKNOWN_FOUND : PORT_UNKNOWN_SAID;
}

// Under s_mu. The record on the port's id (pr_port_current), 0 for none: a change of it, even
// within a family (the LQ for the II), is a change the board follows (its screen and gain, its
// name, what Macs are offered), so it is told (W-1116).
static int cur_id(int k)
{
    const pr_rec_t *p = pr_port_current(s_l, k);
    return p ? p->id : 0;
}

// Under s_mu: what socket k's answer moved. Either socket's current record may change (a
// printer moved from the other socket leaves it), so both are compared.
typedef struct { port_mode_t mode[2]; int id[2]; } port_snap_t;

static port_snap_t snap(void)
{
    port_snap_t a = { 0 };
    for (int k = 0; k < n_socks(); k++) { a.mode[k] = mode_of(k); a.id[k] = cur_id(k); }
    return a;
}

static int moved_since(const port_snap_t *b)
{
    int moved = 0;
    for (int k = 0; k < n_socks(); k++) {
        if (mode_of(k) == b->mode[k] && cur_id(k) == b->id[k]) continue;
        moved = 1;
        const pr_rec_t *p = pr_port_current(s_l, k);
        if (!p) continue;
        if (n_socks() > 1) ESP_LOGI(TAG, "port %d: printer %d, %s", k + 1, p->id, pr_kind_name(p->kind));
        else ESP_LOGI(TAG, "the port: printer %d, %s", p->id, pr_kind_name(p->kind));
    }
    return moved;
}

static void after_change(int notify)
{
    save();
    unlock();
    printers_apply();
    if (notify && s_cfg.changed) s_cfg.changed();
}

int printers_port_seen(int k, int iw_model, int ready)
{
    if (!s_started) return -1;
    pr_port_seen_t what = !ready ? PR_PORT_NOTHING
                        : iw_model == IW_MODEL_LQ ? PR_PORT_IWLQ
                        : iw_model == IW_MODEL_II ? PR_PORT_IW2 : PR_PORT_SILENT;
    lock();
    ups_fill();
    port_snap_t before = snap();
    int r = pr_port_seen(s_l, k, what);
    after_change(moved_since(&before));
    return r;
}

int printers_port_seen_qd(int k, uint8_t engine)
{
    if (!s_started) return -1;
    lock();
    ups_fill();
    port_snap_t before = snap();
    int r = pr_port_seen_qd(s_l, k, engine);
    after_change(moved_since(&before));
    return r;
}

void printers_port_clock_gone(int k)
{
    if (!s_started) return;
    lock();
    pr_port_clock_gone(s_l, k);
    unlock();
}

void printers_port_unrecognized(int k, int on)
{
    if (!s_started) return;
    lock();
    pr_port_unrecognized(s_l, k, on);
    unlock();
}

pr_model_t printers_port_picked(int k, pr_model_t want)
{
    if (!s_started) return PR_MODEL_NONE;
    lock();
    pr_model_t m = pr_port_picked(s_l, k, want);
    unlock();
    return m;
}

qd_model_t printers_port_qd_model(int k)
{
    if (!s_started) return QD_NONE;
    lock();
    const pr_rec_t *p = pr_port_current(s_l, k);
    qd_model_t m = p && p->kind == PR_KIND_QDLASER ? pr_model_to_qd((pr_model_t)p->model) : QD_NONE;
    unlock();
    return m;
}

int printers_port_seen_sw(int k, sw_model_t m)
{
    pr_model_t pm = pr_model_from_sw(m);
    if (!s_started || pm == PR_MODEL_NONE) return -1;
    lock();
    ups_fill();
    port_snap_t before = snap();
    int r = pr_port_seen_sw(s_l, k, pm);
    after_change(moved_since(&before));
    return r;
}

void printers_at_seen(int at_link, const uint8_t *name, const uint8_t *type, int twin)
{
    if (!s_started) return;
    lock();
    int before = s_l->n, ports = 0;
    for (int i = 0; i < s_l->n; i++) ports += s_l->r[i].where * 4 + s_l->r[i].port;
    int id = pr_at_seen_on(s_l, where_of(at_link), cable_port_of(at_link), name, type, 0, twin);
    int added = s_l->n != before;
    if (added) ESP_LOGI(TAG, "found: printer %d, %s", id, pr_kind_name(pr_get(s_l, id)->kind));
    for (int i = 0; i < s_l->n && !added; i++) ports -= s_l->r[i].where * 4 + s_l->r[i].port;
    after_change(added || ports);            // W-1186: or its cable is in another port now
}

void printers_at_queried(int id, int ok, const lw_info_t *info, int at_link, uint16_t net,
                         uint8_t node, int32_t pages)
{
    if (!s_started) return;
    lock();
    int renamed = 0;
    if (ok && at_link >= 0) {
        live_fill();
        int to = pr_at_answered(s_l, id, where_of(at_link), net, node, pages, info, s_live);
        if (to >= 0 && to != id) {
            ESP_LOGI(TAG, "printer %d is printer %d renamed, at %u.%u, %ld pages", id, to,
                     (unsigned)net, (unsigned)node, (long)pages);
            id = to;
            renamed = 1;
        }
    }
    pr_rec_t *r = pr_get(s_l, id);
    int was = r && r->identified;
    pr_at_queried(s_l, id, ok, info);
    int now = r && pr_get(s_l, id) && pr_get(s_l, id)->identified;
    if (ok && pages >= 0)           // W-1137: a Mac's Supply Levels
        for (int k = 0; k < IPP_PRINTERS; k++)
            if (slot_see(s_big->now, k)->id == id) ipp_server_set_pages_for(k, pages);
    after_change(renamed || now != was);
}

void printers_offers(int at_link, int on, const char *host, lt_offers_t *o)
{
    memset(o, 0, sizeof *o);
    nbp_name(o->marker, host ? host : "");
    if (!s_started || !on) return;
    int ids[PR_MAX];
    char own[PR_NAME_MAX];
    lock();
    int n = pr_offers_on(s_l, where_of(at_link), cable_port_of(at_link), ids, PR_MAX);
    for (int k = 0; k < n; k++) {
        const pr_rec_t *r = pr_get(s_l, ids[k]);
        if (r->where == PR_WHERE_PORT) {
            // The port's one offer, under the name the Chooser and the queue have (W-1116).
            pr_chooser_name(s_l, own, sizeof own);
            nbp_name(o->own, own);
        } else if (o->n_rel < (int)(sizeof o->rel / sizeof o->rel[0])) {
            // W-1186: under the name this link has room for, and whose it is, for the relay.
            lt_offer_t *x = &o->rel[o->n_rel];
            if (!pr_offer_as(s_l, r->id, where_of(at_link), cable_port_of(at_link), x->obj)) continue;
            memcpy(x->type, r->nbp_type, sizeof x->type);
            o->ids[o->n_rel++] = r->id;
        }
    }
    // W-1193: the port's StyleWriters, for the adapter: each under its own name and its
    // driver's type.
    uint8_t sw[PR_SWA_MAX];
    int n_sw = pr_offers_swa(s_l, cable_port_of(at_link), sw);
    for (int k = 0; k < n_sw && o->n_swa < SWA_NAMES; k++) {
        swa_name_t *x = &o->swa[o->n_swa];
        if (!pr_offer_swa_as(s_l, sw[k], cable_port_of(at_link), x->obj, x->type)) continue;
        x->id = sw[k];
        o->n_swa++;
    }
    // W-1301: and its QuickDraw LaserWriters, for Apple's LaserWriter 300 driver.
    n_sw = pr_offers_lws(s_l, cable_port_of(at_link), sw);
    for (int k = 0; k < n_sw && o->n_lws < SWA_NAMES; k++) {
        swa_name_t *x = &o->lws[o->n_lws];
        if (!pr_offer_lws_as(s_l, sw[k], cable_port_of(at_link), x->obj, x->type)) continue;
        x->id = sw[k];
        o->n_lws++;
    }
    unlock();
}

static int offered_by(int (*offers)(const pr_list_t *, int, uint8_t *), int at_link, int id)
{
    if (!s_started) return 0;
    uint8_t ids[PR_SWA_MAX];
    int hit = 0;
    lock();
    int n = offers(s_l, cable_port_of(at_link), ids);
    for (int k = 0; k < n; k++) hit |= ids[k] == id;
    unlock();
    return hit;
}

int printers_swa_offered(int at_link, int id) { return offered_by(pr_offers_swa, at_link, id); }
int printers_lws_offered(int at_link, int id) { return offered_by(pr_offers_lws, at_link, id); }

int printers_rename(int id, const char *name)
{
    if (!s_started) return -1;
    lock();
    const pr_rec_t *r = pr_get(s_l, id);
    if (!r || r->where != PR_WHERE_PORT || r->kind != PR_KIND_STYLEWRITER) {
        unlock();
        return -1;
    }
    pr_rename(s_l, id, name);
    after_change(1);
    return 0;
}

int printers_test_target(int *port)
{
    *port = 0;
    if (!s_started) return -1;
    lock();
    live_fill();
    int id = pr_test_target(s_l, s_live);
    const pr_rec_t *r = id >= 0 ? pr_get(s_l, id) : NULL;
    // W-1090: a LaserWriter's page or an AppleTalk ImageWriter's; no other AppleTalk printer's.
    if (r && r->where != PR_WHERE_PORT && r->kind != PR_KIND_LASERWRITER &&
        r->kind != PR_KIND_AT_IMAGEWRITER)
        id = -1;
    *port = r && r->where == PR_WHERE_PORT;
    unlock();
    return id;
}

pr_test_kind_t printers_test_kind(int id)
{
    if (!s_started) return PR_TEST_NONE;
    lock();
    const pr_rec_t *r = pr_get(s_l, id);
    pr_test_kind_t k = PR_TEST_NONE;
    if (r && r->where == PR_WHERE_PORT) {
        switch (pr_family_of(r->kind)) {
        case PR_FAM_IMAGEWRITER: k = PR_TEST_IMAGEWRITER; break;
        case PR_FAM_STYLEWRITER: k = PR_TEST_STYLEWRITER; break;
        case PR_FAM_QDLASER:     k = PR_TEST_QDLASER; break;
        default:                 break;
        }
    } else if (r && r->kind == PR_KIND_LASERWRITER && r->identified) {
        k = PR_TEST_LASER;
    } else if (r && r->kind == PR_KIND_AT_IMAGEWRITER) {
        k = PR_TEST_AT_IMAGEWRITER;                 // W-1090
    }
    unlock();
    return k;
}

int printers_describe(int id, char *name, size_t ncap, char *product, size_t pcap,
                      char *version, size_t vcap)
{
    if (!s_started) return -1;
    lock();
    const pr_rec_t *r = pr_get(s_l, id);
    if (r) {
        snprintf(name, ncap, "%s", r->name);
        int lw = r->kind == PR_KIND_LASERWRITER;
        // W-1090: an AppleTalk ImageWriter is counted as the ImageWriter II its card fits
        // (stats-worker/models.js APPLETALK_IMAGEWRITERS).
        snprintf(product, pcap, "%s", lw ? r->lw.product
                                         : r->kind == PR_KIND_AT_IMAGEWRITER
                                               ? pr_model_name(PR_MODEL_IW2) : "");
        snprintf(version, vcap, "%s", lw ? r->lw.version : "");
    }
    unlock();
    return r ? 0 : -1;
}

port_mode_t printers_port_mode(int k)
{
    if (!s_started) return PORT_NONE;
    lock();
    port_mode_t m = mode_of(k);
    unlock();
    return m;
}

int printers_port_is_imagewriter(int k)
{
    return printers_port_mode(k) == PORT_IMAGEWRITER;
}

int printers_port_is_stylewriter(int k)
{
    return printers_port_mode(k) == PORT_STYLEWRITER;
}

int printers_port_shared(int k)
{
    if (!s_started) return 0;
    lock();
    const pr_rec_t *p = pr_port_current(s_l, k);
    int on = p && pr_family_of(p->kind) != PR_FAM_NONE && p->shared;
    unlock();
    return on;
}

int printers_port_record(int k)
{
    if (!s_started) return 0;
    lock();
    const pr_rec_t *p = pr_port_current(s_l, k);
    int id = p ? p->id : 0;
    unlock();
    return id;
}

pr_model_t printers_port_model(int k)     // socket k's ImageWriter's, else PR_MODEL_NONE
{
    if (!s_started) return PR_MODEL_NONE;
    lock();
    const pr_rec_t *p = pr_port_current(s_l, k);
    pr_model_t m = p && p->kind == PR_KIND_IMAGEWRITER ? (pr_model_t)p->model : PR_MODEL_NONE;
    unlock();
    return m;
}

sw_model_t printers_port_sw_model(int k)
{
    if (!s_started) return SW_NONE;
    lock();
    const pr_rec_t *p = pr_port_current(s_l, k);
    sw_model_t m = p && p->kind == PR_KIND_STYLEWRITER ? pr_model_to_sw((pr_model_t)p->model) : SW_NONE;
    unlock();
    return m;
}

void printers_port_listed(int *sw, int *iw1, int *sw1)
{
    int any_sw = 0, any_iw1 = 0, any_sw1 = 0;
    if (s_started) {
        lock();
        for (int i = 0; i < s_l->n; i++) {
            const pr_rec_t *r = &s_l->r[i];
            if (r->where != PR_WHERE_PORT) continue;
            any_sw  |= r->kind == PR_KIND_STYLEWRITER;
            any_iw1 |= r->model == PR_MODEL_IW1;
            any_sw1 |= r->model == PR_MODEL_SW1;
        }
        unlock();
    }
    if (sw) *sw = any_sw;
    if (iw1) *iw1 = any_iw1;
    if (sw1) *sw1 = any_sw1;
}

int printers_port_heard(int k)
{
    if (!s_started) return PR_HEARD_NONE;
    lock();
    int h = pr_port_heard(s_l, k);
    unlock();
    return h;
}

void printers_port_answered(int k, int heard)
{
    if (!s_started) return;
    lock();
    pr_port_answered(s_l, k, heard);         // not stored: nothing to save
    unlock();
}

// W-1116: a job, test page or cleaning for port record `id` goes to another's printer when
// another port record's printer is the one on the port (pr_port_absent): the one that answered
// last and is present. Reads the live state as printers_json does.
int printers_port_absent(int id)
{
    if (!s_started) return 0;
    lock();
    live_fill();
    int a = pr_port_absent(s_l, s_live, id);
    unlock();
    return a;
}

int printers_port_on_is_imagewriter(int k)
{
    if (!s_started) return 0;
    lock();
    live_fill();
    int on = pr_port_on(s_l, k, s_live);
    const pr_rec_t *r = on ? pr_get(s_l, on) : NULL;
    int iw = r && r->kind == PR_KIND_IMAGEWRITER;
    unlock();
    return iw;
}

pr_family_t printers_record_family(int id)
{
    if (!s_started) return PR_FAM_NONE;
    lock();
    const pr_rec_t *r = pr_get(s_l, id);
    pr_family_t f = r && r->where == PR_WHERE_PORT ? pr_family_of(r->kind) : PR_FAM_NONE;
    unlock();
    return f;
}

pr_family_t printers_port_family(int k)
{
    if (!s_started) return PR_FAM_NONE;
    lock();
    const pr_rec_t *p = pr_port_said_other(s_l, k) ? NULL : pr_port_current(s_l, k);
    pr_family_t f = p ? pr_family_of(p->kind) : PR_FAM_NONE;
    unlock();
    return f;
}

pr_model_t printers_record_model(int id)
{
    if (!s_started) return PR_MODEL_NONE;
    lock();
    const pr_rec_t *r = pr_get(s_l, id);
    pr_model_t m = r && r->where == PR_WHERE_PORT ? (pr_model_t)r->model : PR_MODEL_NONE;
    unlock();
    return m;
}

int printers_record_sock(int id)
{
    if (!s_started) return 0;
    lock();
    const pr_rec_t *r = pr_get(s_l, id);
    int k = r && r->where == PR_WHERE_PORT ? pr_port_sock(s_l, r) : 0;
    unlock();
    return k;
}

void printers_set_lt_port(int port)
{
    if (!s_started) return;
    lock();
    s_l->lt_port = (uint8_t)(port == 1 || port == 2 ? port : 0);
    unlock();
}

void printers_set_lt_socks(unsigned mask)
{
    if (!s_started) return;
    lock();
    s_l->lt_socks = (uint8_t)(mask & ((1u << PR_PORTS) - 1));
    unlock();
}

int printers_record_screen(int id, char *dither, size_t cap, int *gain)
{
    if (!s_started) return -1;
    lock();
    const pr_rec_t *r = pr_get(s_l, id);
    if (r && r->where != PR_WHERE_PORT) r = NULL;
    if (r) {
        snprintf(dither, cap, "%s", r->dither);
        *gain = r->gain;
    }
    unlock();
    return r ? 0 : -1;
}

int printers_record_dark(int id)
{
    if (!s_started) return 0;
    lock();
    const pr_rec_t *r = pr_get(s_l, id);
    int dark = r && r->where == PR_WHERE_PORT && pr_dark(r);
    unlock();
    return dark;
}

// W-1116: an ImageWriter job's gate (pr_job_gate) on what its own ESC ? and plain questions
// got, never the list's last answer: a printer that answered before the job and was unplugged
// must not end the job as "another printer", nor pass it. The list is read for the record alone.
pr_gate_t printers_job_gate(int id, int heard, pr_model_t heard_model, int line_up)
{
    if (!s_started) return PR_GATE_OTHER;
    lock();
    pr_gate_t g = pr_job_gate(s_l, id, heard, heard_model, line_up);
    unlock();
    return g;
}

void printers_port_set_sw_model(int k, int id, sw_model_t m)
{
    pr_model_t pm = pr_model_from_sw(m);
    if (!s_started || pm == PR_MODEL_NONE) return;
    lock();
    ups_fill();
    // The full sequence named `m` on the port for the record the person picked (W-1116, `id`):
    // that record takes it, and either way `m` is the printer on the port now (heard set). The
    // person asked, so the page and AirPrint are refreshed whether or not the model changed.
    port_snap_t before = snap();
    pr_port_sw_found(s_l, k, id, pm);
    moved_since(&before);
    after_change(1);
}

void printers_port_name(int k, char *out, size_t cap)
{
    if (cap) out[0] = '\0';
    if (!s_started) return;
    lock();
    const pr_rec_t *p = pr_port_current(s_l, k);
    if (p) snprintf(out, cap, "%s", p->name);
    unlock();
}

void printers_chooser_name(char *out, size_t cap)
{
    if (!s_started) {
        snprintf(out, cap, "AirWriter");
        return;
    }
    lock();
    pr_chooser_name(s_l, out, cap);
    unlock();
}

int printers_slot_of(int id)
{
    if (!s_started) return -1;
    lock();
    int k = slot_of(id);
    unlock();
    return k;
}

int printers_port_slots(printers_port_slot_t out[], int max)
{
    int n = 0;
    if (!s_started) return 0;
    lock();
    live_fill();
    for (int i = 0; i < s_l->n && n < max; i++) {
        const pr_rec_t *r = &s_l->r[i];
        if (r->where != PR_WHERE_PORT) continue;
        int k = slot_of(r->id);
        if (k < 0) continue;
        printers_port_slot_t *s = &out[n++];
        s->slot = (uint8_t)k;
        s->sock = (uint8_t)pr_port_sock(s_l, r);
        s->id = r->id;
        s->kind = r->kind;
        s->model = r->model;
        s->say = (uint8_t)pr_port_say_job(s_l, s_live, r->id, sock_job(s->sock));
    }
    unlock();
    return n;
}

int printers_port_screen(int k, char *dither, size_t cap, int *gain)
{
    if (!s_started) return -1;
    lock();
    const pr_rec_t *p = pr_port_current(s_l, k);
    if (p) {
        snprintf(dither, cap, "%s", p->dither);
        *gain = p->gain;
    }
    unlock();
    return p ? 0 : -1;
}

void printers_port_set_screen(const char *dither, int gain)
{
    if (!s_started) return;
    lock();
    pr_rec_t *p = (pr_rec_t *)pr_port_current(s_l, 0);
    if (p) {
        if (dither && dither[0]) snprintf(p->dither, sizeof p->dither, "%s", dither);
        if (gain >= 0 && gain <= 45) p->gain = (uint8_t)gain;
    }
    after_change(0);
}

// ------------------------------------------------------------- the page

void printers_json(char *buf, size_t cap)
{
    if (!s_started) {
        snprintf(buf, cap, "{\"printers\":[],\"notes\":[],\"max_shared\":%d}", PR_SHARE_MAX);
        return;
    }
    lock();
    live_fill();
    if (!pr_json(s_l, s_live, buf, cap)) snprintf(buf, cap, "{\"error\":\"too long\"}");
    unlock();
}

// W-1099: a LaserWriter's start page is set by a job to it, and its record
// follows the printer's answer (printers_at_queried) before this returns.
static int start_page(int id, int on, char *err, size_t cap)
{
    switch (laser_set_start_page(id, on)) {
    case LASER_SP_OK:
        return 0;
    case LASER_SP_BUSY:
        snprintf(err, cap, "The printer is busy. Try again when it’s done.");
        return 409;
    case LASER_SP_REFUSED:
        snprintf(err, cap, "The printer has a password, so AirWriter can’t change this.");
        return 403;
    default:
        snprintf(err, cap, "Can’t reach the printer. Check that it’s switched on.");
        return 502;
    }
}

// W-1103: one cleaning of a StyleWriter's print head, run by the board. Its
// answer is the status: 0; 409 when this StyleWriter is not the printer on the
// port (another port record's printer is, W-1116) or the printer can't be had now
// (a job, or the port still being looked at: the callback's sentence); or 502 for
// a printer that is off or has something to see to (no paper, a jam, the cover):
// the one sentence is true of both.
static int clean_head(int id, char *err, size_t cap)
{
    if (!s_cfg.clean) {
        snprintf(err, cap, "AirWriter can’t clean a print head.");
        return 501;
    }
    int rc = printers_port_absent(id) ? 409 : s_cfg.clean(id, err, cap);
    if (!rc || err[0]) return rc;
    // W-1116: this StyleWriter is not the printer on the port -- another port record's printer
    // is. Its cleaning would go to that printer, so it waits until it is plugged in again.
    if (rc == 409) {
        char name[PR_NAME_MAX] = "";
        lock();
        const pr_rec_t *r = pr_get(s_l, id);
        if (r) snprintf(name, sizeof name, "%s", r->name);
        unlock();
        // W-1179: with two ports, either takes it.
        snprintf(err, cap, n_socks() > 1 || s_l->port_names ? "Connect %s first."
                                                            : "Connect %s to the printer port first.", name);
    } else {
        snprintf(err, cap, "Couldn’t clean the print head. Check that the printer is on and ready.");
    }
    return rc;
}

int printers_post(const char *body, char *err, size_t cap)
{
    if (cap) err[0] = '\0';
    if (!s_started) {
        snprintf(err, cap, "AirWriter is starting up.");
        return 503;
    }
    pr_post_t o;
    lock();
    s_big->scratch = *s_l;
    if (pr_post(&s_big->scratch, body, &o)) {
        unlock();
        snprintf(err, cap, "%s", o.err);
        return 400;
    }
    *s_l = s_big->scratch;
    char dither[sizeof s_l->r[0].dither] = "";
    int gain = -1;
    const pr_rec_t *p = pr_port_current(s_l, 0);       // the old Printer pane's: port 1's
    int port_screen = o.screen_id >= 0 && p && p->id == o.screen_id;
    if (port_screen) {
        snprintf(dither, sizeof dither, "%s", p->dither);
        gain = p->gain;
    }
    after_change(o.changed);
    if (port_screen && s_cfg.port_screen) s_cfg.port_screen(dither, gain);
    if (o.look && s_cfg.look) s_cfg.look();
    if (o.model_id >= 0 && s_cfg.port_model) s_cfg.port_model(o.model_id);
    if (o.confirm_sw_id >= 0 && s_cfg.confirm_sw) s_cfg.confirm_sw(o.confirm_sw_id);
    if (o.start_page >= 0) return start_page(o.start_page_id, o.start_page, err, cap);
    if (o.clean_id >= 0) return clean_head(o.clean_id, err, cap);
    return 0;
}

void printers_status_json(char *buf, size_t cap)
{
    if (!s_started) {
        snprintf(buf, cap, "{\"count\":0,\"shared\":0,\"port\":\"none\"}");
        return;
    }
    static const char *const modes[] = { "none", "imagewriter", "unknown", "something_else",
                                         "stylewriter", "qdlaser" };
    _Static_assert(sizeof modes / sizeof modes[0] == PORT_QDLASER + 1, "a name for every port mode");
    lock();
    int shared = 0;
    for (int i = 0; i < s_l->n; i++) shared += s_l->r[i].shared;
    if (n_socks() > 1)
        snprintf(buf, cap, "{\"count\":%u,\"shared\":%d,\"notes\":%u,\"port\":\"%s\",\"port2\":\"%s\"}",
                 s_l->n, shared, s_l->n_notes, modes[mode_of(0)], modes[mode_of(1)]);
    else
        snprintf(buf, cap, "{\"count\":%u,\"shared\":%d,\"notes\":%u,\"port\":\"%s\"}", s_l->n,
                 shared, s_l->n_notes, modes[mode_of(0)]);
    unlock();
}
