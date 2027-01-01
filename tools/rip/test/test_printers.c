// SPDX-License-Identifier: GPL-3.0-or-later
//
// The printer list (W-1088): what AirWriter offers over AirPrint and to old
// Macs is exactly the printers a person has, found or told. Naming, identity,
// sharing and its cap, notices, migration from a board before W-1088, and the
// stored form.
#include "test_util.h"
#include "printers_core.h"
#include "lw_caps.h"
#include "sw_model.h"
#include "sw_session.h"
#include "qd_model.h"
#include "qd_status.h"
#include "ipp_icons.h"
#include <stddef.h>
#include <stdlib.h>

static const uint8_t MAC[6] = { 0x10, 0xBD, 0xA3, 0x6E, 0x24, 0x34 };

static pr_list_t L;
static void fresh(void) { pr_init(&L, MAC, 1); }

// W-1116: an answer naming a model with no record makes one only when it comes twice in a
// row. The set-up for tests that want the record there: the second answer's return.
static int seen_iw(pr_port_seen_t what) { pr_port_seen(&L, 0, what); return pr_port_seen(&L, 0, what); }
static int seen_sw(pr_model_t m) { pr_port_seen_sw(&L, 0, m); return pr_port_seen_sw(&L, 0, m); }

static int notes_of(int kind)
{
    int c = 0;
    for (int i = 0; i < L.n_notes; i++) if (L.notes[i].kind == kind) c++;
    return c;
}

static const uint8_t *P(const char *s)      // a Pascal string from C, for tests
{
    static uint8_t b[8][34];
    static int k;
    uint8_t *o = b[k++ % 8];
    size_t n = strlen(s);
    o[0] = (uint8_t)n;
    memcpy(o + 1, s, n);
    return o;
}

static void test_port_identified(void)
{
    fresh();
    // W-1116: the same answer twice makes the record; one reply may be garbled.
    CHECK_EQ_INT(pr_port_seen(&L, 0, PR_PORT_IW2), PR_SEEN_AGAIN);
    CHECK_EQ_INT(L.n, 0);
    CHECK_EQ_INT(pr_port_heard(&L, 0), PR_HEARD_IMAGEWRITER);     // who answered follows at once
    int id = pr_port_seen(&L, 0, PR_PORT_IW2);
    CHECK(id >= 0);
    const pr_rec_t *r = pr_get(&L, id);
    CHECK_EQ_INT(r->where, PR_WHERE_PORT);
    CHECK_EQ_INT(r->kind, PR_KIND_IMAGEWRITER);
    CHECK_EQ_INT(r->model, PR_MODEL_IW2);
    CHECK(strcmp(r->name, "ImageWriter II") == 0);
    CHECK_EQ_INT(r->shared, 1);
    CHECK_EQ_INT(r->found_auto, 1);
    CHECK_EQ_INT(L.n_notes, 0);                             // it just appears in the list
    CHECK_EQ_INT(pr_port_seen(&L, 0, PR_PORT_IW2), id);
    CHECK_EQ_INT(L.n_notes, 0);
    CHECK_EQ_INT(L.n, 1);
}

static void test_port_silent(void)
{
    fresh();
    int id = pr_port_seen(&L, 0, PR_PORT_SILENT);
    const pr_rec_t *r = pr_get(&L, id);
    CHECK_EQ_INT(r->kind, PR_KIND_UNKNOWN);
    CHECK_EQ_INT(r->shared, 0);
    CHECK_EQ_INT(notes_of(PR_NOTE_UNKNOWN_PORT), 1);
    CHECK_EQ_INT(pr_set_shared(&L, id, 1), -1);       // nothing to print to yet
    CHECK_EQ_INT(pr_set_model(&L, id, PR_MODEL_IW1), 0);
    r = pr_get(&L, id);
    CHECK_EQ_INT(r->kind, PR_KIND_IMAGEWRITER);
    CHECK(strcmp(r->name, "ImageWriter") == 0);
    CHECK_EQ_INT(r->shared, 1);
    CHECK_EQ_INT(notes_of(PR_NOTE_UNKNOWN_PORT), 0);
    // "Something else": listed, not shared, and the port stays quiet.
    CHECK_EQ_INT(pr_set_model(&L, id, PR_MODEL_NONE), 0);
    CHECK_EQ_INT(pr_get(&L, id)->kind, PR_KIND_UNKNOWN);
    CHECK_EQ_INT(pr_get(&L, id)->shared, 0);
    CHECK_EQ_INT(pr_port_is_imagewriter(&L, 0), 0);
}

// W-1116: the printer port keeps a record for every model that answers on it, one per model,
// and the one that answered last is the one on the port. A different printer answering is
// that printer's record, never a notice, and the record it replaced is as it was.
static void test_port_two_records(void)
{
    fresh();
    int iw = seen_iw(PR_PORT_IW2);
    CHECK(iw >= 0);
    CHECK_EQ_INT(L.n, 1);
    CHECK_EQ_INT(pr_port_count(&L), 1);
    CHECK(pr_port_current(&L, 0) == pr_get(&L, iw));
    pr_rename(&L, iw, "Desk");
    CHECK_EQ_INT(pr_port_seen_sw(&L, 0, PR_MODEL_SW2), PR_SEEN_AGAIN);
    CHECK_EQ_INT(L.n, 1);
    CHECK(pr_port_current(&L, 0) == pr_get(&L, iw));          // no record answers: the oldest
    int sw = pr_port_seen_sw(&L, 0, PR_MODEL_SW2);
    CHECK(sw >= 0 && sw != iw);
    CHECK_EQ_INT(L.n, 2);
    CHECK_EQ_INT(pr_port_count(&L), 2);
    const pr_rec_t *r = pr_get(&L, sw);
    CHECK_EQ_INT(r->where, PR_WHERE_PORT);
    CHECK_EQ_INT(r->kind, PR_KIND_STYLEWRITER);
    CHECK_EQ_INT(r->model, PR_MODEL_SW2);
    CHECK(strcmp(r->name, "StyleWriter II") == 0);
    CHECK_EQ_INT(r->shared, 1);
    CHECK_EQ_INT(r->found_auto, 1);
    CHECK_EQ_INT(r->identified, 1);
    r = pr_get(&L, iw);                                     // the ImageWriter's, as it was
    CHECK_EQ_INT(r->kind, PR_KIND_IMAGEWRITER);
    CHECK_EQ_INT(r->model, PR_MODEL_IW2);
    CHECK_EQ_INT(r->shared, 1);
    CHECK(strcmp(r->name, "Desk") == 0);
    CHECK_EQ_INT(L.n_notes, 0);
    CHECK_EQ_INT(notes_of(PR_NOTE_CHANGED), 0);
    // The one on the port follows each answer; the oldest record stays pr_port's.
    CHECK(pr_port_current(&L, 0) == pr_get(&L, sw));
    CHECK(pr_port(&L) == pr_get(&L, iw));
    CHECK_EQ_INT(pr_port_heard(&L, 0), PR_HEARD_STYLEWRITER);
    CHECK_EQ_INT(pr_port_is_stylewriter(&L, 0), 1);
    CHECK_EQ_INT(pr_port_is_imagewriter(&L, 0), 0);
    CHECK_EQ_INT(pr_port_seen(&L, 0, PR_PORT_IW2), iw);        // a recorded model: at once
    CHECK(pr_port_current(&L, 0) == pr_get(&L, iw));
    CHECK_EQ_INT(pr_port_heard(&L, 0), PR_HEARD_IMAGEWRITER);
    CHECK_EQ_INT(pr_port_is_imagewriter(&L, 0), 1);
    CHECK_EQ_INT(pr_port_is_stylewriter(&L, 0), 0);
    CHECK_EQ_INT(pr_port_seen_sw(&L, 0, PR_MODEL_SW2), sw);
    CHECK(pr_port_current(&L, 0) == pr_get(&L, sw));
    CHECK_EQ_INT(L.n, 2);
    CHECK_EQ_INT(L.n_notes, 0);
    CHECK(pr_port_of(&L, PR_MODEL_IW2) == pr_get(&L, iw));
    CHECK(pr_port_of(&L, PR_MODEL_SW2) == pr_get(&L, sw));
    CHECK(pr_port_of(&L, PR_MODEL_IWLQ) == NULL);
    CHECK(pr_port_of(&L, PR_MODEL_NONE) == NULL);
    CHECK(pr_port_said_other(&L, 0) == NULL);
    // Which family answered last, for the record that must not hear the other's language.
    CHECK_EQ_INT(pr_port_other_family(&L, 0, PR_HEARD_IMAGEWRITER), 1);
    CHECK_EQ_INT(pr_port_other_family(&L, 0, PR_HEARD_STYLEWRITER), 0);
    pr_port_seen(&L, 0, PR_PORT_IW2);
    CHECK_EQ_INT(pr_port_other_family(&L, 0, PR_HEARD_IMAGEWRITER), 0);
    CHECK_EQ_INT(pr_port_other_family(&L, 0, PR_HEARD_STYLEWRITER), 1);
    // An ImageWriter LQ makes a third; an AppleTalk printer is not a port record.
    int lq = seen_iw(PR_PORT_IWLQ);
    CHECK(lq >= 0);
    CHECK_EQ_INT(pr_port_count(&L), 3);
    CHECK(pr_port_current(&L, 0) == pr_get(&L, lq));
    pr_at_seen(&L, PR_WHERE_CABLE, P("Office"), P("LaserWriter"), 0);
    CHECK_EQ_INT(pr_port_count(&L), 3);
    CHECK_EQ_INT(L.n, 4);
    // An answer of its own that names no model (a job that printed) keeps the one on the port;
    // one of the other family with no model named leaves the oldest as the port's.
    pr_port_answered(&L, 0, PR_HEARD_IMAGEWRITER);
    CHECK(pr_port_current(&L, 0) == pr_get(&L, lq));
    pr_port_answered(&L, 0, PR_HEARD_STYLEWRITER);
    CHECK_EQ_INT(pr_port_heard(&L, 0), PR_HEARD_STYLEWRITER);
    CHECK(pr_port_current(&L, 0) == pr_port(&L));
    pr_port_answered(&L, 0, PR_HEARD_NONE);                    // silence is not an answer
    CHECK_EQ_INT(pr_port_heard(&L, 0), PR_HEARD_STYLEWRITER);
    // The line down or nothing said changes no record.
    CHECK_EQ_INT(pr_port_seen(&L, 0, PR_PORT_NOTHING), pr_port_current(&L, 0)->id);
    CHECK_EQ_INT(pr_port_seen(&L, 0, PR_PORT_SILENT), pr_port_current(&L, 0)->id);
    CHECK_EQ_INT(L.n, 4);
    CHECK_EQ_INT(L.n_notes, 0);
    // The page: every port record with its own state, and no swap to confirm.
    pr_live_t live[PR_MAX];
    memset(live, 0, sizeof live);
    live[pr_index(&L, sw)].present = live[pr_index(&L, sw)].ready = 1;
    static char buf[4096];
    CHECK(pr_json(&L, live, buf, sizeof buf) > 0);
    CHECK(strstr(buf, "swapped") == NULL);
    CHECK(strstr(buf, "\"state\":\"ready\"") != NULL);
    CHECK(strstr(buf, "\"state\":\"attention\"") == NULL);
    CHECK(strstr(buf, "\"changed\"") == NULL);
    // Removing the record of the printer on the port: it comes back at the next two answers.
    CHECK_EQ_INT(pr_remove(&L, iw), 0);
    CHECK(pr_port(&L) == pr_get(&L, sw));                   // the oldest left
    CHECK_EQ_INT(pr_port_seen(&L, 0, PR_PORT_IW2), PR_SEEN_AGAIN);
    int again = pr_port_seen(&L, 0, PR_PORT_IW2);
    CHECK(again >= 0 && again != iw);
    CHECK_EQ_INT(pr_port_count(&L), 3);
    // Nothing answered yet: no family is the other.
    fresh();
    CHECK_EQ_INT(pr_port_other_family(&L, 0, PR_HEARD_IMAGEWRITER), 0);
    CHECK_EQ_INT(pr_port_other_family(&L, 0, PR_HEARD_STYLEWRITER), 0);
    CHECK(pr_port_current(&L, 0) == NULL);
    CHECK_EQ_INT(pr_port_count(&L), 0);
}

// A model with no record is believed only when it answers twice in a row, so a garbled reply
// never adds a printer. Any other answer in between starts it over; the line going down
// between the two (the cable moved) does not. Nothing of it is stored.
static void test_twice_seen(void)
{
    fresh();
    CHECK_EQ_INT(pr_port_seen(&L, 0, PR_PORT_IWLQ), PR_SEEN_AGAIN);
    CHECK_EQ_INT(L.n, 0);
    CHECK_EQ_INT(L.n_notes, 0);
    CHECK_EQ_INT(pr_port_seen(&L, 0, PR_PORT_IW2), PR_SEEN_AGAIN);     // another model: over again
    CHECK_EQ_INT(pr_port_seen(&L, 0, PR_PORT_IWLQ), PR_SEEN_AGAIN);
    CHECK_EQ_INT(L.n, 0);
    int lq = pr_port_seen(&L, 0, PR_PORT_IWLQ);
    CHECK(lq >= 0);
    CHECK_EQ_INT(pr_get(&L, lq)->model, PR_MODEL_IWLQ);
    CHECK_EQ_INT(L.n, 1);
    // A StyleWriter's answer resets an ImageWriter's, and the other way round.
    CHECK_EQ_INT(pr_port_seen(&L, 0, PR_PORT_IW2), PR_SEEN_AGAIN);
    CHECK_EQ_INT(pr_port_seen_sw(&L, 0, PR_MODEL_SWC2500), PR_SEEN_AGAIN);
    CHECK_EQ_INT(pr_port_seen(&L, 0, PR_PORT_IW2), PR_SEEN_AGAIN);
    CHECK_EQ_INT(pr_port_seen_sw(&L, 0, PR_MODEL_SWC2500), PR_SEEN_AGAIN);
    CHECK_EQ_INT(L.n, 1);
    // Nothing said with the line up is another answer; the line down is not one.
    CHECK_EQ_INT(pr_port_seen(&L, 0, PR_PORT_IW2), PR_SEEN_AGAIN);
    CHECK_EQ_INT(pr_port_seen(&L, 0, PR_PORT_SILENT), lq);
    CHECK_EQ_INT(pr_port_seen(&L, 0, PR_PORT_IW2), PR_SEEN_AGAIN);
    CHECK_EQ_INT(pr_port_seen(&L, 0, PR_PORT_NOTHING), lq);
    int iw = pr_port_seen(&L, 0, PR_PORT_IW2);
    CHECK(iw >= 0 && iw != lq);
    CHECK_EQ_INT(L.n, 2);
    // A recorded model needs no second answer.
    CHECK_EQ_INT(pr_port_seen(&L, 0, PR_PORT_IWLQ), lq);
    CHECK_EQ_INT(pr_port_seen(&L, 0, PR_PORT_IW2), iw);
    CHECK_EQ_INT(pr_port_seen_sw(&L, 0, PR_MODEL_SWC2500), PR_SEEN_AGAIN);
    int sw = pr_port_seen_sw(&L, 0, PR_MODEL_SWC2500);
    CHECK(sw >= 0);
    CHECK_EQ_INT(pr_port_seen_sw(&L, 0, PR_MODEL_SWC2500), sw);
    CHECK_EQ_INT(L.n, 3);
    CHECK_EQ_INT(L.n_notes, 0);
    // Not a StyleWriter model: ignored.
    CHECK_EQ_INT(pr_port_seen_sw(&L, 0, PR_MODEL_NONE), -1);
    CHECK_EQ_INT(pr_port_seen_sw(&L, 0, PR_MODEL_IW2), -1);
    CHECK_EQ_INT(L.n, 3);
    // The first answer is not stored: a restart between the two starts over.
    fresh();
    CHECK_EQ_INT(pr_port_seen(&L, 0, PR_PORT_IWLQ), PR_SEEN_AGAIN);
    static uint8_t buf[4096];
    size_t n = pr_save(&L, buf, sizeof buf);
    pr_list_t M;
    pr_init(&M, MAC, 1);
    CHECK_EQ_INT(pr_load(&M, buf, n), 0);
    CHECK_EQ_INT(pr_port_seen(&M, 0, PR_PORT_IWLQ), PR_SEEN_AGAIN);
    CHECK_EQ_INT(M.n, 0);
}

static void test_port_nothing(void)
{
    fresh();
    int id = seen_iw(PR_PORT_IW2);
    int notes = L.n_notes;
    CHECK_EQ_INT(pr_port_seen(&L, 0, PR_PORT_NOTHING), id);
    CHECK_EQ_INT(L.n, 1);
    CHECK_EQ_INT(L.n_notes, notes);
    // A silent printer where an ImageWriter was set up (an original that
    // never answers, a self-ID lost on the line) changes nothing either.
    CHECK_EQ_INT(pr_port_seen(&L, 0, PR_PORT_SILENT), id);
    CHECK_EQ_INT(pr_get(&L, id)->kind, PR_KIND_IMAGEWRITER);
    CHECK_EQ_INT(L.n_notes, notes);
}

static void test_at_laserwriter(void)
{
    fresh();
    int id = pr_at_seen(&L, PR_WHERE_NETWORK, P("Office"), P("LaserWriter"), 0);
    CHECK(id >= 0);
    CHECK_EQ_INT(pr_get(&L, id)->kind, PR_KIND_LASERWRITER);
    CHECK_EQ_INT(pr_get(&L, id)->identified, 0);
    CHECK_EQ_INT(pr_get(&L, id)->shared, 0);
    lw_info_t info;
    lw_info_default(&info);
    strcpy(info.product, "LaserWriter II NT");
    pr_at_queried(&L, id, 1, &info);
    const pr_rec_t *r = pr_get(&L, id);
    CHECK_EQ_INT(r->identified, 1);
    CHECK_EQ_INT(r->shared, 1);
    CHECK(strcmp(r->lw.product, "LaserWriter II NT") == 0);
    CHECK(strcmp(r->name, "Office") == 0);
    CHECK_EQ_INT(L.n_notes, 0);
    char want[46];
    lw_uuid(want, MAC, 1, P("Office"));
    CHECK(strcmp(r->uuid, want) == 0);
    // Asked again later: no re-share after the person unshared.
    pr_set_shared(&L, id, 0);
    pr_at_queried(&L, id, 1, &info);
    CHECK_EQ_INT(pr_get(&L, id)->shared, 0);
    CHECK_EQ_INT(L.n_notes, 0);
}

static void test_at_no_answer(void)
{
    fresh();
    int id = pr_at_seen(&L, PR_WHERE_CABLE, P("Back Room"), P("LaserWriter"), 0);
    pr_at_queried(&L, id, 0, NULL);
    pr_at_queried(&L, id, 0, NULL);
    CHECK_EQ_INT(notes_of(PR_NOTE_NO_ANSWER), 0);
    pr_at_queried(&L, id, 0, NULL);
    CHECK_EQ_INT(notes_of(PR_NOTE_NO_ANSWER), 1);
    CHECK_EQ_INT(pr_get(&L, id)->shared, 0);
    CHECK_EQ_INT(pr_use_anyway(&L, id), 0);
    const pr_rec_t *r = pr_get(&L, id);
    CHECK_EQ_INT(r->identified, 1);
    CHECK_EQ_INT(r->shared, 1);
    CHECK_EQ_INT(r->lw.page, LW_LETTER);
    CHECK_EQ_INT(r->lw.dpi, 300);
    CHECK_EQ_INT(r->lw.binary, 0);
    CHECK_EQ_INT(notes_of(PR_NOTE_NO_ANSWER), 0);
}

static void test_at_imagewriter(void)
{
    fresh();
    int id = pr_at_seen(&L, PR_WHERE_CABLE, P("Kitchen"), P("ImageWriter"), 0);
    CHECK_EQ_INT(pr_get(&L, id)->kind, PR_KIND_AT_IMAGEWRITER);
    CHECK_EQ_INT(pr_get(&L, id)->identified, 1);
    // W-1090: its type says what it is, so it is shared at once, as a LaserWriter is once it
    // answers its query; Share turns it off and on as any printer's.
    CHECK_EQ_INT(pr_get(&L, id)->shared, 1);
    CHECK_EQ_INT(pr_get(&L, id)->announced, 1);
    CHECK_EQ_INT(L.n_notes, 0);
    CHECK_EQ_INT(pr_set_shared(&L, id, 0), 0);
    CHECK_EQ_INT(pr_get(&L, id)->shared, 0);
    CHECK_EQ_INT(pr_set_shared(&L, id, 1), 0);
    CHECK_EQ_INT(pr_get(&L, id)->shared, 1);
    pr_post_t r;
    char body[64];
    snprintf(body, sizeof body, "{\"id\":%d,\"shared\":false}", id);
    CHECK_EQ_INT(pr_post(&L, body, &r), 0);
    CHECK_EQ_INT(pr_get(&L, id)->shared, 0);
    snprintf(body, sizeof body, "{\"id\":%d,\"shared\":true}", id);
    CHECK_EQ_INT(pr_post(&L, body, &r), 0);
    CHECK_EQ_INT(pr_get(&L, id)->shared, 1);
    // Heard again: the same record, still shared.
    CHECK_EQ_INT(pr_at_seen(&L, PR_WHERE_CABLE, P("Kitchen"), P("ImageWriter"), 0), id);
    CHECK_EQ_INT(pr_get(&L, id)->shared, 1);
    int ids[PR_MAX];
    CHECK_EQ_INT(pr_offers(&L, PR_WHERE_TUNNEL, ids, PR_MAX), 1);   // old Macs elsewhere see it
    // Other types are not printers AirWriter drives.
    CHECK_EQ_INT(pr_at_seen(&L, PR_WHERE_CABLE, P("Fred"), P("Workstation"), 0), -1);
}

// W-1090: a board found its AppleTalk ImageWriters before it could share them, and kept them
// unshared and announced. Once, at start, each is shared as one found now would be; with no
// room, the "too many" notice. Other printers' records are left as they are.
static void test_at_imagewriter_from_before(void)
{
    fresh();
    int a = pr_at_seen(&L, PR_WHERE_CABLE, P("Kitchen"), P("ImageWriter"), 0);
    int b = pr_at_seen(&L, PR_WHERE_TUNNEL, P("Den"), P("ImageWriter"), 0);
    int lw = pr_at_seen(&L, PR_WHERE_CABLE, P("Office"), P("LaserWriter"), 0);
    pr_get(&L, a)->shared = pr_get(&L, b)->shared = 0;   // as main left them
    CHECK_EQ_INT(pr_get(&L, lw)->shared, 0);             // its query has not answered
    CHECK_EQ_INT(pr_share_at_imagewriters(&L), 2);
    CHECK_EQ_INT(pr_get(&L, a)->shared, 1);
    CHECK_EQ_INT(pr_get(&L, b)->shared, 1);
    CHECK_EQ_INT(pr_get(&L, lw)->shared, 0);
    CHECK_EQ_INT(L.n_notes, 0);
    CHECK_EQ_INT(pr_share_at_imagewriters(&L), 0);       // nothing left to share

    // No room: PR_SHARE_MAX shared already, so the next gets the notice and stays unshared.
    fresh();
    char nm[8];
    for (int i = 0; i < PR_SHARE_MAX; i++) {
        snprintf(nm, sizeof nm, "IW %d", i);
        uint8_t ps[9] = { (uint8_t)strlen(nm) };
        memcpy(ps + 1, nm, ps[0]);
        CHECK(pr_get(&L, pr_at_seen(&L, PR_WHERE_CABLE, ps, P("ImageWriter"), 0))->shared);
    }
    int last = pr_at_seen(&L, PR_WHERE_CABLE, P("Kitchen"), P("ImageWriter"), 0);
    CHECK_EQ_INT(pr_get(&L, last)->shared, 0);           // the too-many notice already
    int notes = L.n_notes;
    pr_get(&L, last)->announced = 1;
    CHECK_EQ_INT(pr_share_at_imagewriters(&L), 0);
    CHECK_EQ_INT(pr_get(&L, last)->shared, 0);
    CHECK_EQ_INT(L.n_notes, notes);                      // one notice, not two
}

static void test_link_preference(void)
{
    fresh();
    int id = pr_at_seen(&L, PR_WHERE_TUNNEL, P("Office"), P("LaserWriter"), 0);
    CHECK_EQ_INT(pr_at_seen(&L, PR_WHERE_CABLE, P("office"), P("LaserWriter"), 0), id);
    CHECK_EQ_INT(pr_get(&L, id)->where, PR_WHERE_CABLE);
    CHECK_EQ_INT(pr_at_seen(&L, PR_WHERE_NETWORK, P("Office"), P("LaserWriter"), 0), id);
    CHECK_EQ_INT(pr_get(&L, id)->where, PR_WHERE_CABLE);
    CHECK_EQ_INT(L.n, 1);
}

static void test_skip_airwriter(void)
{
    fresh();
    CHECK_EQ_INT(pr_at_seen(&L, PR_WHERE_NETWORK, P("ImageWriter II"), P("ImageWriter"), 1), -1);
    CHECK_EQ_INT(L.n, 0);
}

static int shared_count(void)
{
    int c = 0;
    for (int i = 0; i < L.n; i++) c += L.r[i].shared;
    return c;
}

// A LaserWriter "LW <i>" on the network, found and its query answered. Its id.
static int add_lw(int i, const lw_info_t *info)
{
    char nm[8];
    snprintf(nm, sizeof nm, "LW %d", i);
    uint8_t ps[9] = { (uint8_t)strlen(nm) };
    memcpy(ps + 1, nm, ps[0]);
    int id = pr_at_seen(&L, PR_WHERE_NETWORK, ps, P("LaserWriter"), 0);
    pr_at_queried(&L, id, 1, info);
    return id;
}

// W-1116: PR_SHARE_MAX shared, any mix of the port's records and AppleTalk printers. The next
// identified printer is listed with the "too many" notice and shares once another stops.
static void test_cap(void)
{
    enum { N = PR_SHARE_MAX };
    fresh();
    lw_info_t info;
    lw_info_default(&info);
    int port = seen_iw(PR_PORT_IW2);
    int id[N];
    for (int i = 0; i < N; i++) id[i] = add_lw(i, &info);
    CHECK_EQ_INT(PR_SHARE_MAX, 32);
    CHECK_EQ_INT(shared_count(), N);
    CHECK_EQ_INT(pr_get(&L, port)->shared, 1);
    for (int i = 0; i < N - 1; i++) CHECK_EQ_INT(pr_get(&L, id[i])->shared, 1);
    CHECK_EQ_INT(pr_get(&L, id[N - 1])->shared, 0);
    CHECK_EQ_INT(notes_of(PR_NOTE_TOO_MANY), 1);
    CHECK_EQ_INT(pr_set_shared(&L, id[N - 1], 1), -1);
    char body[64];
    pr_post_t o;
    snprintf(body, sizeof body, "{\"id\":%d,\"shared\":true}", id[N - 1]);
    CHECK_EQ_INT(pr_post(&L, body, &o), -1);
    CHECK(strcmp(o.err, "You can share up to 32 printers.") == 0);
    // A shared record at the cap keeps its place through a model change: it is not one more.
    CHECK_EQ_INT(pr_set_model(&L, port, PR_MODEL_IWLQ), 0);
    CHECK_EQ_INT(pr_get(&L, port)->shared, 1);
    CHECK_EQ_INT(notes_of(PR_NOTE_TOO_MANY), 1);
    // A second port record counts like any other: listed, not shared, its notice.
    int second = pr_add_port(&L, PR_MODEL_IW2);
    CHECK(second >= 0);
    CHECK_EQ_INT(pr_get(&L, second)->shared, 0);
    CHECK_EQ_INT(notes_of(PR_NOTE_TOO_MANY), 2);
    CHECK_EQ_INT(pr_set_shared(&L, id[1], 0), 0);
    CHECK_EQ_INT(pr_set_shared(&L, id[N - 1], 1), 0);
    CHECK_EQ_INT(notes_of(PR_NOTE_TOO_MANY), 1);
    CHECK_EQ_INT(pr_set_shared(&L, second, 1), -1);
    CHECK_EQ_INT(shared_count(), N);

    // Two port records and N - 1 LaserWriters: both ports and all but one of them.
    fresh();
    int iw = seen_iw(PR_PORT_IW2), lq = seen_iw(PR_PORT_IWLQ);
    for (int i = 0; i < N - 1; i++) id[i] = add_lw(i, &info);
    CHECK_EQ_INT(shared_count(), N);
    CHECK_EQ_INT(pr_get(&L, iw)->shared, 1);
    CHECK_EQ_INT(pr_get(&L, lq)->shared, 1);
    for (int i = 0; i < N - 2; i++) CHECK_EQ_INT(pr_get(&L, id[i])->shared, 1);
    CHECK_EQ_INT(pr_get(&L, id[N - 2])->shared, 0);
    CHECK_EQ_INT(notes_of(PR_NOTE_TOO_MANY), 1);
}

// A list longer than PR_PART is stored in parts. Part 0 is one a firmware with room for 8
// reads (an OTA rollback), and the parts read back in order as the list they were.
static void test_store_parts(void)
{
    static uint8_t part[PR_PARTS][4096];
    size_t n[PR_PARTS];
    static pr_list_t M;
    lw_info_t info;
    lw_info_default(&info);
    fresh();
    seen_iw(PR_PORT_IW2);
    CHECK(pr_save_part(&L, 0, part[0], sizeof part[0]) > 0);
    CHECK_EQ_INT(pr_save_part(&L, 1, part[1], sizeof part[1]), 0);     // no second part
    while (L.n < PR_MAX) add_lw(L.n, &info);
    for (int k = 0; k < PR_PARTS; k++) CHECK((n[k] = pr_save_part(&L, k, part[k], sizeof part[k])) > 0);
    CHECK_EQ_INT(part[0][3], 8);
    CHECK_EQ_INT(part[PR_PARTS - 1][3], PR_MAX - (PR_PARTS - 1) * PR_PART);
    CHECK_EQ_INT(pr_save_part(&L, 1, part[1], n[1] - 1), 0);           // too small: nothing

    pr_init(&M, MAC, 1);
    CHECK_EQ_INT(pr_load(&M, part[0], n[0]), 0);
    CHECK_EQ_INT(M.n, 8);
    CHECK_EQ_INT(M.n_notes, L.n_notes);
    for (int k = 1; k < PR_PARTS; k++) CHECK_EQ_INT(pr_load_part(&M, part[k], n[k]), 0);
    CHECK_EQ_INT(M.n, PR_MAX);
    CHECK_EQ_INT(M.next_id, L.next_id);
    CHECK(memcmp(M.r, L.r, sizeof L.r) == 0);

    // Damaged, or a newer firmware's: refused, the list as it was.
    static uint8_t bad[4096];
    memcpy(bad, part[1], n[1]);
    bad[2] = PR_BLOB_VER + 1;
    static pr_list_t keep;
    pr_load(&M, part[0], n[0]);
    keep = M;
    CHECK_EQ_INT(pr_load_part(&M, bad, n[1]), -1);
    CHECK_EQ_INT(pr_load_part(&M, part[1], n[1] - 1), -1);
    CHECK(memcmp(&M, &keep, sizeof M) == 0);

    // A record removed and the power cut at each point of the writing, first part to last: what
    // is read back has every record that is left, once.
    static pr_list_t was;
    was = L;
    int gone = L.r[3].id;
    CHECK_EQ_INT(pr_remove(&L, gone), 0);
    for (int cut = 0; cut <= PR_PARTS; cut++) {
        pr_init(&M, MAC, 1);
        for (int k = 0; k < PR_PARTS; k++) {
            size_t m = pr_save_part(k < cut ? &L : &was, k, bad, sizeof bad);
            if (m) CHECK_EQ_INT(k ? pr_load_part(&M, bad, m) : pr_load(&M, bad, m), 0);
        }
        CHECK_EQ_INT(M.n, cut ? L.n : was.n);
        for (int i = 0; i < L.n; i++) CHECK(pr_get(&M, L.r[i].id) != NULL);
    }
}

// The settings page's reply holds the longest list there can be (webui.c's PRINTERS_JSON).
static void test_json_full(void)
{
    static char buf[24576];
    static pr_live_t live[PR_MAX];
    lw_info_t info;
    lw_info_default(&info);
    memset(info.product, '"', sizeof info.product - 1);     // each escaped, two bytes
    info.product[sizeof info.product - 1] = 0;
    fresh();
    while (L.n < PR_MAX) add_lw(L.n, &info);
    for (int i = 0; i < L.n; i++) {
        memset(L.r[i].name, '"', PR_NAME_MAX - 1);
        L.r[i].name[PR_NAME_MAX - 1] = 0;
        memset(L.r[i].nbp + 1, 0x8e, 32);       // MacRoman e acute: two bytes
        L.r[i].nbp[0] = 32;
    }
    size_t n = pr_json(&L, live, buf, sizeof buf);
    CHECK(n > 0 && n < sizeof buf);
    CHECK(strstr(buf, "\"max_shared\":32}") != NULL);
    printf("  34 printers' JSON: %zu bytes\n", n);
}

static void test_names_unique(void)
{
    fresh();
    int a = seen_iw(PR_PORT_IW2);
    int b = pr_at_seen(&L, PR_WHERE_CABLE, P("ImageWriter II"), P("ImageWriter"), 0);
    CHECK(strcmp(pr_get(&L, a)->name, "ImageWriter II") == 0);
    CHECK(strcmp(pr_get(&L, b)->name, "ImageWriter II 2") == 0);
    CHECK_EQ_INT(pr_rename(&L, a, "X"), 0);
    CHECK_EQ_INT(pr_rename(&L, b, "x"), 0);
    CHECK(strcmp(pr_get(&L, b)->name, "x 2") == 0);
    CHECK_EQ_INT(pr_rename(&L, b, ""), 0);                  // empty: back to its own
    CHECK(strcmp(pr_get(&L, b)->name, "ImageWriter II") == 0);
}

static void test_macroman_name(void)
{
    fresh();
    static const uint8_t nbp[] = { 10, 'C', 'a', 'f', 0x8E, ' ', 'L', 'a', 's', 'e', 'r' };
    int id = pr_at_seen(&L, PR_WHERE_CABLE, nbp, P("LaserWriter"), 0);
    CHECK(strcmp(pr_get(&L, id)->name, "Caf\xc3\xa9 Laser") == 0);
    CHECK_EQ_MEM(pr_get(&L, id)->nbp, nbp, sizeof nbp);
}

static void test_remove(void)
{
    fresh();
    lw_info_t info;
    lw_info_default(&info);
    int id = pr_at_seen(&L, PR_WHERE_CABLE, P("Kitchen"), P("LaserWriter"), 0);
    for (int i = 0; i < 3; i++) pr_at_queried(&L, id, 0, NULL);
    CHECK_EQ_INT(notes_of(PR_NOTE_NO_ANSWER), 1);
    CHECK_EQ_INT(pr_remove(&L, id), 0);
    CHECK(pr_get(&L, id) == NULL);
    CHECK_EQ_INT(L.n, 0);
    CHECK_EQ_INT(L.n_notes, 0);                             // its notes go with it
    int again = pr_at_seen(&L, PR_WHERE_CABLE, P("Kitchen"), P("LaserWriter"), 0);
    CHECK(again != id);
    pr_at_queried(&L, again, 1, &info);
    CHECK_EQ_INT(pr_get(&L, again)->shared, 1);             // found again: shared again

    // W-1116, R19: removing the record on the port forgets the port's last answer, so the
    // oldest record is the port's only until something answers; removing another port record
    // leaves the port's answer as it was.
    fresh();
    int iw2 = seen_iw(PR_PORT_IW2);
    int lq = seen_iw(PR_PORT_IWLQ);
    CHECK(pr_port_current(&L, 0) == pr_get(&L, lq));
    CHECK_EQ_INT(pr_remove(&L, iw2), 0);                    // not the one on the port
    CHECK_EQ_INT(pr_port_heard(&L, 0), PR_HEARD_IMAGEWRITER);
    CHECK(pr_port_current(&L, 0) == pr_get(&L, lq));
    int sw = seen_sw(PR_MODEL_SW2);
    CHECK(pr_port_current(&L, 0) == pr_get(&L, sw));
    CHECK_EQ_INT(pr_remove(&L, sw), 0);                     // the one on the port
    CHECK_EQ_INT(pr_port_heard(&L, 0), PR_HEARD_NONE);
    CHECK_EQ_INT(L.ports[0].heard_model, 0);
    CHECK(pr_port_current(&L, 0) == pr_get(&L, lq));           // the oldest, until something answers
    CHECK_EQ_INT(pr_port_other_family(&L, 0, PR_HEARD_IMAGEWRITER), 0);
}

// W-1186: rev 2026.11's two LocalTalk ports are two networks. A LaserWriter on each, both with
// the name they shipped with, are two records, each with its port, its own UUID and its own
// name on phones; one whose cable moves to the other port keeps its record.
static void test_two_cables(void)
{
    fresh();
    lw_info_t info;
    lw_info_default(&info);
    // A list from before, or a board that names no port: not known until it is heard.
    int a = pr_at_seen(&L, PR_WHERE_CABLE, P("LaserWriter"), P("LaserWriter"), 0);
    CHECK_EQ_INT(pr_get(&L, a)->port, 0);
    CHECK_EQ_INT(pr_at_seen_on(&L, PR_WHERE_CABLE, 1, P("LaserWriter"), P("LaserWriter"), 0, 0), a);
    CHECK_EQ_INT(pr_get(&L, a)->port, 1);
    CHECK_EQ_INT(L.n, 1);
    pr_at_queried(&L, a, 1, &info);
    // The same name on port 2 while port 1's still answers: a second printer.
    int b = pr_at_seen_on(&L, PR_WHERE_CABLE, 2, P("LaserWriter"), P("LaserWriter"), 0, 1);
    CHECK(b > 0 && b != a);
    CHECK_EQ_INT(L.n, 2);
    CHECK_EQ_INT(pr_get(&L, b)->port, 2);
    CHECK_EQ_INT(pr_get(&L, b)->where, PR_WHERE_CABLE);
    CHECK(strcmp(pr_get(&L, a)->uuid, pr_get(&L, b)->uuid) != 0);
    CHECK(strcmp(pr_get(&L, a)->name, pr_get(&L, b)->name) != 0);
    pr_at_queried(&L, b, 1, &info);
    // Each heard again is its own record, whichever answers first.
    CHECK_EQ_INT(pr_at_seen_on(&L, PR_WHERE_CABLE, 2, P("LaserWriter"), P("LaserWriter"), 0, 0), b);
    CHECK_EQ_INT(pr_at_seen_on(&L, PR_WHERE_CABLE, 1, P("LaserWriter"), P("LaserWriter"), 0, 1), a);
    CHECK_EQ_INT(L.n, 2);
    // Two of one name, and a link takes a name once: each is offered on the other's cable
    // under a name that is free there, so a Mac on either port reaches both. Port 1 has the
    // real "LaserWriter" (a), so b is "LaserWriter 2" there, its record's name; port 2 has the
    // real "LaserWriter" (b), where a's record name is that name, so a gets a number, and not
    // 2, which is b's name on the page: "LaserWriter 3". EtherTalk Macs see "LaserWriter" (a)
    // and "LaserWriter 2" (b), as the page and phones name them.
    int ids[8];
    uint8_t as[33];
    CHECK(!strcmp(pr_get(&L, a)->name, "LaserWriter"));
    CHECK(!strcmp(pr_get(&L, b)->name, "LaserWriter 2"));
    CHECK_EQ_INT(pr_offers_on(&L, PR_WHERE_CABLE, 1, ids, 8), 1);
    CHECK_EQ_INT(ids[0], b);
    CHECK(pr_offer_as(&L, b, PR_WHERE_CABLE, 1, as) && !memcmp(as, P("LaserWriter 2"), 14));
    CHECK_EQ_INT(pr_offer_as(&L, a, PR_WHERE_CABLE, 1, as), 0);     // on its own cable
    CHECK_EQ_INT(pr_offers_on(&L, PR_WHERE_CABLE, 2, ids, 8), 1);
    CHECK_EQ_INT(ids[0], a);
    CHECK(pr_offer_as(&L, a, PR_WHERE_CABLE, 2, as) && !memcmp(as, P("LaserWriter 3"), 14));
    CHECK_EQ_INT(pr_offers(&L, PR_WHERE_NETWORK, ids, 8), 2);
    CHECK(pr_offer_as(&L, a, PR_WHERE_NETWORK, 0, as) && !memcmp(as, P("LaserWriter"), 12));
    CHECK(pr_offer_as(&L, b, PR_WHERE_NETWORK, 0, as) && !memcmp(as, P("LaserWriter 2"), 14));
    // The person's own name for the second is the one Macs see too, where it is needed.
    CHECK_EQ_INT(pr_rename(&L, b, "Basement"), 0);
    CHECK(pr_offer_as(&L, b, PR_WHERE_CABLE, 1, as) && !memcmp(as, P("Basement"), 9));
    CHECK(pr_offer_as(&L, b, PR_WHERE_NETWORK, 0, as) && !memcmp(as, P("Basement"), 9));
    // Differently named, each is offered to the Macs on the other cable under its own name,
    // never on its own cable.
    int c = pr_at_seen_on(&L, PR_WHERE_CABLE, 2, P("Upstairs"), P("LaserWriter"), 0, 0);
    pr_at_queried(&L, c, 1, &info);
    CHECK_EQ_INT(pr_offers_on(&L, PR_WHERE_CABLE, 1, ids, 8), 2);
    CHECK(pr_offer_as(&L, c, PR_WHERE_CABLE, 1, as) && !memcmp(as, P("Upstairs"), 9));
    CHECK_EQ_INT(pr_offer_as(&L, c, PR_WHERE_CABLE, 2, as), 0);
    CHECK_EQ_INT(pr_offers_on(&L, PR_WHERE_CABLE, 2, ids, 8), 1);
    // The stored form: `where` is the cable for all three, so a firmware from before reads it,
    // and the port comes back.
    static uint8_t blob[4096];
    size_t n = pr_save(&L, blob, sizeof blob);
    CHECK(n > 0);
    static pr_list_t M2;
    pr_init(&M2, MAC, 1);
    CHECK_EQ_INT(pr_load(&M2, blob, n), 0);
    CHECK_EQ_INT(pr_get(&M2, a)->where, PR_WHERE_CABLE);
    CHECK_EQ_INT(pr_get(&M2, a)->port, 1);
    CHECK_EQ_INT(pr_get(&M2, b)->port, 2);
    CHECK_EQ_INT(pr_get(&M2, c)->port, 2);
    // The page's port is each record's own, not the one LocalTalk socket's.
    L.port_names = 1;
    L.lt_port = 1;
    pr_live_t live[PR_MAX] = { 0 };
    static char js[8192];
    CHECK(pr_json(&L, live, js, sizeof js) > 0);
    char want[64];
    snprintf(want, sizeof want, "{\"id\":%d,", b);
    const char *at = strstr(js, want);
    CHECK(at && strstr(at, "\"port\":2") && strstr(at, "\"port\":2") < strstr(at, "}"));
    L.port_names = 0;
    L.lt_port = 0;

    // One printer whose cable moves from port 1 to port 2 (port 1 quiet by then): its record
    // follows, with its identity.
    fresh();
    a = pr_at_seen_on(&L, PR_WHERE_CABLE, 1, P("Office"), P("LaserWriter"), 0, 0);
    pr_at_queried(&L, a, 1, &info);
    char uuid[46];
    snprintf(uuid, sizeof uuid, "%s", pr_get(&L, a)->uuid);
    CHECK_EQ_INT(pr_at_seen_on(&L, PR_WHERE_CABLE, 2, P("Office"), P("LaserWriter"), 0, 0), a);
    CHECK_EQ_INT(L.n, 1);
    CHECK_EQ_INT(pr_get(&L, a)->port, 2);
    CHECK(!strcmp(uuid, pr_get(&L, a)->uuid));
    // Heard on EtherTalk too, it stays the cable's.
    CHECK_EQ_INT(pr_at_seen(&L, PR_WHERE_NETWORK, P("Office"), P("LaserWriter"), 0), a);
    CHECK_EQ_INT(pr_get(&L, a)->where, PR_WHERE_CABLE);
    CHECK_EQ_INT(pr_get(&L, a)->port, 2);
    // A network printer later heard on a cable takes that cable's port.
    int d = pr_at_seen(&L, PR_WHERE_NETWORK, P("Den"), P("LaserWriter"), 0);
    CHECK_EQ_INT(pr_get(&L, d)->port, 0);
    CHECK_EQ_INT(pr_at_seen_on(&L, PR_WHERE_CABLE, 1, P("Den"), P("LaserWriter"), 0, 0), d);
    CHECK_EQ_INT(pr_get(&L, d)->where, PR_WHERE_CABLE);
    CHECK_EQ_INT(pr_get(&L, d)->port, 1);
    // A port out of range in a stored list is not known.
    pr_get(&L, d)->port = 9;
    n = pr_save(&L, blob, sizeof blob);
    pr_init(&M2, MAC, 1);
    CHECK_EQ_INT(pr_load(&M2, blob, n), 0);
    CHECK_EQ_INT(pr_get(&M2, d)->port, 0);
}

// W-1186: the names Macs are offered follow the page's names, not the list's order.
static void test_offer_names(void)
{
    lw_info_t info;
    lw_info_default(&info);
    uint8_t as[33];
    pr_live_t live[PR_MAX] = { 0 };
    static char js[8192];
    // (a) Two of one name; the first is removed and found again, so it is after the second in
    // the list, and "LaserWriter" on the page again. Macs see each under its page name.
    fresh();
    int a = pr_at_seen_on(&L, PR_WHERE_CABLE, 1, P("LaserWriter"), P("LaserWriter"), 0, 0);
    pr_at_queried(&L, a, 1, &info);
    int b = pr_at_seen_on(&L, PR_WHERE_CABLE, 2, P("LaserWriter"), P("LaserWriter"), 0, 1);
    pr_at_queried(&L, b, 1, &info);
    CHECK_EQ_INT(pr_remove(&L, a), 0);
    a = pr_at_seen_on(&L, PR_WHERE_CABLE, 1, P("LaserWriter"), P("LaserWriter"), 0, 1);
    pr_at_queried(&L, a, 1, &info);
    CHECK(pr_index(&L, a) > pr_index(&L, b));
    CHECK(!strcmp(pr_get(&L, a)->name, "LaserWriter"));
    CHECK(!strcmp(pr_get(&L, b)->name, "LaserWriter 2"));
    CHECK(pr_offer_as(&L, a, PR_WHERE_NETWORK, 0, as) && !memcmp(as, P("LaserWriter"), 12));
    CHECK(pr_offer_as(&L, b, PR_WHERE_NETWORK, 0, as) && !memcmp(as, P("LaserWriter 2"), 14));
    CHECK(pr_offer_as(&L, b, PR_WHERE_CABLE, 1, as) && !memcmp(as, P("LaserWriter 2"), 14));
    CHECK(pr_offer_as(&L, a, PR_WHERE_CABLE, 2, as) && !memcmp(as, P("LaserWriter 3"), 14));
    // The page's list of what the Chooser shows is those names.
    CHECK(pr_json(&L, live, js, sizeof js) > 0);
    CHECK(strstr(js, "\"chooser\":[\"LaserWriter 2\",\"LaserWriter\"]") != NULL);
    // (b) Renamed: the names the person gave are the names Macs see.
    CHECK_EQ_INT(pr_rename(&L, a, "Office"), 0);
    CHECK_EQ_INT(pr_rename(&L, b, "LaserWriter"), 0);
    CHECK(pr_offer_as(&L, a, PR_WHERE_NETWORK, 0, as) && !memcmp(as, P("Office"), 7));
    CHECK(pr_offer_as(&L, b, PR_WHERE_NETWORK, 0, as) && !memcmp(as, P("LaserWriter"), 12));
    CHECK(pr_offer_as(&L, b, PR_WHERE_CABLE, 1, as) && !memcmp(as, P("LaserWriter 2"), 14));  // port 1's own has it
    CHECK(pr_offer_as(&L, a, PR_WHERE_CABLE, 2, as) && !memcmp(as, P("Office"), 7));
    CHECK(pr_json(&L, live, js, sizeof js) > 0);
    CHECK(strstr(js, "\"chooser\":[\"LaserWriter\",\"Office\"]") != NULL);
    // A printer nobody shares a name with keeps its NBP name, whatever the page calls it.
    int u = pr_at_seen_on(&L, PR_WHERE_CABLE, 2, P("Upstairs"), P("LaserWriter"), 0, 0);
    pr_at_queried(&L, u, 1, &info);
    CHECK_EQ_INT(pr_rename(&L, u, "Loft"), 0);
    CHECK(pr_offer_as(&L, u, PR_WHERE_NETWORK, 0, as) && !memcmp(as, P("Upstairs"), 9));

    // (c) Three of one name: port 1, port 2 and one on the Wi-Fi's EtherTalk. There the Wi-Fi
    // one has the plain name, the second keeps its page name, and the first's number is
    // nobody's page name.
    fresh();
    a = pr_at_seen_on(&L, PR_WHERE_CABLE, 1, P("LaserWriter"), P("LaserWriter"), 0, 0);
    pr_at_queried(&L, a, 1, &info);
    b = pr_at_seen_on(&L, PR_WHERE_CABLE, 2, P("LaserWriter"), P("LaserWriter"), 0, 1);
    pr_at_queried(&L, b, 1, &info);
    int w = pr_at_seen(&L, PR_WHERE_NETWORK, P("Wifi"), P("LaserWriter"), 0);
    pr_at_queried(&L, w, 1, &info);
    memcpy(pr_get(&L, w)->nbp, P("LaserWriter"), 12);
    CHECK_EQ_INT(pr_rename(&L, w, "LaserWriter 3"), 0);
    CHECK(pr_offer_as(&L, a, PR_WHERE_NETWORK, 0, as) && !memcmp(as, P("LaserWriter 4"), 14));
    CHECK(pr_offer_as(&L, b, PR_WHERE_NETWORK, 0, as) && !memcmp(as, P("LaserWriter 2"), 14));
    CHECK_EQ_INT(pr_offer_as(&L, w, PR_WHERE_NETWORK, 0, as), 0);
    CHECK(pr_offer_as(&L, b, PR_WHERE_CABLE, 1, as) && !memcmp(as, P("LaserWriter 2"), 14));
    CHECK(pr_offer_as(&L, w, PR_WHERE_CABLE, 1, as) && !memcmp(as, P("LaserWriter 3"), 14));
    CHECK(pr_offer_as(&L, a, PR_WHERE_TUNNEL, 0, as) && !memcmp(as, P("LaserWriter"), 12));
    CHECK(pr_offer_as(&L, b, PR_WHERE_TUNNEL, 0, as) && !memcmp(as, P("LaserWriter 2"), 14));
    CHECK(pr_offer_as(&L, w, PR_WHERE_TUNNEL, 0, as) && !memcmp(as, P("LaserWriter 3"), 14));

    // A name as long as NBP allows: the number takes the place of its last two characters.
    fresh();
    const char *lng = "ABCDEFGHIJKLMNOPQRSTUVWXYZ012345";       // 32
    a = pr_at_seen_on(&L, PR_WHERE_CABLE, 1, P(lng), P("LaserWriter"), 0, 0);
    pr_at_queried(&L, a, 1, &info);
    b = pr_at_seen_on(&L, PR_WHERE_CABLE, 2, P(lng), P("LaserWriter"), 0, 1);
    pr_at_queried(&L, b, 1, &info);
    CHECK(pr_offer_as(&L, a, PR_WHERE_CABLE, 2, as));
    CHECK_EQ_INT(as[0], 32);
    CHECK(!memcmp(as + 1, lng, 30) && as[31] == ' ' && as[32] >= '2' && as[32] <= '9');
    CHECK(pr_offer_as(&L, b, PR_WHERE_CABLE, 1, as) && as[0] <= 32 && memcmp(as + 1, lng, as[0]) != 0);
    // An accented letter where the cut falls (MacRoman 0x8E, two bytes of UTF-8 in the page's
    // name): the cut counts MacRoman characters, so the letter stays whole.
    fresh();
    uint8_t acc[33];
    memcpy(acc, P("ABCDEFGHIJKLMNOPQRSTUVWXYZ012xy"), 32);        // 31: the 30th becomes the letter
    acc[30] = 0x8E;
    a = pr_at_seen_on(&L, PR_WHERE_CABLE, 1, acc, P("LaserWriter"), 0, 0);
    pr_at_queried(&L, a, 1, &info);
    b = pr_at_seen_on(&L, PR_WHERE_CABLE, 2, acc, P("LaserWriter"), 0, 1);
    pr_at_queried(&L, b, 1, &info);
    CHECK_EQ_INT((int)strlen(pr_get(&L, a)->name), 32);
    CHECK(pr_offer_as(&L, a, PR_WHERE_CABLE, 2, as));
    CHECK_EQ_INT(as[0], 32);
    CHECK(!memcmp(as + 1, acc + 1, 30) && as[30] == 0x8E && as[31] == ' ' && as[32] >= '2');
    CHECK(!memchr(as + 1, '?', as[0]));
}

static void test_offers(void)
{
    fresh();
    lw_info_t info;
    lw_info_default(&info);
    int port = seen_iw(PR_PORT_IW2);
    int lw = pr_at_seen(&L, PR_WHERE_CABLE, P("Office"), P("LaserWriter"), 0);
    pr_at_queried(&L, lw, 1, &info);
    int iw = pr_at_seen(&L, PR_WHERE_TUNNEL, P("Kitchen"), P("ImageWriter"), 0);
    int raw = pr_at_seen(&L, PR_WHERE_NETWORK, P("Raw"), P("LaserWriter"), 0);   // unidentified
    int ids[8], n;
    n = pr_offers(&L, PR_WHERE_CABLE, ids, 8);
    CHECK_EQ_INT(n, 2); CHECK_EQ_INT(ids[0], port); CHECK_EQ_INT(ids[1], iw);
    n = pr_offers(&L, PR_WHERE_TUNNEL, ids, 8);
    CHECK_EQ_INT(n, 2); CHECK_EQ_INT(ids[0], port); CHECK_EQ_INT(ids[1], lw);
    n = pr_offers(&L, PR_WHERE_NETWORK, ids, 8);
    CHECK_EQ_INT(n, 3);
    pr_set_shared(&L, lw, 0);                               // AirPrint only
    CHECK_EQ_INT(pr_offers(&L, PR_WHERE_NETWORK, ids, 8), 3);
    for (int i = 0; i < 3; i++) CHECK(ids[i] != raw);
    // W-1116: a second port ImageWriter is not a second offer (test_offers_one_iw).
    int lq = seen_iw(PR_PORT_IWLQ);
    CHECK_EQ_INT(pr_offers(&L, PR_WHERE_NETWORK, ids, 8), 3);
    for (int i = 0; i < 3; i++) CHECK(ids[i] != lq);
}

// W-1116: vintage Macs see one ImageWriter for the printer port, the oldest ImageWriter
// record's, whatever answers on the port, so a Chooser selection keeps working. A
// StyleWriter record is still offered to none.
static void test_offers_one_iw(void)
{
    fresh();
    lw_info_t info;
    lw_info_default(&info);
    int iw = seen_iw(PR_PORT_IW2);
    int lq = seen_iw(PR_PORT_IWLQ);
    int lw = pr_at_seen(&L, PR_WHERE_CABLE, P("Office"), P("LaserWriter"), 0);
    pr_at_queried(&L, lw, 1, &info);
    int ids[8], n;
    n = pr_offers(&L, PR_WHERE_TUNNEL, ids, 8);
    CHECK_EQ_INT(n, 2); CHECK_EQ_INT(ids[0], iw); CHECK_EQ_INT(ids[1], lw);
    n = pr_offers(&L, PR_WHERE_CABLE, ids, 8);
    CHECK_EQ_INT(n, 1); CHECK_EQ_INT(ids[0], iw);
    CHECK(pr_port_current(&L, 0) == pr_get(&L, lq));          // the LQ answering changes nothing
    int sw = pr_add_port(&L, PR_MODEL_SW2);
    CHECK(sw >= 0);
    n = pr_offers(&L, PR_WHERE_TUNNEL, ids, 8);
    CHECK_EQ_INT(n, 2); CHECK_EQ_INT(ids[0], iw); CHECK_EQ_INT(ids[1], lw);
    // The oldest ImageWriter record gone, the next oldest is the one.
    pr_remove(&L, iw);
    n = pr_offers(&L, PR_WHERE_TUNNEL, ids, 8);
    CHECK_EQ_INT(n, 2); CHECK_EQ_INT(ids[0], lq); CHECK_EQ_INT(ids[1], lw);
    // The oldest port record a StyleWriter: the ImageWriter record after it is offered.
    fresh();
    seen_sw(PR_MODEL_SW2);
    iw = seen_iw(PR_PORT_IW2);
    n = pr_offers(&L, PR_WHERE_TUNNEL, ids, 8);
    CHECK_EQ_INT(n, 1); CHECK_EQ_INT(ids[0], iw);
    // An "Unknown printer" or "Something else" record is no ImageWriter.
    fresh();
    int u = pr_port_seen(&L, 0, PR_PORT_SILENT);
    CHECK_EQ_INT(pr_offers(&L, PR_WHERE_TUNNEL, ids, 8), 0);
    pr_set_model(&L, u, PR_MODEL_NONE);
    CHECK_EQ_INT(pr_offers(&L, PR_WHERE_TUNNEL, ids, 8), 0);
}

static void test_box_state(void)
{
    fresh();
    int a = seen_iw(PR_PORT_IW2);
    int b = pr_at_seen(&L, PR_WHERE_CABLE, P("Kitchen"), P("LaserWriter"), 0);
    lw_info_t info;
    lw_info_default(&info);
    pr_at_queried(&L, b, 1, &info);
    pr_live_t live[PR_MAX];
    memset(live, 0, sizeof live);
    CHECK_EQ_INT(pr_box_state(&L, live), PR_BOX_OFFLINE);
    live[pr_index(&L, a)].present = live[pr_index(&L, a)].ready = 1;
    CHECK_EQ_INT(pr_box_state(&L, live), PR_BOX_READY);
    live[pr_index(&L, b)].present = 1;
    live[pr_index(&L, b)].attention = 1;
    CHECK_EQ_INT(pr_box_state(&L, live), PR_BOX_ATTENTION);
    live[pr_index(&L, a)].failed = 1;
    CHECK_EQ_INT(pr_box_state(&L, live), PR_BOX_FAILED);
    CHECK_EQ_INT(pr_test_target(&L, live), a);
    pr_remove(&L, a);
    CHECK_EQ_INT(pr_test_target(&L, live), b);
}

static pr_legacy_t legacy(int airprint)
{
    static lw_info_t info;
    lw_info_default(&info);
    strcpy(info.product, "LaserWriter II NT");
    info.binary = 1;
    pr_legacy_t o = {
        .model = "ImageWriter II", .name = "", .airprint = airprint, .dither = "atkinson",
        .gain = 0, .top_margin = -126, .ribbon = 2,
        .uuid = "urn:uuid:41575254-4552-0001-10bd-a36e2434",
        .laser_shared = 1, .laser_nbp = P("Office"), .laser_link = 1 /* AT_LINK_TUNNEL */,
        .laser_info = &info, .laser_dither = "bluenoise", .laser_gain = 10,
    };
    return o;
}

static void test_migrate(void)
{
    fresh();
    pr_legacy_t o = legacy(1);
    pr_migrate(&L, &o);
    CHECK_EQ_INT(L.n, 2);
    CHECK_EQ_INT(L.n_notes, 0);
    const pr_rec_t *p = pr_port(&L);
    CHECK(strcmp(p->name, "ImageWriter II") == 0);
    CHECK(strcmp(p->uuid, "urn:uuid:41575254-4552-0001-10bd-a36e2434") == 0);
    CHECK_EQ_INT(p->found_auto, 0);
    CHECK_EQ_INT(p->shared, 1);
    CHECK_EQ_INT(p->top_margin, -126);
    CHECK_EQ_INT(p->ribbon, 2);
    const pr_rec_t *lw = NULL;
    for (int i = 0; i < L.n; i++) if (L.r[i].kind == PR_KIND_LASERWRITER) lw = &L.r[i];
    CHECK(lw != NULL);
    CHECK_EQ_INT(lw->ipp_laser, 1);
    CHECK_EQ_INT(lw->shared, 1);
    CHECK_EQ_INT(lw->where, PR_WHERE_TUNNEL);
    CHECK_EQ_INT(lw->lw.binary, 1);
    CHECK(strcmp(lw->dither, "bluenoise") == 0);
    char want[46];
    lw_uuid(want, MAC, 1, P("Office"));
    CHECK(strcmp(lw->uuid, want) == 0);
    // A named printer keeps its name.
    fresh();
    o.name = "Den";
    pr_migrate(&L, &o);
    CHECK(strcmp(pr_port(&L)->name, "Den") == 0);
}

static void test_migrate_port_off(void)
{
    fresh();
    pr_legacy_t o = legacy(0);
    o.laser_shared = 0;
    pr_migrate(&L, &o);
    CHECK_EQ_INT(L.n, 1);
    int id = pr_port(&L)->id;
    CHECK_EQ_INT(pr_port(&L)->shared, 0);
    int ids[8];
    CHECK_EQ_INT(pr_offers(&L, PR_WHERE_CABLE, ids, 8), 1);    // still in the Chooser
    CHECK_EQ_INT(pr_port_seen(&L, 0, PR_PORT_IW2), id);
    CHECK_EQ_INT(L.n_notes, 0);
    CHECK_EQ_INT(pr_port_seen(&L, 0, PR_PORT_NOTHING), id);
    CHECK_EQ_INT(pr_port_is_imagewriter(&L, 0), 1);
}

static void test_save_load(void)
{
    fresh();
    lw_info_t info;
    lw_info_default(&info);
    seen_iw(PR_PORT_IW2);
    int lw = pr_at_seen(&L, PR_WHERE_CABLE, P("Office"), P("LaserWriter"), 0);
    pr_at_queried(&L, lw, 1, &info);
    pr_rename(&L, lw, "Front");
    static uint8_t buf[4096];
    size_t n = pr_save(&L, buf, sizeof buf);
    CHECK(n > 0);
    pr_list_t M;
    pr_init(&M, MAC, 1);
    CHECK_EQ_INT(pr_load(&M, buf, n), 0);
    CHECK_EQ_INT(M.n, L.n);
    CHECK_EQ_INT(M.next_id, L.next_id);
    CHECK_EQ_INT(M.n_notes, L.n_notes);
    CHECK(memcmp(M.r, L.r, sizeof L.r[0] * L.n) == 0);
    CHECK_EQ_INT(pr_save(&L, buf, 10), 0);                  // too small: nothing

    // A board from before keeps "found" notices; they go on load, the rest stay.
    L.notes[0] = (pr_note_t){ PR_NOTE_FOUND, (uint8_t)lw, 0 };
    L.notes[1] = (pr_note_t){ PR_NOTE_TOO_MANY, (uint8_t)lw, 0 };
    L.notes[2] = (pr_note_t){ PR_NOTE_FOUND, 1, 0 };
    L.n_notes = 3;
    n = pr_save(&L, buf, sizeof buf);
    CHECK_EQ_INT(pr_load(&M, buf, n), 0);
    CHECK_EQ_INT(M.n_notes, 1);
    CHECK_EQ_INT(M.notes[0].kind, PR_NOTE_TOO_MANY);
    CHECK_EQ_INT(M.notes[0].id, lw);
}

static void test_load_garbage(void)
{
    fresh();
    seen_iw(PR_PORT_IW2);
    static uint8_t buf[4096];
    size_t n = pr_save(&L, buf, sizeof buf);
    pr_list_t M;
    pr_init(&M, MAC, 1);
    pr_port_seen(&M, 0, PR_PORT_IWLQ);                         // what must survive a refusal
    pr_port_seen(&M, 0, PR_PORT_IWLQ);
    pr_list_t keep = M;
    CHECK_EQ_INT(pr_load(&M, buf, 0), -1);
    CHECK_EQ_INT(pr_load(&M, buf, 5), -1);
    CHECK_EQ_INT(pr_load(&M, buf, n - 1), -1);
    uint8_t bad[4096];
    memcpy(bad, buf, n);
    bad[2] = 99;                                            // the version
    CHECK_EQ_INT(pr_load(&M, bad, n), -1);
    memcpy(bad, buf, n);
    bad[3] = PR_MAX + 1;                                    // the count
    CHECK_EQ_INT(pr_load(&M, bad, n), -1);
    CHECK(memcmp(&M, &keep, sizeof M) == 0);
}

// A list stored by a newer firmware (a later stored form) is one this
// firmware must not write over: an OTA rollback or the known-good reset brings
// the board back here, and the newer firmware wants its printers back (review I1).
static void test_load_newer(void)
{
    fresh();
    seen_iw(PR_PORT_IW2);
    static uint8_t buf[4096];
    size_t n = pr_save(&L, buf, sizeof buf);
    CHECK_EQ_INT(pr_blob_newer(buf, n), 0);                 // ours
    uint8_t bad[4096];
    memcpy(bad, buf, n);
    bad[2] = PR_BLOB_VER + 1;
    pr_list_t M;
    pr_init(&M, MAC, 1);
    CHECK_EQ_INT(pr_load(&M, bad, n), -1);                  // unreadable here
    CHECK_EQ_INT(pr_blob_newer(bad, n), 1);                 // and kept
    CHECK_EQ_INT(pr_blob_newer(bad, 3), 1);                 // the header is enough
    CHECK_EQ_INT(pr_blob_newer(buf, n - 1), 0);             // ours, damaged: replace it
    CHECK_EQ_INT(pr_blob_newer(bad, 2), 0);
    bad[0] = 'X';
    CHECK_EQ_INT(pr_blob_newer(bad, n), 0);                 // not a printer list
    CHECK_EQ_INT(pr_blob_newer(NULL, 0), 0);
}

static void test_json(void)
{
    fresh();
    int a = seen_iw(PR_PORT_IW2);
    pr_rename(&L, a, "Wells' \"Desk\"");
    int atiw = pr_at_seen(&L, PR_WHERE_CABLE, P("Kitchen"), P("ImageWriter"), 0);
    pr_live_t live[PR_MAX];
    memset(live, 0, sizeof live);
    live[0].present = live[0].ready = 1;
    static char buf[4096];
    size_t n = pr_json(&L, live, buf, sizeof buf);
    // W-1090: an AppleTalk ImageWriter's AirPrint path, and its ribbon only once its card said.
    char atrp[32];
    snprintf(atrp, sizeof atrp, "\"rp\":\"ipp/p%d\"", atiw);
    CHECK(strstr(buf, atrp) != NULL);
    CHECK(strstr(buf, "\"ribbon\"") == NULL);
    live[pr_index(&L, atiw)].ribbon = 2;
    n = pr_json(&L, live, buf, sizeof buf);
    CHECK(strstr(buf, "\"ribbon\":\"colour\"") != NULL);
    live[pr_index(&L, atiw)].ribbon = 1;
    n = pr_json(&L, live, buf, sizeof buf);
    CHECK(strstr(buf, "\"ribbon\":\"black\"") != NULL);
    live[pr_index(&L, atiw)].ribbon = 0;
    n = pr_json(&L, live, buf, sizeof buf);
    CHECK(n > 0 && n < sizeof buf);
    CHECK(strstr(buf, "\"name\":\"Wells' \\\"Desk\\\"\"") != NULL);
    CHECK(strstr(buf, "\"where\":\"port\"") != NULL);
    CHECK(strstr(buf, "\"where\":\"cable\"") != NULL);
    CHECK(strstr(buf, "\"kind\":\"appletalk-imagewriter\"") != NULL);
    CHECK(strstr(buf, "\"state\":\"ready\"") != NULL);
    CHECK(strstr(buf, "\"state\":\"offline\"") != NULL);
    CHECK(strstr(buf, "\"notes\":[") != NULL);
    CHECK(strstr(buf, "\"max_shared\":32") != NULL);

    // W-1088: each shared printer's AirPrint path, for the AirPrint pane.
    CHECK(strstr(buf, "\"rp\":\"ipp/print\"") != NULL);
    int lw = pr_at_seen(&L, PR_WHERE_TUNNEL, P("Office"), P("LaserWriter"), 0);
    lw_info_t info;
    lw_info_default(&info);
    pr_at_queried(&L, lw, 1, &info);
    char want[32];
    snprintf(want, sizeof want, "\"rp\":\"ipp/p%d\"", lw);
    n = pr_json(&L, live, buf, sizeof buf);
    CHECK(strstr(buf, want) != NULL);
    CHECK(strstr(buf, "\"start_page\":true") == NULL);  // W-1099: it didn't say
    CHECK(strstr(buf, "\"start_page\":false") == NULL);
    CHECK(strstr(buf, "\"start_page\":null") != NULL);
    info.start_page = LW_START_OFF;
    pr_at_queried(&L, lw, 1, &info);
    n = pr_json(&L, live, buf, sizeof buf);
    CHECK(strstr(buf, "\"start_page\":false") != NULL);
    pr_get(&L, lw)->ipp_laser = 1;                    // W-1082's keeps its path
    n = pr_json(&L, live, buf, sizeof buf);
    CHECK(strstr(buf, "\"rp\":\"ipp/laser\"") != NULL);
    pr_set_shared(&L, a, 0);
    n = pr_json(&L, live, buf, sizeof buf);
    CHECK(strstr(buf, "\"rp\":\"ipp/print\"") == NULL);
}

// A board's first boot on W-1088 fixes its host name for good: one already set
// up (Wi-Fi saved) keeps imagewriter-xxxx; a new one is airwriter-xxxx.
static void test_defaults(void)
{
    CHECK(strcmp(pr_default_host_fmt(1), "imagewriter-%s") == 0);
    CHECK(strcmp(pr_default_host_fmt(0), "airwriter-%s") == 0);
}

// What the Printers section sends, flat JSON: {"id":N, ...one action...}.
static void test_post(void)
{
    fresh();
    lw_info_t info;
    lw_info_default(&info);
    int port = seen_iw(PR_PORT_IW2);
    int lw = pr_at_seen(&L, PR_WHERE_CABLE, P("Office"), P("LaserWriter"), 0);
    char body[160];
    pr_post_t r;

    snprintf(body, sizeof body, "{\"id\":%d,\"name\":\"Den \\\"Two\\\"\"}", port);
    CHECK_EQ_INT(pr_post(&L, body, &r), 0);
    CHECK(strcmp(pr_get(&L, port)->name, "Den \"Two\"") == 0);
    CHECK_EQ_INT(r.changed, 1);

    snprintf(body, sizeof body, "{\"id\":%d,\"shared\":true}", lw);   // unidentified yet
    CHECK_EQ_INT(pr_post(&L, body, &r), -1);
    CHECK(strstr(r.err, "until it responds") != NULL);
    snprintf(body, sizeof body, "{\"id\":%d,\"use_anyway\":true}", lw);
    CHECK_EQ_INT(pr_post(&L, body, &r), -1);                 // only after it didn't answer
    pr_at_queried(&L, lw, 0, NULL); pr_at_queried(&L, lw, 0, NULL); pr_at_queried(&L, lw, 0, NULL);
    CHECK_EQ_INT(pr_post(&L, body, &r), 0);
    CHECK_EQ_INT(pr_get(&L, lw)->shared, 1);
    snprintf(body, sizeof body, "{\"id\":%d,\"shared\":false}", lw);
    CHECK_EQ_INT(pr_post(&L, body, &r), 0);
    CHECK_EQ_INT(pr_get(&L, lw)->shared, 0);

    snprintf(body, sizeof body, "{\"id\":%d,\"model\":\"ImageWriter LQ\"}", port);
    CHECK_EQ_INT(pr_post(&L, body, &r), 0);
    CHECK_EQ_INT(pr_get(&L, port)->model, PR_MODEL_IWLQ);
    CHECK_EQ_INT(r.model_id, port);                            // W-1116: the board asks the port again
    snprintf(body, sizeof body, "{\"id\":%d,\"model\":\"none\"}", port);
    CHECK_EQ_INT(pr_post(&L, body, &r), 0);
    CHECK_EQ_INT(pr_get(&L, port)->kind, PR_KIND_UNKNOWN);
    CHECK_EQ_INT(r.model_id, port);
    snprintf(body, sizeof body, "{\"id\":%d,\"model\":\"Daisywheel\"}", port);
    CHECK_EQ_INT(pr_post(&L, body, &r), -1);
    snprintf(body, sizeof body, "{\"id\":%d,\"model\":\"StyleWriter\"}", port);   // W-1103
    CHECK_EQ_INT(pr_post(&L, body, &r), 0);
    CHECK_EQ_INT(pr_get(&L, port)->kind, PR_KIND_STYLEWRITER);
    CHECK_EQ_INT(pr_get(&L, port)->model, PR_MODEL_SW1);
    CHECK_EQ_INT(r.confirm_sw_id, port);
    CHECK_EQ_INT(r.model_id, port);

    snprintf(body, sizeof body, "{\"id\":%d,\"dither\":\"floyd\",\"gain\":20}", lw);
    CHECK_EQ_INT(pr_post(&L, body, &r), 0);
    CHECK_EQ_INT(r.model_id, -1);                              // no model named: no re-ask
    CHECK(strcmp(pr_get(&L, lw)->dither, "floyd") == 0);
    CHECK_EQ_INT(pr_get(&L, lw)->gain, 20);
    CHECK_EQ_INT(r.screen_id, lw);
    snprintf(body, sizeof body, "{\"id\":%d,\"dither\":\"sparkle\"}", lw);
    CHECK_EQ_INT(pr_post(&L, body, &r), -1);
    snprintf(body, sizeof body, "{\"id\":%d,\"gain\":46}", lw);
    CHECK_EQ_INT(pr_post(&L, body, &r), -1);

    // W-1099: the start page is the printer's own: asked for here, set by a
    // job to it. Only for a LaserWriter that said whether it prints one.
    snprintf(body, sizeof body, "{\"id\":%d,\"start_page\":false}", lw);
    CHECK_EQ_INT(pr_post(&L, body, &r), -1);
    CHECK(strstr(r.err, "start page") != NULL);
    snprintf(body, sizeof body, "{\"id\":%d,\"start_page\":false}", port);
    CHECK_EQ_INT(pr_post(&L, body, &r), -1);
    info.start_page = LW_START_ON;
    pr_at_queried(&L, lw, 1, &info);
    snprintf(body, sizeof body, "{\"id\":%d,\"start_page\":false}", lw);
    CHECK_EQ_INT(pr_post(&L, body, &r), 0);
    CHECK_EQ_INT(r.start_page, 0);
    CHECK_EQ_INT(r.start_page_id, lw);
    CHECK_EQ_INT(r.changed, 0);
    CHECK_EQ_INT(pr_get(&L, lw)->lw.start_page, LW_START_ON);   // until the printer says
    snprintf(body, sizeof body, "{\"id\":%d,\"start_page\":true}", lw);
    CHECK_EQ_INT(pr_post(&L, body, &r), 0);
    CHECK_EQ_INT(r.start_page, 1);
    snprintf(body, sizeof body, "{\"id\":%d,\"name\":\"Office\"}", lw);
    CHECK_EQ_INT(pr_post(&L, body, &r), 0);
    CHECK_EQ_INT(r.start_page, -1);

    CHECK_EQ_INT(pr_post(&L, "{\"look\":true}", &r), 0);
    CHECK_EQ_INT(r.look, 1);
    CHECK_EQ_INT(r.changed, 0);

    int back = pr_at_seen(&L, PR_WHERE_CABLE, P("Back"), P("LaserWriter"), 0);
    for (int i = 0; i < 3; i++) pr_at_queried(&L, back, 0, NULL);    // a NO_ANSWER note
    int notes = L.n_notes;
    CHECK(notes > 0);
    snprintf(body, sizeof body, "{\"note\":%d,\"dismiss\":true}", notes - 1);
    CHECK_EQ_INT(pr_post(&L, body, &r), 0);
    CHECK_EQ_INT(L.n_notes, notes - 1);

    snprintf(body, sizeof body, "{\"id\":%d,\"remove\":true}", lw);
    CHECK_EQ_INT(pr_post(&L, body, &r), 0);
    CHECK(pr_get(&L, lw) == NULL);
    CHECK_EQ_INT(r.model_id, -1);                              // a LaserWriter's removal: the port is not asked
    CHECK_EQ_INT(pr_post(&L, "{\"id\":99,\"remove\":true}", &r), -1);
    CHECK(strstr(r.err, "No such printer") != NULL);
    CHECK_EQ_INT(pr_post(&L, "not json", &r), -1);

    // W-1116, R19: removing a port record asks the port again (model_id names the record,
    // gone by then), and the port's last answer is forgotten when it was the one on the port.
    fresh();
    int p2 = seen_iw(PR_PORT_IW2);
    snprintf(body, sizeof body, "{\"id\":%d,\"remove\":true}", p2);
    CHECK_EQ_INT(pr_post(&L, body, &r), 0);
    CHECK_EQ_INT(r.model_id, p2);
    CHECK_EQ_INT(pr_port_heard(&L, 0), PR_HEARD_NONE);
}

// "Add a Printer…" for the port (W-1088 setup): an original ImageWriter, or
// one that is off, never answers by itself. It makes a port record, the
// person's, shared; W-1116: one for each model, beside the records there.
static void test_add_port(void)
{
    fresh();
    pr_post_t r;
    CHECK_EQ_INT(pr_post(&L, "{\"add_port\":\"ImageWriter\"}", &r), 0);
    CHECK_EQ_INT(r.changed, 1);
    const pr_rec_t *p = pr_port(&L);
    CHECK(p != NULL);
    CHECK_EQ_INT(p->kind, PR_KIND_IMAGEWRITER);
    CHECK_EQ_INT(p->model, PR_MODEL_IW1);
    CHECK_EQ_INT(p->shared, 1);
    CHECK_EQ_INT(p->found_auto, 0);
    CHECK(strcmp(p->name, "ImageWriter") == 0);
    CHECK(strlen(p->uuid) == 45);
    CHECK_EQ_INT(L.n, 1);
    int iw1 = p->id;
    // Again, with that record there: a second record, the first as it was.
    CHECK_EQ_INT(pr_post(&L, "{\"add_port\":\"ImageWriter LQ\"}", &r), 0);
    CHECK_EQ_INT(L.n, 2);
    CHECK_EQ_INT(pr_port_count(&L), 2);
    CHECK_EQ_INT(pr_get(&L, iw1)->model, PR_MODEL_IW1);
    CHECK(pr_port_of(&L, PR_MODEL_IWLQ) != NULL);
    CHECK_EQ_INT(pr_port_of(&L, PR_MODEL_IWLQ)->shared, 1);
    CHECK_EQ_INT(pr_post(&L, "{\"add_port\":\"Daisywheel\"}", &r), -1);
    CHECK(strcmp(r.err, "Unknown model.") == 0);
    // The LQ then answers ESC ?: its record, no churn.
    CHECK_EQ_INT(pr_port_seen(&L, 0, PR_PORT_IWLQ), pr_port_of(&L, PR_MODEL_IWLQ)->id);
    CHECK_EQ_INT(L.n, 2);
    CHECK_EQ_INT(L.n_notes, 0);
}

// W-1116: Add a Printer… adds a record for a model not in the list; a model that is in it
// is refused, by the page's sentence, and so is a record's Model set to one another record
// has. An "Unknown printer" or "Something else" record is the one record it converts, as
// before.
static void test_add_port_adds(void)
{
    fresh();
    int iw = seen_iw(PR_PORT_IW2);
    int sw = pr_add_port(&L, PR_MODEL_SW2);
    CHECK(sw >= 0 && sw != iw);
    CHECK_EQ_INT(L.n, 2);
    const pr_rec_t *r = pr_get(&L, sw);
    CHECK_EQ_INT(r->where, PR_WHERE_PORT);
    CHECK_EQ_INT(r->kind, PR_KIND_STYLEWRITER);
    CHECK_EQ_INT(r->model, PR_MODEL_SW2);
    CHECK_EQ_INT(r->shared, 1);
    CHECK_EQ_INT(r->found_auto, 0);
    CHECK_EQ_INT(r->identified, 1);
    CHECK(strcmp(r->name, "StyleWriter II") == 0);
    CHECK_EQ_INT(pr_get(&L, iw)->model, PR_MODEL_IW2);         // the ImageWriter's, as it was
    CHECK(pr_port(&L) == pr_get(&L, iw));
    // One record per model.
    CHECK_EQ_INT(pr_add_port(&L, PR_MODEL_IW2), -2);
    CHECK_EQ_INT(pr_add_port(&L, PR_MODEL_SW2), -2);
    CHECK_EQ_INT(L.n, 2);
    CHECK_EQ_INT(pr_set_model(&L, sw, PR_MODEL_IW2), -2);
    CHECK_EQ_INT(pr_get(&L, sw)->model, PR_MODEL_SW2);
    CHECK_EQ_INT(pr_set_model(&L, sw, PR_MODEL_SW2), 0);        // its own model again
    CHECK_EQ_INT(pr_set_model(&L, sw, PR_MODEL_SW1200), 0);     // a model nobody has
    CHECK_EQ_INT(pr_get(&L, sw)->model, PR_MODEL_SW1200);
    int sw2 = pr_add_port(&L, PR_MODEL_SW2);                   // free again
    CHECK(sw2 >= 0 && sw2 != sw);
    CHECK_EQ_INT(L.n, 3);
    CHECK_EQ_INT(pr_add_port(&L, PR_MODEL_NONE), -1);
    CHECK_EQ_INT(pr_add_port(&L, (pr_model_t)(PR_MODEL_SWC2500 + 1)), -1);
    // The page's sentence, for Add a Printer… and for a record's Model.
    pr_post_t o;
    char body[80];
    CHECK_EQ_INT(pr_post(&L, "{\"add_port\":\"ImageWriter II\"}", &o), -1);
    CHECK(strcmp(o.err, "ImageWriter II is already in Printers.") == 0);
    CHECK_EQ_INT(o.changed, 0);
    snprintf(body, sizeof body, "{\"id\":%d,\"model\":\"StyleWriter II\"}", sw);
    CHECK_EQ_INT(pr_post(&L, body, &o), -1);
    CHECK(strcmp(o.err, "StyleWriter II is already in Printers.") == 0);
    CHECK_EQ_INT(o.confirm_sw_id, -1);
    CHECK_EQ_INT(pr_post(&L, "{\"add_port\":\"ImageWriter LQ\"}", &o), 0);
    CHECK_EQ_INT(L.n, 4);
    CHECK_EQ_INT(pr_post(&L, "{\"add_port\":\"Daisywheel\"}", &o), -1);
    CHECK(strcmp(o.err, "Unknown model.") == 0);
    // A full list says so, not that the model is unknown.
    pr_add_port(&L, PR_MODEL_IW1);
    pr_add_port(&L, PR_MODEL_SW1);
    pr_add_port(&L, PR_MODEL_SWC2400);
    pr_add_port(&L, PR_MODEL_SWC1500);
    lw_info_t info;
    lw_info_default(&info);
    while (L.n < PR_MAX) add_lw(L.n, &info);
    CHECK_EQ_INT(pr_post(&L, "{\"add_port\":\"Color StyleWriter 2200\"}", &o), -1);
    CHECK(strcmp(o.err, "Printers is full. Remove a printer first.") == 0);
    // An Unknown printer the board found, or a Something else, converts, as before.
    fresh();
    int u = pr_port_seen(&L, 0, PR_PORT_SILENT);
    CHECK_EQ_INT(pr_add_port(&L, PR_MODEL_IW1), u);
    CHECK_EQ_INT(L.n, 1);
    CHECK_EQ_INT(pr_get(&L, u)->model, PR_MODEL_IW1);
    CHECK_EQ_INT(pr_get(&L, u)->found_auto, 0);
    CHECK_EQ_INT(notes_of(PR_NOTE_UNKNOWN_PORT), 0);
    CHECK_EQ_INT(pr_set_model(&L, u, PR_MODEL_NONE), 0);
    CHECK(pr_port_said_other(&L, 0) == pr_get(&L, u));
    CHECK_EQ_INT(pr_add_port(&L, PR_MODEL_SW2), u);
    CHECK_EQ_INT(L.n, 1);
    CHECK_EQ_INT(pr_get(&L, u)->kind, PR_KIND_STYLEWRITER);
    CHECK(pr_port_said_other(&L, 0) == NULL);
    // Beside another record too.
    int iw2 = pr_add_port(&L, PR_MODEL_IW2);
    CHECK(iw2 > 0);
    CHECK_EQ_INT(pr_set_model(&L, u, PR_MODEL_NONE), 0);
    CHECK(pr_port_said_other(&L, 0) == pr_get(&L, u));
    CHECK_EQ_INT(pr_add_port(&L, PR_MODEL_SWC2500), u);
    CHECK(pr_port_said_other(&L, 0) == NULL);
    CHECK_EQ_INT(L.n, 2);
    CHECK_EQ_INT(pr_add_port(&L, PR_MODEL_IW2), -2);
}

// An "Unknown printer" record is the port's printer before it was identified: an identified
// answer (twice) converts it, its uuid kept, as before; where that model has a record
// already, the Unknown record and its notice go instead.
static void test_unknown_goes(void)
{
    fresh();
    int u = pr_port_seen(&L, 0, PR_PORT_SILENT);
    char uuid[46];
    strcpy(uuid, pr_get(&L, u)->uuid);
    CHECK_EQ_INT(notes_of(PR_NOTE_UNKNOWN_PORT), 1);
    CHECK_EQ_INT(pr_port_seen(&L, 0, PR_PORT_IWLQ), PR_SEEN_AGAIN);
    CHECK_EQ_INT(pr_get(&L, u)->kind, PR_KIND_UNKNOWN);
    CHECK_EQ_INT(notes_of(PR_NOTE_UNKNOWN_PORT), 1);
    CHECK_EQ_INT(pr_port_seen(&L, 0, PR_PORT_IWLQ), u);
    const pr_rec_t *r = pr_get(&L, u);
    CHECK_EQ_INT(r->kind, PR_KIND_IMAGEWRITER);
    CHECK_EQ_INT(r->model, PR_MODEL_IWLQ);
    CHECK(strcmp(r->name, "ImageWriter LQ") == 0);
    CHECK(strcmp(r->uuid, uuid) == 0);
    CHECK_EQ_INT(r->shared, 1);
    CHECK_EQ_INT(r->found_auto, 1);
    CHECK_EQ_INT(notes_of(PR_NOTE_UNKNOWN_PORT), 0);
    CHECK_EQ_INT(L.n, 1);
    // A StyleWriter the same.
    fresh();
    u = pr_port_seen(&L, 0, PR_PORT_SILENT);
    strcpy(uuid, pr_get(&L, u)->uuid);
    CHECK_EQ_INT(seen_sw(PR_MODEL_SWC2500), u);
    r = pr_get(&L, u);
    CHECK_EQ_INT(r->kind, PR_KIND_STYLEWRITER);
    CHECK(strcmp(r->name, "Color StyleWriter 2500") == 0);
    CHECK(strcmp(r->uuid, uuid) == 0);
    CHECK_EQ_INT(r->shared, 1);
    CHECK_EQ_INT(notes_of(PR_NOTE_UNKNOWN_PORT), 0);
    CHECK_EQ_INT(L.n, 1);
    // With the LQ listed already, the Unknown printer was the LQ: it goes, with its notice.
    // Nothing said where a record is set up makes no record (as before), so the list is
    // made by hand.
    fresh();
    int lq = seen_iw(PR_PORT_IWLQ);
    L.r[1] = L.r[0];
    L.r[1].id = 7;
    L.r[1].kind = PR_KIND_UNKNOWN;
    L.r[1].model = PR_MODEL_NONE;
    L.r[1].shared = L.r[1].identified = 0;
    snprintf(L.r[1].name, sizeof L.r[1].name, "Unknown printer");
    L.n = 2;
    L.notes[0] = (pr_note_t){ PR_NOTE_UNKNOWN_PORT, 7, 0 };
    L.n_notes = 1;
    // R16: the answer would drop the Unknown record, so even with a record of its own it is
    // asked again first (one garbled reply changes nothing); the second drops the Unknown.
    CHECK_EQ_INT(pr_port_seen(&L, 0, PR_PORT_IWLQ), PR_SEEN_AGAIN);
    CHECK_EQ_INT(L.n, 2);
    CHECK_EQ_INT(pr_port_heard(&L, 0), PR_HEARD_IMAGEWRITER);     // who answered follows at once
    CHECK_EQ_INT(pr_port_seen(&L, 0, PR_PORT_IWLQ), lq);
    CHECK_EQ_INT(L.n, 1);
    CHECK(pr_get(&L, 7) == NULL);
    CHECK_EQ_INT(L.n_notes, 0);
    CHECK_EQ_INT(pr_get(&L, lq)->model, PR_MODEL_IWLQ);
    CHECK_EQ_INT(pr_port_seen(&L, 0, PR_PORT_IWLQ), lq);
    CHECK_EQ_INT(L.n, 1);
}

// "Something else" is the person's word that the port is theirs to leave alone. A printer
// that answers the person's own Look for Printers replaces that record (W-1116; before, the
// answer was ignored).
static void test_something_else_replaced(void)
{
    fresh();
    int u = pr_port_seen(&L, 0, PR_PORT_SILENT);
    CHECK_EQ_INT(pr_set_model(&L, u, PR_MODEL_NONE), 0);
    CHECK(pr_port_said_other(&L, 0) == pr_get(&L, u));
    CHECK_EQ_INT(pr_port_seen(&L, 0, PR_PORT_IW2), PR_SEEN_AGAIN);       // once: nothing
    CHECK_EQ_INT(pr_get(&L, u)->kind, PR_KIND_UNKNOWN);
    CHECK_EQ_INT(L.n, 1);
    int iw = pr_port_seen(&L, 0, PR_PORT_IW2);
    CHECK(iw >= 0 && iw != u);
    CHECK(pr_get(&L, u) == NULL);
    CHECK(pr_port_said_other(&L, 0) == NULL);
    CHECK_EQ_INT(L.n, 1);
    const pr_rec_t *r = pr_get(&L, iw);
    CHECK_EQ_INT(r->kind, PR_KIND_IMAGEWRITER);
    CHECK_EQ_INT(r->model, PR_MODEL_IW2);
    CHECK_EQ_INT(r->shared, 1);
    CHECK_EQ_INT(r->found_auto, 1);
    CHECK(strcmp(r->name, "ImageWriter II") == 0);
    CHECK_EQ_INT(L.n_notes, 0);
    // A StyleWriter the same, beside a record of another model.
    int sw = pr_add_port(&L, PR_MODEL_SW2);
    CHECK_EQ_INT(pr_set_model(&L, sw, PR_MODEL_NONE), 0);
    CHECK(pr_port_said_other(&L, 0) == pr_get(&L, sw));
    int cs = seen_sw(PR_MODEL_SWC2400);
    CHECK(cs >= 0 && cs != sw);
    CHECK(pr_get(&L, sw) == NULL);
    CHECK_EQ_INT(L.n, 2);
    CHECK_EQ_INT(pr_get(&L, cs)->model, PR_MODEL_SWC2400);
    CHECK_EQ_INT(pr_get(&L, iw)->model, PR_MODEL_IW2);
    // Replaced by a model that has its record already: it just goes. R16: the first answer is
    // asked again even so (it would change the list), and another model in between starts
    // over; the second in a row removes the Something else record.
    int x = pr_add_port(&L, PR_MODEL_SW1200);
    CHECK_EQ_INT(pr_set_model(&L, x, PR_MODEL_NONE), 0);
    CHECK_EQ_INT(L.n, 3);
    CHECK_EQ_INT(pr_port_seen(&L, 0, PR_PORT_IW2), PR_SEEN_AGAIN);
    CHECK_EQ_INT(L.n, 3);
    CHECK_EQ_INT(pr_port_seen(&L, 0, PR_PORT_IWLQ), PR_SEEN_AGAIN);      // another model: starts over
    CHECK_EQ_INT(pr_port_seen(&L, 0, PR_PORT_IW2), PR_SEEN_AGAIN);
    CHECK_EQ_INT(L.n, 3);
    CHECK_EQ_INT(pr_port_seen(&L, 0, PR_PORT_IW2), iw);
    CHECK_EQ_INT(L.n, 2);
    CHECK(pr_get(&L, x) == NULL);
    CHECK(pr_port_said_other(&L, 0) == NULL);
    // One Something else per port: a second record can't be made one while the first is,
    // by the page's sentence; the record that is one may be set so again.
    CHECK_EQ_INT(pr_set_model(&L, cs, PR_MODEL_NONE), 0);
    CHECK(pr_port_said_other(&L, 0) == pr_get(&L, cs));
    CHECK_EQ_INT(pr_set_model(&L, iw, PR_MODEL_NONE), -2);
    CHECK_EQ_INT(pr_get(&L, iw)->kind, PR_KIND_IMAGEWRITER);
    CHECK_EQ_INT(pr_set_model(&L, cs, PR_MODEL_NONE), 0);
    pr_post_t o;
    char body[80];
    snprintf(body, sizeof body, "{\"id\":%d,\"model\":\"none\"}", iw);
    CHECK_EQ_INT(pr_post(&L, body, &o), -1);
    CHECK(strcmp(o.err, "Something else is already in Printers.") == 0);
    CHECK_EQ_INT(o.changed, 0);
    CHECK_EQ_INT(pr_get(&L, iw)->model, PR_MODEL_IW2);
    CHECK(pr_port_said_other(&L, 0) == pr_get(&L, cs));
    // Once it is a model again, the other may be Something else.
    CHECK_EQ_INT(pr_set_model(&L, cs, PR_MODEL_SWC2400), 0);
    CHECK_EQ_INT(pr_post(&L, body, &o), 0);
    CHECK(pr_port_said_other(&L, 0) == pr_get(&L, iw));
    CHECK_EQ_INT(L.n, 2);
}

// Each port record has a uuid of its own: the list's epoch and MAC with the model and the
// family at offset 28, made once and never changed. A new record whose model form is taken
// (by a record since corrected to another model) sets the model byte's top bit.
static void test_port_uuid_per_model(void)
{
    fresh();
    int iw = seen_iw(PR_PORT_IW2);
    int lq = seen_iw(PR_PORT_IWLQ);
    int sw = seen_sw(PR_MODEL_SW2);
    const char *a = pr_get(&L, iw)->uuid, *b = pr_get(&L, lq)->uuid, *c = pr_get(&L, sw)->uuid;
    CHECK_EQ_INT(strlen(a), 45);
    CHECK(strncmp(a, "urn:uuid:41575254-4c57-0001-", 28) == 0);     // the epoch, 1
    CHECK(strncmp(a + 28, "0101", 4) == 0);
    CHECK(strncmp(b + 28, "0201", 4) == 0);
    CHECK(strncmp(c + 28, "0502", 4) == 0);
    CHECK(strcmp(a + 32, b + 32) == 0 && strcmp(a + 32, c + 32) == 0);   // the MAC
    CHECK(strcmp(a, b) != 0 && strcmp(a, c) != 0 && strcmp(b, c) != 0);
    // Corrected to another model, a record keeps its uuid; a new record of the model it had
    // takes the form with the top bit, and a third the next.
    CHECK_EQ_INT(pr_remove(&L, lq), 0);
    CHECK_EQ_INT(pr_set_model(&L, iw, PR_MODEL_IWLQ), 0);
    CHECK(strcmp(pr_get(&L, iw)->uuid, a) == 0);
    int iw2 = seen_iw(PR_PORT_IW2);
    CHECK(strncmp(pr_get(&L, iw2)->uuid + 28, "8101", 4) == 0);
    CHECK(strcmp(pr_get(&L, iw2)->uuid + 32, a + 32) == 0);
    CHECK_EQ_INT(pr_set_model(&L, iw2, PR_MODEL_IW1), 0);
    CHECK(strncmp(pr_get(&L, iw2)->uuid + 28, "8101", 4) == 0);
    int iw3 = seen_iw(PR_PORT_IW2);
    CHECK(strncmp(pr_get(&L, iw3)->uuid + 28, "4101", 4) == 0);
    // A family the person changes keeps it too: the record is the printer it was to phones.
    fresh();
    iw = seen_iw(PR_PORT_IW2);
    char u[46];
    strcpy(u, pr_get(&L, iw)->uuid);
    CHECK_EQ_INT(pr_set_model(&L, iw, PR_MODEL_SW2), 0);
    CHECK(strcmp(pr_get(&L, iw)->uuid, u) == 0);
    CHECK_EQ_INT(pr_set_model(&L, iw, PR_MODEL_NONE), 0);
    CHECK(strcmp(pr_get(&L, iw)->uuid, u) == 0);
    CHECK_EQ_INT(pr_set_model(&L, iw, PR_MODEL_IWLQ), 0);
    CHECK(strcmp(pr_get(&L, iw)->uuid, u) == 0);
    // Add a Printer… and the Unknown printer get theirs the same way.
    fresh();
    int cs = pr_add_port(&L, PR_MODEL_SWC2500);
    CHECK(strncmp(pr_get(&L, cs)->uuid + 28, "0a02", 4) == 0);
    int o = pr_add_port(&L, PR_MODEL_IW1);
    CHECK(strncmp(pr_get(&L, o)->uuid + 28, "0301", 4) == 0);
    fresh();
    int un = pr_port_seen(&L, 0, PR_PORT_SILENT);
    CHECK(strncmp(pr_get(&L, un)->uuid + 28, "0001", 4) == 0);
    strcpy(u, pr_get(&L, un)->uuid);
    CHECK_EQ_INT(seen_iw(PR_PORT_IW2), un);
    CHECK(strcmp(pr_get(&L, un)->uuid, u) == 0);
}

// W-1099: the start page rides in the record's lw_info_t. Every answered
// query asks the printer again and brings it, so the record follows the
// printer; a query that fails changes nothing; the stored list keeps it.
static void test_start_page_kept(void)
{
    fresh();
    int lw = pr_at_seen(&L, PR_WHERE_CABLE, P("NTR"), P("LaserWriter"), 0);
    lw_parse_t q;
    lw_parse_init(&q);
    const char *a = "aw:product=LaserWriter Personal NTR\raw:startpage=false\raw:probe=256 1\raw:end\r";
    lw_parse_feed(&q, (const uint8_t *)a, strlen(a));
    pr_at_queried(&L, lw, 1, &q.info);
    CHECK_EQ_INT(pr_get(&L, lw)->lw.start_page, LW_START_OFF);
    lw_parse_init(&q);                                      // switched on again: asked again
    a = "aw:product=LaserWriter Personal NTR\raw:startpage=true\raw:probe=256 1\raw:end\r";
    lw_parse_feed(&q, (const uint8_t *)a, strlen(a));
    pr_at_queried(&L, lw, 1, &q.info);
    CHECK_EQ_INT(pr_get(&L, lw)->lw.start_page, LW_START_ON);
    pr_at_queried(&L, lw, 0, NULL);                         // no answer: as it was
    CHECK_EQ_INT(pr_get(&L, lw)->lw.start_page, LW_START_ON);
    static uint8_t buf[4096];
    size_t n = pr_save(&L, buf, sizeof buf);
    pr_list_t M;
    pr_init(&M, MAC, 1);
    CHECK_EQ_INT(pr_load(&M, buf, n), 0);
    CHECK_EQ_INT(pr_get(&M, lw)->lw.start_page, LW_START_ON);
}

// W-1098: a LaserWriter's query answered on `where` at node, with its page
// count; the id the answers went to.
static int lw_answers(int id, pr_where_t where, uint8_t node, int32_t pages, const char *product,
                      const pr_live_t *live)
{
    lw_info_t info;
    lw_info_default(&info);
    strcpy(info.product, product);
    static const pr_live_t none[PR_MAX];
    int got = pr_at_answered(&L, id, where, 0, node, pages, &info, live ? live : none);
    pr_at_queried(&L, got, 1, &info);
    return got;
}

static const char NTR[] = "LaserWriter Personal NTR";

// A LaserWriter renamed (LaserWriter Utility, or a new owner) comes back at
// the address it had under its new name. Its record goes on -- its uuid, its
// AirPrint printer, its settings -- under the new name, and no printer is
// found.
static void test_at_renamed(void)
{
    fresh();
    int a = pr_at_seen(&L, PR_WHERE_CABLE, P("Personal LaserWriter NTR"), P("LaserWriter"), 0);
    CHECK_EQ_INT(lw_answers(a, PR_WHERE_CABLE, 233, 10287, NTR, NULL), a);
    pr_get(&L, a)->gain = 20;
    char uuid[46];
    strcpy(uuid, pr_get(&L, a)->uuid);
    int notes = L.n_notes;

    int b = pr_at_seen(&L, PR_WHERE_CABLE, P("Wells's LaserWriter"), P("LaserWriter"), 0);
    CHECK(b >= 0 && b != a);
    CHECK_EQ_INT(L.n, 2);
    CHECK_EQ_INT(lw_answers(b, PR_WHERE_CABLE, 233, 10290, NTR, NULL), a);
    CHECK_EQ_INT(L.n, 1);
    CHECK(pr_get(&L, b) == NULL);
    const pr_rec_t *r = pr_get(&L, a);
    CHECK(r->nbp[0] == 19 && !memcmp(r->nbp + 1, "Wells's LaserWriter", 19));
    CHECK(strcmp(r->name, "Wells's LaserWriter") == 0);   // its own name follows
    CHECK(strcmp(r->uuid, uuid) == 0);
    CHECK_EQ_INT(r->shared, 1);
    CHECK_EQ_INT(r->gain, 20);
    CHECK_EQ_INT(L.n_notes, notes);                        // nothing found
    const pr_seen_t *s = pr_seen_of(&L, a);
    CHECK(s && s->pages == 10290 && s->node == 233 && s->where == PR_WHERE_CABLE);
    CHECK(pr_seen_of(&L, b) == NULL);

    // Renamed again, and its count not given this time: the last one stands.
    int c = pr_at_seen(&L, PR_WHERE_CABLE, P("Den"), P("LaserWriter"), 0);
    CHECK_EQ_INT(lw_answers(c, PR_WHERE_CABLE, 233, 10301, NTR, NULL), a);
    CHECK_EQ_INT(lw_answers(a, PR_WHERE_CABLE, 233, -1, NTR, NULL), a);
    CHECK_EQ_INT(pr_seen_of(&L, a)->pages, 10301);
    CHECK(strcmp(pr_get(&L, a)->name, "Den") == 0);
}

// A name the person gave it stays.
static void test_at_renamed_named(void)
{
    fresh();
    int a = pr_at_seen(&L, PR_WHERE_CABLE, P("Personal LaserWriter NTR"), P("LaserWriter"), 0);
    lw_answers(a, PR_WHERE_CABLE, 233, 10287, NTR, NULL);
    CHECK_EQ_INT(pr_rename(&L, a, "Front Office"), 0);
    int b = pr_at_seen(&L, PR_WHERE_CABLE, P("Wells's LaserWriter"), P("LaserWriter"), 0);
    CHECK_EQ_INT(lw_answers(b, PR_WHERE_CABLE, 233, 10290, NTR, NULL), a);
    CHECK(strcmp(pr_get(&L, a)->name, "Front Office") == 0);
    CHECK(pr_get(&L, a)->nbp[0] == 19);
}

// Not a rename: fewer pages, another product, link or address, the old name
// still answering, a count not given now or then, or a printer the list
// already had.
static void test_at_not_renamed(void)
{
    static const struct {
        pr_where_t where;
        uint8_t node;
        int32_t pages, old_pages;
        const char *product;
        int live;
    } cases[] = {
        { PR_WHERE_CABLE, 233, 10000, 10287, NTR, 0 },
        { PR_WHERE_CABLE, 233, 10290, 10287, "LaserWriter II NT", 0 },
        { PR_WHERE_NETWORK, 233, 10290, 10287, NTR, 0 },
        { PR_WHERE_CABLE, 234, 10290, 10287, NTR, 0 },
        { PR_WHERE_CABLE, 233, 10290, 10287, NTR, 1 },
        { PR_WHERE_CABLE, 233, -1, 10287, NTR, 0 },
        { PR_WHERE_CABLE, 233, 10290, -1, NTR, 0 },
    };
    for (size_t k = 0; k < sizeof cases / sizeof cases[0]; k++) {
        fresh();
        int a = pr_at_seen(&L, PR_WHERE_CABLE, P("Personal LaserWriter NTR"), P("LaserWriter"), 0);
        lw_answers(a, PR_WHERE_CABLE, 233, cases[k].old_pages, NTR, NULL);
        int b = pr_at_seen(&L, cases[k].where, P("Wells's LaserWriter"), P("LaserWriter"), 0);
        pr_live_t live[PR_MAX] = { 0 };
        if (cases[k].live) live[pr_index(&L, a)].present = 1;
        if (lw_answers(b, cases[k].where, cases[k].node, cases[k].pages, cases[k].product, live) != b)
            fprintf(stderr, "  case %zu taken for a rename\n", k);
        CHECK_EQ_INT(L.n, 2);
        CHECK(pr_get(&L, a)->nbp[0] == 24);
        CHECK_EQ_INT(pr_get(&L, b)->identified, 1);
    }

    fresh();
    int a = pr_at_seen(&L, PR_WHERE_CABLE, P("Personal LaserWriter NTR"), P("LaserWriter"), 0);
    lw_answers(a, PR_WHERE_CABLE, 233, 10287, NTR, NULL);
    int b = pr_at_seen(&L, PR_WHERE_CABLE, P("Office"), P("LaserWriter"), 0);
    lw_answers(b, PR_WHERE_CABLE, 40, 500, NTR, NULL);
    CHECK_EQ_INT(lw_answers(b, PR_WHERE_CABLE, 233, 20000, NTR, NULL), b);   // it moved
    CHECK_EQ_INT(L.n, 2);
}

// The addresses and counts are stored apart from the list (its blob is as
// it was, so a firmware without them reads it); a printer removed takes its
// own with it, and one for a printer not in the list is not read back.
static void test_seen_save_load(void)
{
    fresh();
    int a = pr_at_seen(&L, PR_WHERE_CABLE, P("Personal LaserWriter NTR"), P("LaserWriter"), 0);
    lw_answers(a, PR_WHERE_CABLE, 233, 10287, NTR, NULL);
    int b = pr_at_seen(&L, PR_WHERE_NETWORK, P("Office"), P("LaserWriter"), 0);
    lw_info_t info;
    lw_info_default(&info);
    static const pr_live_t none[PR_MAX];
    pr_at_answered(&L, b, PR_WHERE_NETWORK, 0xFF2A, 12, 500, &info, none);
    pr_at_queried(&L, b, 1, &info);

    static uint8_t list[4096], seen[256], bare[4096];
    size_t ln = pr_save(&L, list, sizeof list);
    size_t sn = pr_seen_save(&L, seen, sizeof seen);
    CHECK(ln > 0 && sn > 0);
    pr_list_t M = L;
    memset(M.seen, 0, sizeof M.seen);
    CHECK_EQ_INT(pr_save(&M, bare, sizeof bare), ln);     // the list's blob is the same
    CHECK(!memcmp(list, bare, ln));

    pr_init(&M, MAC, 1);
    CHECK_EQ_INT(pr_load(&M, list, ln), 0);
    CHECK_EQ_INT(pr_seen_load(&M, seen, sn), 0);
    const pr_seen_t *s = pr_seen_of(&M, b);
    CHECK(s && s->where == PR_WHERE_NETWORK && s->net == 0xFF2A && s->node == 12 && s->pages == 500);
    CHECK(pr_seen_of(&M, a) && pr_seen_of(&M, a)->pages == 10287);

    CHECK_EQ_INT(pr_remove(&M, a), 0);
    CHECK(pr_seen_of(&M, a) == NULL);
    pr_list_t N;
    pr_init(&N, MAC, 1);
    CHECK_EQ_INT(pr_load(&N, list, ln), 0);
    CHECK_EQ_INT(pr_remove(&N, b), 0);
    CHECK_EQ_INT(pr_seen_load(&N, seen, sn), 0);
    CHECK(pr_seen_of(&N, b) == NULL);                      // not in the list
    CHECK(pr_seen_of(&N, a) != NULL);

    CHECK_EQ_INT(pr_seen_load(&N, (const uint8_t *)"PS", 2), -1);
    seen[2] = 99;                                          // a newer form
    CHECK_EQ_INT(pr_seen_load(&N, seen, sn), -1);
    CHECK_EQ_INT(pr_seen_save(&L, seen, 4), 0);            // too small: nothing
}

// ------------------------------------------------------------- W-1103: StyleWriters

static const pr_model_t SW_ALL[] = { PR_MODEL_SW1, PR_MODEL_SW2, PR_MODEL_SW1200, PR_MODEL_SWC1500,
                                     PR_MODEL_SWC2200, PR_MODEL_SWC2400, PR_MODEL_SWC2500 };
static const char *const SW_NAMES[] = { "StyleWriter", "StyleWriter II", "StyleWriter 1200",
                                        "Color StyleWriter 1500", "Color StyleWriter 2200",
                                        "Color StyleWriter 2400", "Color StyleWriter 2500" };
static const sw_model_t SW_TO[] = { SW_ORIGINAL, SW_II, SW_1200, SW_C1500, SW_C2200, SW_C2400,
                                    SW_C2500 };

// The seven models are appended after the ImageWriters' (stored numbers keep
// theirs), named as sw_model names them, and map both ways to sw_model_t.
static void test_sw_models(void)
{
    CHECK_EQ_INT(PR_KIND_STYLEWRITER, 4);                   // appended: stored kinds keep theirs
    CHECK_EQ_INT(PR_MODEL_IW1, 3);
    CHECK_EQ_INT(PR_MODEL_SW1, 4);
    CHECK_EQ_INT(PR_MODEL_SWC2500, 10);
    CHECK(strcmp(pr_kind_name(PR_KIND_STYLEWRITER), "stylewriter") == 0);
    for (size_t i = 0; i < sizeof SW_ALL / sizeof SW_ALL[0]; i++) {
        CHECK(strcmp(pr_model_name(SW_ALL[i]), SW_NAMES[i]) == 0);
        CHECK(strcmp(pr_model_name(SW_ALL[i]), sw_spec(SW_TO[i])->name) == 0);
        CHECK_EQ_INT(pr_model_to_sw(SW_ALL[i]), SW_TO[i]);
        CHECK_EQ_INT(pr_model_from_sw(SW_TO[i]), SW_ALL[i]);
    }
    CHECK_EQ_INT(pr_model_to_sw(PR_MODEL_NONE), SW_NONE);
    CHECK_EQ_INT(pr_model_to_sw(PR_MODEL_IW2), SW_NONE);
    CHECK_EQ_INT(pr_model_to_sw((pr_model_t)(PR_MODEL_SWC2500 + 1)), SW_NONE);
    CHECK_EQ_INT(pr_model_from_sw(SW_NONE), PR_MODEL_NONE);
    CHECK(strcmp(pr_model_name(PR_MODEL_IW2), "ImageWriter II") == 0);   // as it was
    CHECK(strcmp(pr_model_name(PR_MODEL_SEL300 + 1), "") == 0);   // W-1146: the Select follows the LS
}

// A StyleWriter that answers on an empty port (twice, W-1116): a shared record named by its
// model.
static void test_sw_port_found(void)
{
    fresh();
    CHECK_EQ_INT(pr_port_seen_sw(&L, 0, PR_MODEL_SW2), PR_SEEN_AGAIN);
    CHECK_EQ_INT(L.n, 0);
    int found = pr_port_seen_sw(&L, 0, PR_MODEL_SW2);
    const pr_rec_t *r = pr_port(&L);
    CHECK(r != NULL && r->id == found);
    CHECK_EQ_INT(L.n, 1);
    CHECK_EQ_INT(r->where, PR_WHERE_PORT);
    CHECK_EQ_INT(r->kind, PR_KIND_STYLEWRITER);
    CHECK_EQ_INT(r->model, PR_MODEL_SW2);
    CHECK(strcmp(r->name, "StyleWriter II") == 0);
    CHECK_EQ_INT(r->shared, 1);
    CHECK_EQ_INT(r->identified, 1);
    CHECK_EQ_INT(r->found_auto, 1);
    CHECK_EQ_INT(strlen(r->uuid), 45);
    CHECK_EQ_INT(L.n_notes, 0);
    CHECK_EQ_INT(pr_port_is_stylewriter(&L, 0), 1);
    CHECK_EQ_INT(pr_port_is_imagewriter(&L, 0), 0);
    int id = r->id;
    CHECK_EQ_INT(pr_port_seen_sw(&L, 0, PR_MODEL_SW2), id);    // again: no churn
    CHECK_EQ_INT(L.n, 1);
    CHECK_EQ_INT(L.n_notes, 0);
    CHECK_EQ_INT(pr_port_seen(&L, 0, PR_PORT_NOTHING), id);
    CHECK_EQ_INT(pr_port_seen(&L, 0, PR_PORT_SILENT), id);     // a lost answer changes nothing
    CHECK_EQ_INT(pr_get(&L, id)->kind, PR_KIND_STYLEWRITER);
    CHECK_EQ_INT(L.n_notes, 0);
    CHECK_EQ_INT(pr_port_seen_sw(&L, 0, PR_MODEL_NONE), -1);   // not a StyleWriter model: ignored
    CHECK_EQ_INT(pr_port_seen_sw(&L, 0, PR_MODEL_IW2), -1);
    CHECK_EQ_INT(L.n_notes, 0);
    CHECK_EQ_INT(pr_get(&L, id)->model, PR_MODEL_SW2);

    // The unknown printer that answers: found, shared, named by its model (test_unknown_goes
    // has the rest; the person's "Something else" is test_something_else_replaced's).
    fresh();
    int u = pr_port_seen(&L, 0, PR_PORT_SILENT);
    CHECK_EQ_INT(notes_of(PR_NOTE_UNKNOWN_PORT), 1);
    CHECK_EQ_INT(seen_sw(PR_MODEL_SWC2500), u);
    CHECK_EQ_INT(pr_get(&L, u)->kind, PR_KIND_STYLEWRITER);
    CHECK(strcmp(pr_get(&L, u)->name, "Color StyleWriter 2500") == 0);
    CHECK_EQ_INT(pr_get(&L, u)->shared, 1);
    CHECK_EQ_INT(notes_of(PR_NOTE_UNKNOWN_PORT), 0);
    // The Apple screen is a StyleWriter's: a record the person makes an ImageWriter loses it.
    strcpy(pr_get(&L, u)->dither, "apple");
    CHECK_EQ_INT(pr_set_model(&L, u, PR_MODEL_IWLQ), 0);
    CHECK(strcmp(pr_get(&L, u)->dither, "atkinson") == 0);
}

// A first sighting stranded when the person then picks Something else, or removes the record
// on the port, must not count as the first of the two answers that make a change: what
// forgets the port's answer (R10, R19) forgets the pending sighting too.
static void test_pending_forgotten(void)
{
    fresh();
    int u = pr_port_seen(&L, 0, PR_PORT_SILENT);                        // the Unknown printer
    CHECK_EQ_INT(pr_port_seen(&L, 0, PR_PORT_IW2), PR_SEEN_AGAIN);      // sighted once
    CHECK_EQ_INT(pr_set_model(&L, u, PR_MODEL_NONE), 0);             // the person: Something else
    CHECK_EQ_INT(pr_port_heard(&L, 0), PR_HEARD_NONE);
    CHECK_EQ_INT(pr_port_seen(&L, 0, PR_PORT_IW2), PR_SEEN_AGAIN);      // the first again, not the second
    CHECK(pr_port_said_other(&L, 0) == pr_get(&L, u));                  // their choice stands
    CHECK(pr_port_seen(&L, 0, PR_PORT_IW2) > 0);                        // the second in a row replaces it
    CHECK(pr_port_said_other(&L, 0) == NULL);
    // Removing the record on the port the same.
    fresh();
    int iw = seen_iw(PR_PORT_IW2);
    CHECK_EQ_INT(pr_port_seen(&L, 0, PR_PORT_IWLQ), PR_SEEN_AGAIN);
    CHECK_EQ_INT(pr_remove(&L, iw), 0);                              // the one on the port (by fallback)
    CHECK_EQ_INT(pr_port_heard(&L, 0), PR_HEARD_NONE);
    CHECK_EQ_INT(pr_port_seen(&L, 0, PR_PORT_IWLQ), PR_SEEN_AGAIN);
    CHECK_EQ_INT(L.n, 0);
    CHECK(pr_port_seen(&L, 0, PR_PORT_IWLQ) > 0);
    CHECK_EQ_INT(L.n, 1);
}

// The full sequence says the person's pick was another StyleWriter: the record takes the
// printer's word, quietly, and keeps what the person decided about it.
static void test_sw_found(void)
{
    fresh();
    pr_post_t r;
    CHECK_EQ_INT(pr_post(&L, "{\"add_port\":\"Color StyleWriter 2200\"}", &r), 0);
    int id = pr_port(&L)->id;
    char uuid[46];
    strcpy(uuid, pr_port(&L)->uuid);
    pr_set_shared(&L, id, 0);
    CHECK_EQ_INT(pr_port_sw_found(&L, 0, 0, PR_MODEL_SWC2200), 0);       // as picked: no change
    CHECK_EQ_INT(pr_port_sw_found(&L, 0, 0, PR_MODEL_SWC2500), 1);
    const pr_rec_t *p = pr_port(&L);
    CHECK_EQ_INT(p->model, PR_MODEL_SWC2500);
    CHECK(strcmp(p->name, "Color StyleWriter 2500") == 0);
    CHECK_EQ_INT(p->shared, 0);                                       // still off, as the person left it
    CHECK_EQ_INT(p->found_auto, 0);
    CHECK(strcmp(p->uuid, uuid) == 0);
    CHECK_EQ_INT(L.n_notes, 0);
    // The full sequence's answer is the port's last answer: the record is on the port now.
    CHECK_EQ_INT(pr_port_heard(&L, 0), PR_HEARD_STYLEWRITER);
    CHECK(pr_port_current(&L, 0) == p);
    pr_rename(&L, id, "Desk");
    CHECK_EQ_INT(pr_port_sw_found(&L, 0, 0, PR_MODEL_SW2), 1);
    CHECK(strcmp(pr_port(&L)->name, "Desk") == 0);
    // Not a StyleWriter model, not a StyleWriter record, no port.
    CHECK_EQ_INT(pr_port_sw_found(&L, 0, 0, PR_MODEL_IW2), 0);
    CHECK_EQ_INT(pr_port_sw_found(&L, 0, 0, PR_MODEL_NONE), 0);
    pr_set_model(&L, id, PR_MODEL_IW2);
    CHECK_EQ_INT(pr_port_sw_found(&L, 0, 0, PR_MODEL_SW2), 0);
    CHECK_EQ_INT(pr_get(&L, id)->kind, PR_KIND_IMAGEWRITER);
    fresh();
    CHECK_EQ_INT(pr_port_sw_found(&L, 0, 0, PR_MODEL_SW2), 0);
    // W-1116: a model that has its own record already is not taken by another; the id <= 0
    // reach corrects the one on the port when that is a StyleWriter.
    int a = pr_add_port(&L, PR_MODEL_SWC2200);
    int b = pr_add_port(&L, PR_MODEL_SW2);
    CHECK_EQ_INT(pr_port_sw_found(&L, 0, 0, PR_MODEL_SW2), 0);
    CHECK_EQ_INT(pr_get(&L, a)->model, PR_MODEL_SWC2200);
    CHECK_EQ_INT(pr_get(&L, b)->model, PR_MODEL_SW2);
    seen_sw(PR_MODEL_SW2);
    CHECK_EQ_INT(pr_port_sw_found(&L, 0, 0, PR_MODEL_SW1200), 1);
    CHECK_EQ_INT(pr_get(&L, b)->model, PR_MODEL_SW1200);
    CHECK_EQ_INT(pr_get(&L, a)->model, PR_MODEL_SWC2200);

    // W-1116: by id, the full sequence corrects exactly the record the person picked, not the
    // newest StyleWriter, and that record is the one on the port after.
    fresh();
    int c = pr_add_port(&L, PR_MODEL_SW2);
    int d = pr_add_port(&L, PR_MODEL_SWC2500);
    CHECK_EQ_INT(pr_port_sw_found(&L, 0, c, PR_MODEL_SW1200), 1);        // the older record, by id
    CHECK_EQ_INT(pr_get(&L, c)->model, PR_MODEL_SW1200);
    CHECK_EQ_INT(pr_get(&L, d)->model, PR_MODEL_SWC2500);             // the newer one untouched
    CHECK(pr_port_current(&L, 0) == pr_get(&L, c));
    // The picked record's model already matches the answer: no change, still on the port.
    CHECK_EQ_INT(pr_port_sw_found(&L, 0, c, PR_MODEL_SW1200), 0);
    CHECK(pr_port_current(&L, 0) == pr_get(&L, c));
    // The answer names a model another record has: that record is the one on the port; the
    // picked record is left as the person set it.
    CHECK_EQ_INT(pr_port_sw_found(&L, 0, c, PR_MODEL_SWC2500), 0);
    CHECK_EQ_INT(pr_get(&L, c)->model, PR_MODEL_SW1200);
    CHECK(pr_port_current(&L, 0) == pr_get(&L, d));
    // id names a record that is no longer a StyleWriter: nothing.
    pr_set_model(&L, c, PR_MODEL_IW2);
    CHECK_EQ_INT(pr_port_sw_found(&L, 0, c, PR_MODEL_SW2), 0);
}

// A model the person picks reaches the same places; the uuid is the record's for its life
// (W-1116: the family no longer makes a new one).
static void test_sw_set_model(void)
{
    fresh();
    int id = seen_iw(PR_PORT_IW2);
    char iw_uuid[46];
    strcpy(iw_uuid, pr_get(&L, id)->uuid);
    CHECK_EQ_INT(pr_set_model(&L, id, PR_MODEL_SWC1500), 0);
    const pr_rec_t *r = pr_get(&L, id);
    CHECK_EQ_INT(r->kind, PR_KIND_STYLEWRITER);
    CHECK(strcmp(r->name, "Color StyleWriter 1500") == 0);
    CHECK(strcmp(r->uuid, iw_uuid) == 0);
    CHECK_EQ_INT(r->shared, 1);
    CHECK_EQ_INT(r->found_auto, 0);
    CHECK_EQ_INT(pr_set_model(&L, id, (pr_model_t)(PR_MODEL_SWC2500 + 1)), -1);
    CHECK_EQ_INT(pr_set_model(&L, id, PR_MODEL_NONE), 0);        // "Something else"
    CHECK_EQ_INT(pr_get(&L, id)->kind, PR_KIND_UNKNOWN);
    CHECK_EQ_INT(pr_get(&L, id)->shared, 0);
    CHECK_EQ_INT(pr_port_is_stylewriter(&L, 0), 0);
    CHECK_EQ_INT(pr_set_model(&L, id, PR_MODEL_IW2), 0);
    CHECK(strcmp(pr_get(&L, id)->uuid, iw_uuid) == 0);

    // A migrated board's old uuid is an ImageWriter's: a model change within ImageWriters leaves it.
    fresh();
    pr_legacy_t o = legacy(1);
    pr_migrate(&L, &o);
    id = pr_port(&L)->id;
    CHECK_EQ_INT(pr_set_model(&L, id, PR_MODEL_IWLQ), 0);
    CHECK(strcmp(pr_get(&L, id)->uuid, "urn:uuid:41575254-4552-0001-10bd-a36e2434") == 0);

    // An AppleTalk printer takes no model.
    int lw = pr_at_seen(&L, PR_WHERE_CABLE, P("Office"), P("LaserWriter"), 0);
    CHECK_EQ_INT(pr_set_model(&L, lw, PR_MODEL_SW2), -1);
}

static void test_sw_add_port(void)
{
    fresh();
    pr_post_t r;
    CHECK_EQ_INT(pr_post(&L, "{\"add_port\":\"Color StyleWriter 2500\"}", &r), 0);
    CHECK_EQ_INT(r.changed, 1);
    const pr_rec_t *p = pr_port(&L);
    CHECK(p != NULL);
    CHECK_EQ_INT(p->kind, PR_KIND_STYLEWRITER);
    CHECK_EQ_INT(p->model, PR_MODEL_SWC2500);
    CHECK_EQ_INT(p->shared, 1);
    CHECK_EQ_INT(p->found_auto, 0);
    CHECK(strcmp(p->name, "Color StyleWriter 2500") == 0);
    CHECK_EQ_INT(strlen(p->uuid), 45);
    CHECK_EQ_INT(r.confirm_sw_id, p->id);                    // the full sequence confirms the pick
    CHECK_EQ_INT(r.model_id, p->id);                         // and the port is asked again
    CHECK_EQ_INT(r.clean_id, -1);
    CHECK_EQ_INT(L.n, 1);
    int id = p->id;
    // Again, with that record there (W-1116): a second record, and its own id to confirm.
    CHECK_EQ_INT(pr_post(&L, "{\"add_port\":\"StyleWriter 1200\"}", &r), 0);
    CHECK_EQ_INT(L.n, 2);
    CHECK_EQ_INT(pr_get(&L, id)->model, PR_MODEL_SWC2500);
    const pr_rec_t *q = pr_port_of(&L, PR_MODEL_SW1200);
    CHECK(q != NULL && q->id != id);
    CHECK_EQ_INT(r.confirm_sw_id, q->id);
    // An ImageWriter's pick confirms nothing (ESC ? is its own, at line-up).
    CHECK_EQ_INT(pr_post(&L, "{\"add_port\":\"ImageWriter LQ\"}", &r), 0);
    CHECK_EQ_INT(r.confirm_sw_id, -1);
    CHECK_EQ_INT(r.model_id, pr_port_of(&L, PR_MODEL_IWLQ)->id);   // but the port is asked again
    CHECK_EQ_INT(L.n, 3);
    CHECK_EQ_INT(pr_port(&L)->kind, PR_KIND_STYLEWRITER);     // the oldest stays the port's
    CHECK_EQ_INT(pr_post(&L, "{\"add_port\":\"Color StyleWriter 9000\"}", &r), -1);
    CHECK_EQ_INT(pr_post(&L, "{\"add_port\":\"none\"}", &r), -1);
    // Every one of the seven by the name the page sends: the two there already are refused
    // with the page's sentence, the rest add.
    for (size_t i = 0; i < sizeof SW_ALL / sizeof SW_ALL[0]; i++) {
        char body[80];
        snprintf(body, sizeof body, "{\"add_port\":\"%s\"}", SW_NAMES[i]);
        int there = SW_ALL[i] == PR_MODEL_SWC2500 || SW_ALL[i] == PR_MODEL_SW1200;
        CHECK_EQ_INT(pr_post(&L, body, &r), there ? -1 : 0);
        CHECK(pr_port_of(&L, SW_ALL[i]) != NULL);
        if (there) {
            char want[80];
            snprintf(want, sizeof want, "%s is already in Printers.", SW_NAMES[i]);
            CHECK(strcmp(r.err, want) == 0);
        } else {
            CHECK_EQ_INT(r.confirm_sw_id, pr_port_of(&L, SW_ALL[i])->id);
        }
    }
    CHECK_EQ_INT(L.n, 8);
    CHECK_EQ_INT(pr_port_count(&L), 8);

    // The unknown printer's notice: the model picked in its detail.
    fresh();
    id = pr_port_seen(&L, 0, PR_PORT_SILENT);
    char body[80];
    snprintf(body, sizeof body, "{\"id\":%d,\"model\":\"StyleWriter\"}", id);
    CHECK_EQ_INT(pr_post(&L, body, &r), 0);
    CHECK_EQ_INT(pr_get(&L, id)->kind, PR_KIND_STYLEWRITER);
    CHECK_EQ_INT(pr_get(&L, id)->model, PR_MODEL_SW1);
    CHECK(strcmp(pr_get(&L, id)->name, "StyleWriter") == 0);
    CHECK_EQ_INT(r.confirm_sw_id, id);
    CHECK_EQ_INT(notes_of(PR_NOTE_UNKNOWN_PORT), 0);
    snprintf(body, sizeof body, "{\"id\":%d,\"name\":\"Desk\"}", id);
    CHECK_EQ_INT(pr_post(&L, body, &r), 0);
    CHECK_EQ_INT(r.confirm_sw_id, -1);                       // only a model picked confirms
    CHECK_EQ_INT(r.model_id, -1);                            // a rename asks the port nothing
}

// "Clean Print Head": one cleaning, for a StyleWriter that has one.
static void test_sw_clean(void)
{
    fresh();
    pr_post_t r;
    char body[80];
    int id = seen_iw(PR_PORT_IW2);
    snprintf(body, sizeof body, "{\"id\":%d,\"clean\":true}", id);
    CHECK_EQ_INT(pr_post(&L, body, &r), -1);                 // an ImageWriter has none
    CHECK(strstr(r.err, "clean") != NULL);
    pr_set_model(&L, id, PR_MODEL_SW1);
    CHECK_EQ_INT(pr_post(&L, body, &r), -1);                 // nor the original StyleWriter
    CHECK_EQ_INT(r.clean_id, -1);
    for (size_t i = 1; i < sizeof SW_ALL / sizeof SW_ALL[0]; i++) {
        pr_set_model(&L, id, SW_ALL[i]);
        CHECK_EQ_INT(pr_post(&L, body, &r), 0);
        CHECK_EQ_INT(r.clean_id, id);
        CHECK_EQ_INT(r.changed, 0);                          // it changes no record
    }
    snprintf(body, sizeof body, "{\"id\":%d,\"clean\":false}", id);
    CHECK_EQ_INT(pr_post(&L, body, &r), 0);
    CHECK_EQ_INT(r.clean_id, -1);
    snprintf(body, sizeof body, "{\"id\":%d,\"name\":\"Den\"}", id);
    CHECK_EQ_INT(pr_post(&L, body, &r), 0);
    CHECK_EQ_INT(r.clean_id, -1);
    // With other changes: they are made, and the cleaning is asked for.
    snprintf(body, sizeof body, "{\"id\":%d,\"name\":\"Den\",\"clean\":true}", id);
    CHECK_EQ_INT(pr_post(&L, body, &r), 0);
    CHECK_EQ_INT(r.clean_id, id);
    CHECK_EQ_INT(r.changed, 1);
    // Not a LaserWriter, not an unknown printer, not a printer that is not there.
    int lw = pr_at_seen(&L, PR_WHERE_CABLE, P("Office"), P("LaserWriter"), 0);
    snprintf(body, sizeof body, "{\"id\":%d,\"clean\":true}", lw);
    CHECK_EQ_INT(pr_post(&L, body, &r), -1);
    pr_set_model(&L, id, PR_MODEL_NONE);
    snprintf(body, sizeof body, "{\"id\":%d,\"clean\":true}", id);
    CHECK_EQ_INT(pr_post(&L, body, &r), -1);
    CHECK_EQ_INT(pr_post(&L, "{\"id\":99,\"clean\":true}", &r), -1);
    // A post that asks for nothing clean leaves the new field unset.
    CHECK_EQ_INT(pr_post(&L, "{\"look\":true}", &r), 0);
    CHECK_EQ_INT(r.clean_id, -1);
    CHECK_EQ_INT(r.confirm_sw_id, -1);
}

// Apple's screen is a StyleWriter's alone.
static void test_sw_apple_screen(void)
{
    fresh();
    pr_post_t r;
    char body[96];
    int iw = seen_iw(PR_PORT_IW2);
    int lw = pr_at_seen(&L, PR_WHERE_CABLE, P("Office"), P("LaserWriter"), 0);
    snprintf(body, sizeof body, "{\"id\":%d,\"dither\":\"apple\"}", iw);
    CHECK_EQ_INT(pr_post(&L, body, &r), -1);
    CHECK(strstr(r.err, "halftone") != NULL);
    CHECK(strcmp(pr_get(&L, iw)->dither, "atkinson") == 0);
    snprintf(body, sizeof body, "{\"id\":%d,\"dither\":\"apple\"}", lw);
    CHECK_EQ_INT(pr_post(&L, body, &r), -1);
    pr_set_model(&L, iw, PR_MODEL_SW2);
    snprintf(body, sizeof body, "{\"id\":%d,\"dither\":\"apple\"}", iw);
    CHECK_EQ_INT(pr_post(&L, body, &r), 0);
    CHECK(strcmp(pr_get(&L, iw)->dither, "apple") == 0);
    CHECK_EQ_INT(r.screen_id, iw);
    snprintf(body, sizeof body, "{\"id\":%d,\"dither\":\"bluenoise\",\"gain\":10}", iw);
    CHECK_EQ_INT(pr_post(&L, body, &r), 0);                  // the five stay available
    snprintf(body, sizeof body, "{\"id\":%d,\"dither\":\"sparkle\"}", iw);
    CHECK_EQ_INT(pr_post(&L, body, &r), -1);
    // The model and the screen in one post: the model first.
    pr_set_model(&L, iw, PR_MODEL_IW2);
    snprintf(body, sizeof body, "{\"id\":%d,\"model\":\"StyleWriter II\",\"dither\":\"apple\"}", iw);
    CHECK_EQ_INT(pr_post(&L, body, &r), 0);
    CHECK(strcmp(pr_get(&L, iw)->dither, "apple") == 0);
    // Leaving StyleWriters drops it with "Something else", too.
    snprintf(body, sizeof body, "{\"id\":%d,\"model\":\"none\"}", iw);
    CHECK_EQ_INT(pr_post(&L, body, &r), 0);
    CHECK(strcmp(pr_get(&L, iw)->dither, "atkinson") == 0);
}

// Darkness: an ImageWriter's, on the port or on AppleTalk, kept in a bit of the stored record
// that no firmware before it read.
static void test_dark(void)
{
    fresh();
    char body[96];
    pr_post_t r;
    static char buf[4096];
    static uint8_t blob[4096];
    pr_live_t live[PR_MAX];
    memset(live, 0, sizeof live);
    int iw = seen_iw(PR_PORT_IW2);
    int at = pr_at_seen(&L, PR_WHERE_CABLE, P("Kitchen"), P("ImageWriter"), 0);
    int lw = pr_at_seen(&L, PR_WHERE_CABLE, P("Office"), P("LaserWriter"), 0);
    CHECK(!pr_dark(pr_get(&L, iw)) && !pr_dark(pr_get(&L, at)) && !pr_dark(NULL));
    CHECK(pr_json(&L, live, buf, sizeof buf) > 0);
    CHECK(strstr(buf, "\"dark\":false") != NULL && strstr(buf, "\"dark\":true") == NULL);

    // One printer's, not the others'; saved, and still there when the list is read back.
    snprintf(body, sizeof body, "{\"id\":%d,\"dark\":true}", at);
    CHECK_EQ_INT(pr_post(&L, body, &r), 0);
    CHECK_EQ_INT(r.changed, 1);
    CHECK_EQ_INT(r.model_id, -1);
    CHECK(pr_dark(pr_get(&L, at)) && !pr_dark(pr_get(&L, iw)));
    size_t n = pr_save(&L, blob, sizeof blob);
    CHECK(n > 0);
    fresh();
    CHECK_EQ_INT(pr_load(&L, blob, n), 0);
    CHECK(pr_dark(pr_get(&L, at)) && !pr_dark(pr_get(&L, iw)));
    live[pr_index(&L, at)].ribbon = 2;
    CHECK(pr_json(&L, live, buf, sizeof buf) > 0);
    CHECK(strstr(buf, "\"ribbon\":\"colour\",\"dark\":true") != NULL);

    // The ribbon an old board stored in the same byte stays as it was.
    pr_get(&L, iw)->ribbon = 2;
    snprintf(body, sizeof body, "{\"id\":%d,\"dark\":true}", iw);
    CHECK_EQ_INT(pr_post(&L, body, &r), 0);
    CHECK(pr_dark(pr_get(&L, iw)));
    snprintf(body, sizeof body, "{\"id\":%d,\"dark\":false}", iw);
    CHECK_EQ_INT(pr_post(&L, body, &r), 0);
    CHECK_EQ_INT(pr_get(&L, iw)->ribbon, 2);

    // No other printer has it, and a record that becomes a StyleWriter's doesn't keep it on.
    snprintf(body, sizeof body, "{\"id\":%d,\"dark\":true}", lw);
    CHECK_EQ_INT(pr_post(&L, body, &r), -1);
    CHECK(strstr(r.err, "darkness") != NULL);
    CHECK_EQ_INT(pr_dark(pr_get(&L, lw)), 0);
    snprintf(body, sizeof body, "{\"id\":%d,\"dark\":true}", iw);
    CHECK_EQ_INT(pr_post(&L, body, &r), 0);
    pr_set_model(&L, iw, PR_MODEL_SW2);
    CHECK_EQ_INT(pr_dark(pr_get(&L, iw)), 0);
}

static void test_sw_json(void)
{
    fresh();
    seen_sw(PR_MODEL_SWC2200);
    pr_live_t live[PR_MAX];
    memset(live, 0, sizeof live);
    static char buf[4096];
    pr_json(&L, live, buf, sizeof buf);
    CHECK(strstr(buf, "\"kind\":\"stylewriter\"") != NULL);
    CHECK(strstr(buf, "\"model\":\"Color StyleWriter 2200\"") != NULL);
    CHECK(strstr(buf, "\"name\":\"Color StyleWriter 2200\"") != NULL);
    CHECK(strstr(buf, "\"rp\":\"ipp/print\"") != NULL);
    CHECK(strstr(buf, "\"shared\":true") != NULL);
    CHECK(strstr(buf, "\"identified\":true") != NULL);
    CHECK(strstr(buf, "cartridge") == NULL);                 // not read yet: not said
    live[0].present = live[0].ready = 1;
    live[0].cart = 1;
    pr_json(&L, live, buf, sizeof buf);
    CHECK(strstr(buf, "\"cartridge\":\"black\"") != NULL);
    CHECK(strstr(buf, "\"state\":\"ready\"") != NULL);
    live[0].cart = 2;
    pr_json(&L, live, buf, sizeof buf);
    CHECK(strstr(buf, "\"cartridge\":\"colour\"") != NULL);
    CHECK(strstr(buf, "\"cartridge\":\"black\"") == NULL);

    // Only a StyleWriter has one: an ImageWriter's ribbon is not this, and a LaserWriter has none.
    fresh();
    seen_iw(PR_PORT_IW2);
    pr_at_seen(&L, PR_WHERE_CABLE, P("Office"), P("LaserWriter"), 0);
    memset(live, 0, sizeof live);
    live[0].cart = live[1].cart = 2;
    pr_json(&L, live, buf, sizeof buf);
    CHECK(strstr(buf, "cartridge") == NULL);
    // The record is the same size as before: the cartridge is not stored in it.
    CHECK_EQ_INT(sizeof(pr_rec_t), 284);
}

// The fault a Personal LaserWriter 300 holds, in the page's words (W-1102).
static void test_qd_fault(void)
{
    CHECK_EQ_INT(pr_fault_from_qd(QDS_READY), PR_FAULT_NONE);
    CHECK_EQ_INT(pr_fault_from_qd(QDS_PRINTING), PR_FAULT_NONE);
    CHECK_EQ_INT(pr_fault_from_qd(QDS_OFFLINE), PR_FAULT_NONE);
    CHECK_EQ_INT(pr_fault_from_qd(QDS_NO_PAPER), PR_FAULT_PAPER);
    CHECK_EQ_INT(pr_fault_from_qd(QDS_NO_CASSETTE), PR_FAULT_PAPER);
    CHECK_EQ_INT(pr_fault_from_qd(QDS_MANUAL), PR_FAULT_PAPER);
    CHECK_EQ_INT(pr_fault_from_qd(QDS_JAM), PR_FAULT_JAM);
    CHECK_EQ_INT(pr_fault_from_qd(QDS_COVER), PR_FAULT_COVER);
    CHECK_EQ_INT(pr_fault_from_qd(QDS_ENGINE), PR_FAULT_OTHER);
    for (int st = QDS_READY; st <= QDS_OFFLINE; st++)
        CHECK_EQ_INT(pr_fault_from_qd(st) != PR_FAULT_NONE, qd_state_fault((qd_state_t)st));
}

// The fault a StyleWriter holds, named for the page in its own words.
static void test_sw_fault(void)
{
    // Each state the session reports, as the page's word for it.
    CHECK_EQ_INT(pr_fault_from_sw(SWS_READY), PR_FAULT_NONE);
    CHECK_EQ_INT(pr_fault_from_sw(SWS_PRINTING), PR_FAULT_NONE);
    CHECK_EQ_INT(pr_fault_from_sw(SWS_OFFLINE), PR_FAULT_NONE);   // offline is not a fault
    CHECK_EQ_INT(pr_fault_from_sw(SWS_NO_PAPER), PR_FAULT_PAPER);
    CHECK_EQ_INT(pr_fault_from_sw(SWS_JAM), PR_FAULT_JAM);
    CHECK_EQ_INT(pr_fault_from_sw(SWS_CART_MISSING), PR_FAULT_CARTRIDGE);
    CHECK_EQ_INT(pr_fault_from_sw(SWS_CART_JAM), PR_FAULT_CART_JAM);
    CHECK_EQ_INT(pr_fault_from_sw(SWS_INK_OUT), PR_FAULT_INK);
    CHECK_EQ_INT(pr_fault_from_sw(SWS_DOOR), PR_FAULT_COVER);
    CHECK_EQ_INT(pr_fault_from_sw(SWS_WASTE), PR_FAULT_WASTE);
    CHECK_EQ_INT(pr_fault_from_sw(SWS_FAULT), PR_FAULT_OTHER);
    // Every fault state is a fault, and no other state is one (the board sets fault with attention).
    for (int st = SWS_READY; st <= SWS_FAULT; st++)
        CHECK_EQ_INT(pr_fault_from_sw(st) != PR_FAULT_NONE,
                     st != SWS_READY && st != SWS_PRINTING && st != SWS_OFFLINE);

    static const struct { int fault; const char *word; } K[] = {
        { PR_FAULT_PAPER, "paper" }, { PR_FAULT_JAM, "jam" }, { PR_FAULT_CARTRIDGE, "cartridge" },
        { PR_FAULT_CART_JAM, "cartridge-jam" }, { PR_FAULT_INK, "ink" }, { PR_FAULT_COVER, "cover" },
        { PR_FAULT_WASTE, "waste" }, { PR_FAULT_OTHER, "other" } };
    fresh();
    seen_sw(PR_MODEL_SWC2400);
    pr_live_t live[PR_MAX];
    memset(live, 0, sizeof live);
    static char buf[4096];
    live[0].present = 1;
    live[0].attention = 1;
    pr_json(&L, live, buf, sizeof buf);
    CHECK(strstr(buf, "\"fault\"") == NULL);                 // none held: not said
    for (size_t k = 0; k < sizeof K / sizeof K[0]; k++) {
        char want[40];
        snprintf(want, sizeof want, "\"fault\":\"%s\"", K[k].word);
        live[0].fault = (uint8_t)K[k].fault;
        pr_json(&L, live, buf, sizeof buf);
        CHECK(strstr(buf, want) != NULL);
        CHECK(strstr(buf, "\"state\":\"attention\"") != NULL);
        live[0].cart = 2;                                      // beside the cartridge, both valid
        pr_json(&L, live, buf, sizeof buf);
        CHECK(strstr(buf, want) != NULL);
        CHECK(strstr(buf, "\"cartridge\":\"colour\"") != NULL);
        live[0].cart = 0;
        // said once
        CHECK(strstr(strstr(buf, want) + 1, "\"fault\"") == NULL);
    }
    live[0].fault = 99;                                        // out of range: not said
    pr_json(&L, live, buf, sizeof buf);
    CHECK(strstr(buf, "\"fault\"") == NULL);

    // Only a StyleWriter record carries it: not an ImageWriter, not a LaserWriter.
    fresh();
    seen_iw(PR_PORT_IW2);
    pr_at_seen(&L, PR_WHERE_CABLE, P("Office"), P("LaserWriter"), 0);
    memset(live, 0, sizeof live);
    live[0].fault = live[1].fault = PR_FAULT_PAPER;
    pr_json(&L, live, buf, sizeof buf);
    CHECK(strstr(buf, "fault") == NULL);
    CHECK_EQ_INT(sizeof(pr_rec_t), 284);                       // and it is not stored
}

// W-1132: a StyleWriter busy with a cleaning of its print head is Cleaning on the page, where
// it would be Printing; a fault while it cleans is still Needs attention, and the box counts a
// cleaning as the printer at work.
static void test_sw_cleaning(void)
{
    fresh();
    seen_sw(PR_MODEL_SWC2500);
    pr_live_t live[PR_MAX];
    memset(live, 0, sizeof live);
    static char buf[4096];
    live[0].present = live[0].ready = 1;
    live[0].cleaning = 1;                                    // not busy: the flag alone says nothing
    pr_json(&L, live, buf, sizeof buf);
    CHECK(strstr(buf, "\"state\":\"ready\"") != NULL);
    live[0].printing = 1;
    pr_json(&L, live, buf, sizeof buf);
    CHECK(strstr(buf, "\"state\":\"cleaning\"") != NULL);
    CHECK(strstr(buf, "\"state\":\"printing\"") == NULL);
    CHECK_EQ_INT(pr_box_state(&L, live), PR_BOX_PRINTING);
    live[0].cleaning = 0;                                    // a job
    pr_json(&L, live, buf, sizeof buf);
    CHECK(strstr(buf, "\"state\":\"printing\"") != NULL);
    CHECK(strstr(buf, "\"state\":\"cleaning\"") == NULL);
    live[0].cleaning = 1;
    live[0].attention = 1;
    live[0].fault = PR_FAULT_INK;
    pr_json(&L, live, buf, sizeof buf);
    CHECK(strstr(buf, "\"state\":\"attention\"") != NULL);
    CHECK(strstr(buf, "\"state\":\"cleaning\"") == NULL);
}

static void test_sw_test_target(void)
{
    fresh();
    pr_live_t live[PR_MAX];
    memset(live, 0, sizeof live);
    lw_info_t info;
    lw_info_default(&info);
    int lw = pr_at_seen(&L, PR_WHERE_CABLE, P("Office"), P("LaserWriter"), 0);
    pr_at_queried(&L, lw, 1, &info);
    CHECK_EQ_INT(pr_test_target(&L, live), lw);              // the first shared printer
    seen_sw(PR_MODEL_SW1200);
    CHECK_EQ_INT(pr_test_target(&L, live), pr_port(&L)->id); // the port's StyleWriter, as its ImageWriter
    pr_set_shared(&L, pr_port(&L)->id, 0);
    CHECK_EQ_INT(pr_test_target(&L, live), pr_port(&L)->id); // shared or not
    // A removed one hands the page back.
    pr_remove(&L, pr_port(&L)->id);
    CHECK_EQ_INT(pr_test_target(&L, live), lw);
}

// Vintage Macs are offered nothing for a port StyleWriter until phase 2.
static void test_sw_offers(void)
{
    fresh();
    lw_info_t info;
    lw_info_default(&info);
    int id = seen_iw(PR_PORT_IW2);
    int lw = pr_at_seen(&L, PR_WHERE_CABLE, P("Office"), P("LaserWriter"), 0);
    pr_at_queried(&L, lw, 1, &info);
    int ids[8];
    CHECK_EQ_INT(pr_offers(&L, PR_WHERE_TUNNEL, ids, 8), 2);   // the ImageWriter and the LaserWriter
    pr_set_model(&L, id, PR_MODEL_SW2);
    int n = pr_offers(&L, PR_WHERE_TUNNEL, ids, 8);
    CHECK_EQ_INT(n, 1);
    CHECK_EQ_INT(ids[0], lw);
    CHECK_EQ_INT(pr_offers(&L, PR_WHERE_CABLE, ids, 8), 0);
}

// The box follows a shared StyleWriter as it follows an ImageWriter.
static void test_sw_box_state(void)
{
    fresh();
    seen_sw(PR_MODEL_SW2);
    pr_live_t live[PR_MAX];
    memset(live, 0, sizeof live);
    CHECK_EQ_INT(pr_box_state(&L, live), PR_BOX_OFFLINE);
    live[0].present = live[0].ready = 1;
    CHECK_EQ_INT(pr_box_state(&L, live), PR_BOX_READY);
    live[0].attention = 1;
    CHECK_EQ_INT(pr_box_state(&L, live), PR_BOX_ATTENTION);
}

// The stored form (W-1103): version 2 adds the StyleWriter kind and models and keeps
// the record's layout, so a version 1 list reads as it always did and a newer one is kept.
// W-1116: version 3 is a second port record (test_blob_v3); the layout is still the same.
static void test_sw_blob(void)
{
    enum { HDR = 6 };
    static uint8_t buf[4096], v1[4096], v2[4096], bad[4096];
    CHECK(PR_BLOB_VER >= 3);                                 // W-1102: 4 adds a kind, not a layout

    // A list with a StyleWriter in it round-trips as version 2, its notices with it.
    fresh();
    seen_sw(PR_MODEL_SWC2400);
    int lw = pr_at_seen(&L, PR_WHERE_CABLE, P("Office"), P("LaserWriter"), 0);
    lw_info_t info;
    lw_info_default(&info);
    pr_at_queried(&L, lw, 1, &info);
    int back = pr_at_seen(&L, PR_WHERE_TUNNEL, P("Back"), P("LaserWriter"), 0);
    for (int i = 0; i < 3; i++) pr_at_queried(&L, back, 0, NULL);   // a "no answer" notice
    CHECK_EQ_INT(L.n_notes, 1);
    size_t n = pr_save(&L, buf, sizeof buf);
    CHECK(n > 0);
    CHECK_EQ_INT(buf[2], 2);
    pr_list_t M;
    pr_init(&M, MAC, 1);
    CHECK_EQ_INT(pr_load(&M, buf, n), 0);
    CHECK_EQ_INT(M.n, L.n);
    CHECK(memcmp(M.r, L.r, sizeof L.r[0] * L.n) == 0);
    CHECK_EQ_INT(M.n_notes, L.n_notes);
    CHECK(memcmp(M.notes, L.notes, sizeof L.notes[0] * L.n_notes) == 0);
    CHECK_EQ_INT(pr_port(&M)->kind, PR_KIND_STYLEWRITER);
    CHECK_EQ_INT(pr_port(&M)->model, PR_MODEL_SWC2400);
    CHECK_EQ_INT(pr_blob_newer(buf, n), 0);                  // ours
    memcpy(v2, buf, n);
    size_t n2 = n;

    // A version 1 list (what every board has now) loads, nothing lost, and is saved again as 1.
    fresh();
    int a = seen_iw(PR_PORT_IWLQ);
    pr_rename(&L, a, "Desk");
    pr_at_queried(&L, pr_at_seen(&L, PR_WHERE_TUNNEL, P("Back"), P("LaserWriter"), 0), 1, &info);
    n = pr_save(&L, v1, sizeof v1);
    CHECK_EQ_INT(v1[2], 1);                                  // nothing here needs 2
    pr_init(&M, MAC, 1);
    CHECK_EQ_INT(pr_load(&M, v1, n), 0);
    CHECK_EQ_INT(M.n, L.n);
    CHECK(memcmp(M.r, L.r, sizeof L.r[0] * L.n) == 0);
    CHECK_EQ_INT(pr_blob_newer(v1, n), 0);
    size_t m = pr_save(&M, buf, sizeof buf);
    CHECK_EQ_INT(m, n);
    CHECK(memcmp(buf, v1, n) == 0);

    // Version 1 means the old kinds and models: nothing newer is believed.
    const size_t kind_at = HDR + offsetof(pr_rec_t, kind), model_at = HDR + offsetof(pr_rec_t, model);
    pr_init(&M, MAC, 1);
    memcpy(bad, v1, n);
    bad[kind_at] = PR_KIND_STYLEWRITER;
    bad[model_at] = PR_MODEL_SW2;
    CHECK_EQ_INT(pr_load(&M, bad, n), -1);                   // stamped 1: no such kind
    bad[2] = 2;
    CHECK_EQ_INT(pr_load(&M, bad, n), 0);                    // stamped 2: a StyleWriter
    memcpy(bad, v1, n);
    bad[model_at] = PR_MODEL_SW2;                            // an ImageWriter that is a StyleWriter II
    bad[2] = 1;
    CHECK_EQ_INT(pr_load(&M, bad, n), -1);
    bad[2] = 2;
    CHECK_EQ_INT(pr_load(&M, bad, n), -1);                   // and not in 2 either
    memcpy(bad, v1, n);
    bad[kind_at] = PR_KIND_STYLEWRITER;                      // a StyleWriter that is an ImageWriter LQ
    bad[2] = 2;
    CHECK_EQ_INT(pr_load(&M, bad, n), -1);
    memcpy(bad, v1, n);
    bad[kind_at] = PR_KIND_STYLEWRITER + 1;                  // a kind nobody has
    bad[2] = 2;
    CHECK_EQ_INT(pr_load(&M, bad, n), -1);
    memcpy(bad, v1, n);
    bad[kind_at] = PR_KIND_STYLEWRITER;
    bad[model_at] = PR_MODEL_SWC2500 + 1;                    // a model nobody has
    bad[2] = 2;
    CHECK_EQ_INT(pr_load(&M, bad, n), -1);

    // A version after ours is a newer firmware's: not read here, and kept.
    memcpy(bad, buf, n);
    bad[2] = PR_BLOB_VER + 1;
    pr_init(&M, MAC, 1);
    pr_list_t keep = M;
    CHECK_EQ_INT(pr_load(&M, bad, n), -1);
    CHECK_EQ_INT(pr_blob_newer(bad, n), 1);
    CHECK_EQ_INT(pr_blob_newer(bad, 3), 1);
    CHECK(memcmp(&M, &keep, sizeof M) == 0);
    // The version before any, and a damaged one, are neither.
    bad[2] = 0;
    CHECK_EQ_INT(pr_load(&M, bad, n), -1);
    CHECK_EQ_INT(pr_blob_newer(bad, n), 0);
    // An old firmware (PR_BLOB_VER 1) sees our version 2 as newer: that is `stamp > its version`.
    CHECK_EQ_INT(v2[2], 2);
    CHECK(v2[2] > 1);
    (void)n2;

    // A note whose model nobody has is refused with the rest (no notice made now names a
    // model, 3.15; one stored by an older build still has the byte).
    fresh();
    int iw = seen_iw(PR_PORT_IW2);
    L.notes[0] = (pr_note_t){ PR_NOTE_TOO_MANY, (uint8_t)iw, PR_MODEL_SW2 };
    L.n_notes = 1;
    n = pr_save(&L, buf, sizeof buf);
    CHECK_EQ_INT(buf[2], 2);
    memcpy(bad, buf, n);
    bad[n - 1] = PR_MODEL_SWC2500 + 1;                       // the note's model, its last byte
    CHECK_EQ_INT(pr_load(&M, bad, n), -1);
    bad[2] = 1;
    bad[n - 1] = PR_MODEL_SW2;                               // a StyleWriter in a version 1 note
    CHECK_EQ_INT(pr_load(&M, bad, n), -1);
}

// What a version 1 reader (a firmware before W-1103, as an OTA rollback brings back) accepts,
// by the limits it had: its version, the old kinds and models, notes that name an ImageWriter.
static int old_reader_accepts(const uint8_t *b, size_t n)
{
    enum { HDR = 6 };
    if (n < HDR || b[0] != 'P' || b[1] != 'R' || b[2] != 1) return 0;
    uint8_t cnt = b[3], notes = b[5];
    if (cnt > 8 || notes > PR_NOTES_MAX) return 0;
    if (n != HDR + (size_t)cnt * sizeof(pr_rec_t) + (size_t)notes * sizeof(pr_note_t)) return 0;
    for (int i = 0; i < cnt; i++) {
        pr_rec_t r;
        memcpy(&r, b + HDR + (size_t)i * sizeof r, sizeof r);
        if (r.kind > PR_KIND_AT_IMAGEWRITER || r.model > PR_MODEL_IW1) return 0;
    }
    for (int i = 0; i < notes; i++) {
        pr_note_t nt;
        memcpy(&nt, b + HDR + (size_t)cnt * sizeof(pr_rec_t) + (size_t)i * sizeof nt, sizeof nt);
        if (nt.kind > PR_NOTE_TOO_MANY || nt.model > PR_MODEL_IW1) return 0;
    }
    return 1;
}

// The list is stored as version 1 while nothing in it needs 2, so a rollback to a firmware
// from before StyleWriters (the W-1059 trial) reads it and a person's printers keep their
// identity on their phones. A StyleWriter in a record, or a notice that names one, makes it 2.
static void test_sw_blob_stamp(void)
{
    static uint8_t buf[4096], again[4096];
    lw_info_t info;
    lw_info_default(&info);

    // Nothing at all, an ImageWriter, a LaserWriter, both: version 1, read by the old limits,
    // and read back here identical.
    fresh();
    size_t n = pr_save(&L, buf, sizeof buf);
    CHECK_EQ_INT(buf[2], 1);
    CHECK(old_reader_accepts(buf, n));
    int iw = seen_iw(PR_PORT_IWLQ);
    pr_rename(&L, iw, "Desk");
    pr_dismiss(&L, 0);                                       // no notice: nothing
    int lw = pr_at_seen(&L, PR_WHERE_CABLE, P("Office"), P("LaserWriter"), 0);
    pr_at_queried(&L, lw, 1, &info);
    int ak = pr_at_seen(&L, PR_WHERE_TUNNEL, P("Kitchen"), P("ImageWriter"), 0);
    (void)ak;
    pr_port_seen(&L, 0, PR_PORT_IW2);                           // another ImageWriter once: nothing
    CHECK_EQ_INT(L.n_notes, 0);
    CHECK_EQ_INT(L.n, 3);
    n = pr_save(&L, buf, sizeof buf);
    CHECK_EQ_INT(buf[2], 1);
    CHECK(old_reader_accepts(buf, n));
    pr_list_t M;
    pr_init(&M, MAC, 1);
    CHECK_EQ_INT(pr_load(&M, buf, n), 0);
    CHECK_EQ_INT(M.n, L.n);
    CHECK(memcmp(M.r, L.r, sizeof L.r[0] * L.n) == 0);
    CHECK_EQ_INT(M.n_notes, L.n_notes);
    CHECK(memcmp(M.notes, L.notes, sizeof L.notes[0] * L.n_notes) == 0);
    CHECK_EQ_INT(M.next_id, L.next_id);
    CHECK_EQ_INT(pr_save(&M, again, sizeof again), n);       // and saved again the same, byte for byte
    CHECK(memcmp(buf, again, n) == 0);

    // A StyleWriter record makes it 2: the old limits refuse it (the old firmware would keep it).
    CHECK_EQ_INT(pr_set_model(&L, iw, PR_MODEL_SW2), 0);
    n = pr_save(&L, buf, sizeof buf);
    CHECK_EQ_INT(buf[2], 2);
    CHECK(!old_reader_accepts(buf, n));
    pr_init(&M, MAC, 1);
    CHECK_EQ_INT(pr_load(&M, buf, n), 0);
    CHECK(memcmp(M.r, L.r, sizeof L.r[0] * L.n) == 0);
    // Taking it away makes it 1 again, by removing the record or by the person's model.
    pr_list_t keep = L;
    CHECK_EQ_INT(pr_remove(&L, iw), 0);
    n = pr_save(&L, buf, sizeof buf);
    CHECK_EQ_INT(buf[2], 1);
    CHECK(old_reader_accepts(buf, n));
    L = keep;
    CHECK_EQ_INT(pr_set_model(&L, iw, PR_MODEL_IW2), 0);
    n = pr_save(&L, buf, sizeof buf);
    CHECK_EQ_INT(buf[2], 1);
    CHECK(old_reader_accepts(buf, n));

    // The same through the front door: a StyleWriter that answers, then the person deletes it.
    fresh();
    seen_sw(PR_MODEL_SWC2200);
    n = pr_save(&L, buf, sizeof buf);
    CHECK_EQ_INT(buf[2], 2);
    CHECK_EQ_INT(pr_remove(&L, pr_port(&L)->id), 0);
    n = pr_save(&L, buf, sizeof buf);
    CHECK_EQ_INT(buf[2], 1);
    CHECK(old_reader_accepts(buf, n));

    // A notice that names a StyleWriter is enough on its own (the old firmware would take its
    // model for an ImageWriter's); none made now carries a model (W-1116), but one from an
    // older build may. Dismissed, 1 again.
    fresh();
    iw = seen_iw(PR_PORT_IW2);
    L.notes[0] = (pr_note_t){ PR_NOTE_TOO_MANY, (uint8_t)iw, PR_MODEL_SW1200 };
    L.n_notes = 1;
    n = pr_save(&L, buf, sizeof buf);
    CHECK_EQ_INT(buf[2], 2);
    CHECK(!old_reader_accepts(buf, n));
    pr_dismiss(&L, 0);
    CHECK_EQ_INT(L.n_notes, 0);
    n = pr_save(&L, buf, sizeof buf);
    CHECK_EQ_INT(buf[2], 1);
    CHECK(old_reader_accepts(buf, n));

    // Everything in version 1's range still loads whichever way it is stamped by hand.
    fresh();
    seen_iw(PR_PORT_IW2);
    n = pr_save(&L, buf, sizeof buf);
    buf[2] = 2;
    pr_init(&M, MAC, 1);
    CHECK_EQ_INT(pr_load(&M, buf, n), 0);
    buf[2] = 3;
    CHECK_EQ_INT(pr_load(&M, buf, n), 0);
}

// W-1116 (review focus 3): a board's one-printer list from before is stored as it was. A
// version 1 list (an ImageWriter) and a version 2 one (a StyleWriter) each load, keep their
// uuid and name, and save again byte for byte at their own version.
static void test_one_port_unchanged(void)
{
    enum { HDR = 6 };
    static uint8_t v1[4096], v2[4096], again[4096];
    lw_info_t info;
    lw_info_default(&info);
    fresh();
    int iw = seen_iw(PR_PORT_IW2);
    pr_rename(&L, iw, "Desk");
    int lw = pr_at_seen(&L, PR_WHERE_CABLE, P("Office"), P("LaserWriter"), 0);
    pr_at_queried(&L, lw, 1, &info);
    size_t n1 = pr_save(&L, v1, sizeof v1);
    CHECK_EQ_INT(v1[2], 1);
    CHECK(old_reader_accepts(v1, n1));
    pr_list_t M;
    pr_init(&M, MAC, 1);
    CHECK_EQ_INT(pr_load(&M, v1, n1), 0);
    CHECK_EQ_INT(pr_port_count(&M), 1);
    CHECK(strcmp(pr_get(&M, iw)->uuid, pr_get(&L, iw)->uuid) == 0);
    CHECK(strcmp(pr_get(&M, iw)->name, "Desk") == 0);
    CHECK_EQ_INT(pr_save(&M, again, sizeof again), n1);
    CHECK(memcmp(again, v1, n1) == 0);

    // The StyleWriter branch's version 2, with the uuid form it made (the family tag alone).
    fresh();
    int sw = seen_sw(PR_MODEL_SW2);
    pr_rename(&L, sw, "Den");
    size_t n2 = pr_save(&L, v2, sizeof v2);
    CHECK_EQ_INT(v2[2], 2);
    memcpy(v2 + HDR + offsetof(pr_rec_t, uuid) + 28, "0002", 4);
    pr_init(&M, MAC, 1);
    CHECK_EQ_INT(pr_load(&M, v2, n2), 0);
    CHECK_EQ_INT(pr_port_count(&M), 1);
    CHECK(strncmp(pr_get(&M, sw)->uuid + 28, "0002", 4) == 0);
    CHECK(strcmp(pr_get(&M, sw)->name, "Den") == 0);
    CHECK_EQ_INT(pr_get(&M, sw)->model, PR_MODEL_SW2);
    CHECK_EQ_INT(pr_save(&M, again, sizeof again), n2);
    CHECK(memcmp(again, v2, n2) == 0);
    // Its printer answering, a job printing, a look: still as it was.
    CHECK_EQ_INT(pr_port_seen_sw(&M, 0, PR_MODEL_SW2), sw);
    pr_port_answered(&M, 0, PR_HEARD_STYLEWRITER);
    CHECK_EQ_INT(pr_port_seen(&M, 0, PR_PORT_NOTHING), sw);
    CHECK_EQ_INT(pr_save(&M, again, sizeof again), n2);
    CHECK(memcmp(again, v2, n2) == 0);
}

// W-1116 (review focus 5): two port records are version 3. A firmware before W-1116 refuses
// it (a PR_BLOB_VER 1 reader by its limits, a PR_BLOB_VER 2 reader by the stamp alone) and
// keeps it unwritten (pr_blob_newer) for the next update; here it reads back whole.
static void test_blob_v3(void)
{
    static uint8_t buf[4096], again[4096], bad[4096];
    CHECK(PR_BLOB_VER >= 3);                                 // W-1102: 4 adds a kind, not a layout
    fresh();
    int iw = seen_iw(PR_PORT_IW2);
    size_t n = pr_save(&L, buf, sizeof buf);
    CHECK_EQ_INT(buf[2], 1);
    int lq = seen_iw(PR_PORT_IWLQ);
    n = pr_save(&L, buf, sizeof buf);
    CHECK_EQ_INT(buf[2], 3);                                 // two ImageWriters: 3, never 2
    CHECK(!old_reader_accepts(buf, n));
    CHECK(buf[2] > 2);                                       // a PR_BLOB_VER 2 reader: newer
    CHECK_EQ_INT(pr_blob_newer(buf, n), 0);                  // ours
    pr_list_t M;
    pr_init(&M, MAC, 1);
    CHECK_EQ_INT(pr_load(&M, buf, n), 0);
    CHECK_EQ_INT(M.n, 2);
    CHECK_EQ_INT(pr_port_count(&M), 2);
    CHECK(memcmp(M.r, L.r, sizeof L.r[0] * L.n) == 0);
    CHECK_EQ_INT(M.next_id, L.next_id);
    CHECK_EQ_INT(pr_save(&M, again, sizeof again), n);
    CHECK(memcmp(again, buf, n) == 0);
    CHECK(pr_port(&M) == pr_get(&M, iw));                    // the oldest first, as stored
    // Back to one port record: 1 again; a StyleWriter beside an ImageWriter: 3; alone: 2.
    CHECK_EQ_INT(pr_remove(&L, lq), 0);
    n = pr_save(&L, buf, sizeof buf);
    CHECK_EQ_INT(buf[2], 1);
    seen_sw(PR_MODEL_SW2);
    n = pr_save(&L, buf, sizeof buf);
    CHECK_EQ_INT(buf[2], 3);
    CHECK_EQ_INT(pr_remove(&L, iw), 0);
    n = pr_save(&L, buf, sizeof buf);
    CHECK_EQ_INT(buf[2], 2);
    // An Unknown printer or a Something else beside a record is a second port record too.
    int sw = pr_port(&L)->id;
    int x = pr_add_port(&L, PR_MODEL_IW1);
    CHECK_EQ_INT(pr_set_model(&L, x, PR_MODEL_NONE), 0);
    n = pr_save(&L, buf, sizeof buf);
    CHECK_EQ_INT(buf[2], 3);
    CHECK_EQ_INT(pr_remove(&L, sw), 0);
    n = pr_save(&L, buf, sizeof buf);
    CHECK_EQ_INT(buf[2], 1);
    // AppleTalk printers never count.
    lw_info_t info;
    lw_info_default(&info);
    pr_at_queried(&L, pr_at_seen(&L, PR_WHERE_CABLE, P("Office"), P("LaserWriter"), 0), 1, &info);
    pr_at_queried(&L, pr_at_seen(&L, PR_WHERE_TUNNEL, P("Back"), P("LaserWriter"), 0), 1, &info);
    n = pr_save(&L, buf, sizeof buf);
    CHECK_EQ_INT(buf[2], 1);
    // A version 3 stamp is read by version 2's limits: a kind or model nobody has is refused.
    fresh();
    seen_iw(PR_PORT_IW2);
    seen_iw(PR_PORT_IWLQ);
    n = pr_save(&L, buf, sizeof buf);
    memcpy(bad, buf, n);
    bad[6 + offsetof(pr_rec_t, kind)] = PR_KIND_STYLEWRITER + 1;
    CHECK_EQ_INT(pr_load(&M, bad, n), -1);
    memcpy(bad, buf, n);
    bad[6 + offsetof(pr_rec_t, model)] = PR_MODEL_SWC2500 + 1;
    CHECK_EQ_INT(pr_load(&M, bad, n), -1);
}

// A "changed" notice stored by a firmware before W-1116 is dropped on load, as a "found" one
// is, and nothing of who answered on the port is rebuilt from it. The page shows none, and
// a note is only ever dismissed.
static void test_load_drops_changed(void)
{
    static uint8_t buf[4096];
    static char js[4096];
    fresh();
    int iw = seen_iw(PR_PORT_IW2);
    L.notes[0] = (pr_note_t){ PR_NOTE_CHANGED, (uint8_t)iw, PR_MODEL_SW2 };
    L.notes[1] = (pr_note_t){ PR_NOTE_TOO_MANY, (uint8_t)iw, 0 };
    L.notes[2] = (pr_note_t){ PR_NOTE_CHANGED, (uint8_t)iw, PR_MODEL_IWLQ };
    L.n_notes = 3;
    size_t n = pr_save(&L, buf, sizeof buf);
    CHECK_EQ_INT(buf[2], 2);                                 // as the StyleWriter branch stored it
    pr_list_t M;
    pr_init(&M, MAC, 1);
    CHECK_EQ_INT(pr_port_seen_sw(&M, 0, PR_MODEL_SW2), PR_SEEN_AGAIN);   // something pending, to go too
    CHECK_EQ_INT(pr_load(&M, buf, n), 0);
    CHECK_EQ_INT(M.n_notes, 1);
    CHECK_EQ_INT(M.notes[0].kind, PR_NOTE_TOO_MANY);
    CHECK_EQ_INT(pr_port_heard(&M, 0), PR_HEARD_NONE);
    CHECK_EQ_INT(M.ports[0].heard_model, 0);
    CHECK(pr_port_current(&M, 0) == pr_port(&M));
    CHECK_EQ_INT(pr_port_other_family(&M, 0, PR_HEARD_IMAGEWRITER), 0);
    CHECK_EQ_INT(pr_port_other_family(&M, 0, PR_HEARD_STYLEWRITER), 0);
    CHECK_EQ_INT(pr_port_seen_sw(&M, 0, PR_MODEL_SW2), PR_SEEN_AGAIN);
    CHECK_EQ_INT(M.n, 1);
    pr_live_t live[PR_MAX];
    memset(live, 0, sizeof live);
    pr_json(&M, live, js, sizeof js);
    CHECK(strstr(js, "\"changed\"") == NULL);
    CHECK(strstr(js, "{\"kind\":\"too_many\"") != NULL);
    pr_post_t o;
    CHECK_EQ_INT(pr_post(&M, "{\"note\":0,\"dismiss\":true}", &o), 0);
    CHECK_EQ_INT(M.n_notes, 0);
    CHECK_EQ_INT(o.changed, 1);
    CHECK_EQ_INT(pr_post(&M, "{\"note\":0,\"dismiss\":true}", &o), -1);
    CHECK(strcmp(o.err, "No such notice.") == 0);
    // A version 1 list with such a note (before StyleWriters, an ImageWriter LQ's) the same.
    fresh();
    iw = seen_iw(PR_PORT_IW2);
    L.notes[0] = (pr_note_t){ PR_NOTE_CHANGED, (uint8_t)iw, PR_MODEL_IWLQ };
    L.n_notes = 1;
    n = pr_save(&L, buf, sizeof buf);
    CHECK_EQ_INT(buf[2], 1);
    pr_init(&M, MAC, 1);
    CHECK_EQ_INT(pr_load(&M, buf, n), 0);
    CHECK_EQ_INT(M.n_notes, 0);
}

// W-1116 (review focus 2): what an ImageWriter job on record `id` does after its own ESC ?
// (and the plain question): go when its own model answered, wait while nothing answers,
// and stop when another printer is there. The original ImageWriter's answer is its line up
// and nothing said.
static void test_job_gate(void)
{
    fresh();
    int iw = seen_iw(PR_PORT_IW2);
    int lq = seen_iw(PR_PORT_IWLQ);
    int iw1 = pr_add_port(&L, PR_MODEL_IW1);
    int sw = pr_add_port(&L, PR_MODEL_SW2);
    CHECK_EQ_INT(pr_job_gate(&L, iw, PR_HEARD_IMAGEWRITER, PR_MODEL_IW2, 1), PR_GATE_GO);
    CHECK_EQ_INT(pr_job_gate(&L, iw, PR_HEARD_IMAGEWRITER, PR_MODEL_IWLQ, 1), PR_GATE_OTHER);
    CHECK_EQ_INT(pr_job_gate(&L, lq, PR_HEARD_IMAGEWRITER, PR_MODEL_IW2, 1), PR_GATE_OTHER);
    CHECK_EQ_INT(pr_job_gate(&L, lq, PR_HEARD_IMAGEWRITER, PR_MODEL_IWLQ, 1), PR_GATE_GO);
    CHECK_EQ_INT(pr_job_gate(&L, iw, PR_HEARD_STYLEWRITER, PR_MODEL_SW2, 1), PR_GATE_OTHER);
    CHECK_EQ_INT(pr_job_gate(&L, iw, PR_HEARD_STYLEWRITER, PR_MODEL_SW2, 0), PR_GATE_OTHER);
    CHECK_EQ_INT(pr_job_gate(&L, iw, PR_HEARD_STYLEWRITER, PR_MODEL_NONE, 1), PR_GATE_OTHER);
    CHECK_EQ_INT(pr_job_gate(&L, iw, PR_HEARD_NONE, PR_MODEL_NONE, 0), PR_GATE_WAIT);
    CHECK_EQ_INT(pr_job_gate(&L, iw, PR_HEARD_NONE, PR_MODEL_NONE, 1), PR_GATE_WAIT);   // up, nothing said: not a II
    CHECK_EQ_INT(pr_job_gate(&L, lq, PR_HEARD_NONE, PR_MODEL_NONE, 1), PR_GATE_WAIT);
    // The original ImageWriter has no self-ID: the line up and nothing said is its answer.
    CHECK_EQ_INT(pr_job_gate(&L, iw1, PR_HEARD_NONE, PR_MODEL_NONE, 1), PR_GATE_GO);
    CHECK_EQ_INT(pr_job_gate(&L, iw1, PR_HEARD_NONE, PR_MODEL_NONE, 0), PR_GATE_WAIT);
    CHECK_EQ_INT(pr_job_gate(&L, iw1, PR_HEARD_IMAGEWRITER, PR_MODEL_IW1, 1), PR_GATE_GO);
    CHECK_EQ_INT(pr_job_gate(&L, iw1, PR_HEARD_IMAGEWRITER, PR_MODEL_IW2, 1), PR_GATE_OTHER);
    CHECK_EQ_INT(pr_job_gate(&L, iw1, PR_HEARD_STYLEWRITER, PR_MODEL_SW2, 1), PR_GATE_OTHER);
    // Not an ImageWriter job: a StyleWriter's record, no such record, an AppleTalk printer's.
    CHECK_EQ_INT(pr_job_gate(&L, sw, PR_HEARD_STYLEWRITER, PR_MODEL_SW2, 1), PR_GATE_OTHER);
    CHECK_EQ_INT(pr_job_gate(&L, 99, PR_HEARD_IMAGEWRITER, PR_MODEL_IW2, 1), PR_GATE_OTHER);
    int lw = pr_at_seen(&L, PR_WHERE_CABLE, P("Office"), P("LaserWriter"), 0);
    CHECK_EQ_INT(pr_job_gate(&L, lw, PR_HEARD_IMAGEWRITER, PR_MODEL_IW2, 1), PR_GATE_OTHER);
    // The answer the job just got decides, not the list's last.
    seen_sw(PR_MODEL_SW2);
    CHECK_EQ_INT(pr_port_heard(&L, 0), PR_HEARD_STYLEWRITER);
    CHECK_EQ_INT(pr_job_gate(&L, iw, PR_HEARD_IMAGEWRITER, PR_MODEL_IW2, 1), PR_GATE_GO);
    CHECK_EQ_INT(pr_job_gate(&L, iw, PR_HEARD_NONE, PR_MODEL_NONE, 0), PR_GATE_WAIT);
    // Task 6 review I1: a StyleWriter that answered before the job and was unplugged is the
    // list's last answer and the printer on the port, yet an ImageWriter job on a quiet port
    // waits for its own printer -- it is neither "another printer" nor passed -- until its own
    // questions answer. The board feeds the gate only what the job's ESC ? and plain
    // questions got (job-local, reset as the job's wait begins), never the list's heard.
    CHECK(pr_port_current(&L, 0) == pr_get(&L, sw));
    CHECK_EQ_INT(pr_job_gate(&L, iw, PR_HEARD_NONE, PR_MODEL_NONE, 0), PR_GATE_WAIT);  // line down
    CHECK_EQ_INT(pr_job_gate(&L, iw, PR_HEARD_NONE, PR_MODEL_NONE, 1), PR_GATE_WAIT);  // up, not named yet
    CHECK_EQ_INT(pr_job_gate(&L, iw, PR_HEARD_IMAGEWRITER, PR_MODEL_IW2, 1), PR_GATE_GO);   // its own answer
    CHECK_EQ_INT(pr_job_gate(&L, iw, PR_HEARD_STYLEWRITER, PR_MODEL_SW2, 0), PR_GATE_OTHER); // the job's own plain question answered
    // An original ImageWriter's answer is its line up with the job's own plain question
    // unanswered (nothing heard), whatever the list last heard (M2).
    CHECK_EQ_INT(pr_job_gate(&L, iw1, PR_HEARD_NONE, PR_MODEL_NONE, 1), PR_GATE_GO);
    CHECK_EQ_INT(pr_job_gate(&L, iw1, PR_HEARD_NONE, PR_MODEL_NONE, 0), PR_GATE_WAIT);
    CHECK_EQ_INT(pr_job_gate(&L, iw1, PR_HEARD_STYLEWRITER, PR_MODEL_SW2, 1), PR_GATE_OTHER);
    // An LQ answered earlier (the list's last); a II job whose own ESC ? was lost waits, and
    // is not ended as "another printer" on the list's say-so.
    seen_iw(PR_PORT_IWLQ);
    CHECK_EQ_INT(pr_port_heard(&L, 0), PR_HEARD_IMAGEWRITER);
    CHECK(pr_port_current(&L, 0) == pr_get(&L, lq));
    CHECK_EQ_INT(pr_job_gate(&L, iw, PR_HEARD_NONE, PR_MODEL_NONE, 1), PR_GATE_WAIT);
    CHECK_EQ_INT(pr_job_gate(&L, iw, PR_HEARD_IMAGEWRITER, PR_MODEL_IWLQ, 1), PR_GATE_OTHER); // its own ESC ? named the LQ
    CHECK_EQ_INT(pr_job_gate(&L, iw, PR_HEARD_IMAGEWRITER, PR_MODEL_IW2, 1), PR_GATE_GO);
}

// W-1116: a port record is absent while another port record's printer is the one on the port
// (that one answered last and is present): a job to it is busy, never held. Nothing present,
// the one on the port itself, or an AppleTalk printer: not absent.
static void test_port_absent(void)
{
    fresh();
    lw_info_t info;
    lw_info_default(&info);
    int iw = seen_iw(PR_PORT_IW2);
    int lq = seen_iw(PR_PORT_IWLQ);
    int lw = pr_at_seen(&L, PR_WHERE_CABLE, P("Office"), P("LaserWriter"), 0);
    pr_at_queried(&L, lw, 1, &info);
    pr_live_t live[PR_MAX];
    memset(live, 0, sizeof live);
    CHECK(pr_port_current(&L, 0) == pr_get(&L, lq));
    CHECK_EQ_INT(pr_port_absent(&L, live, iw), 0);          // nothing present
    CHECK_EQ_INT(pr_port_absent(&L, live, lq), 0);
    live[pr_index(&L, lq)].present = 1;
    CHECK_EQ_INT(pr_port_absent(&L, live, iw), 1);
    CHECK_EQ_INT(pr_port_absent(&L, live, lq), 0);          // the one on the port
    CHECK_EQ_INT(pr_port_absent(&L, live, lw), 0);          // not a port record
    CHECK_EQ_INT(pr_port_absent(&L, live, 99), 0);
    live[pr_index(&L, lw)].present = 1;                     // a LaserWriter's presence is its own
    CHECK_EQ_INT(pr_port_absent(&L, live, iw), 1);
    // The other way round once the ImageWriter II answers.
    memset(live, 0, sizeof live);
    pr_port_seen(&L, 0, PR_PORT_IW2);
    live[pr_index(&L, iw)].present = 1;
    CHECK_EQ_INT(pr_port_absent(&L, live, lq), 1);
    CHECK_EQ_INT(pr_port_absent(&L, live, iw), 0);
    // Nothing answered yet: the oldest is the one on the port while it is present.
    fresh();
    iw = pr_add_port(&L, PR_MODEL_IW2);
    lq = pr_add_port(&L, PR_MODEL_IWLQ);
    memset(live, 0, sizeof live);
    CHECK_EQ_INT(pr_port_absent(&L, live, lq), 0);
    live[pr_index(&L, iw)].present = 1;
    CHECK_EQ_INT(pr_port_absent(&L, live, lq), 1);
    CHECK_EQ_INT(pr_port_absent(&L, live, iw), 0);
}

// W-1116: the test page goes to the printer on the port while it is there, else to the first
// shared printer that is ready, else to the port's record (the button then runs the cable
// test, as today), else to the first shared printer.
static void test_test_target_current(void)
{
    fresh();
    lw_info_t info;
    lw_info_default(&info);
    int iw = seen_iw(PR_PORT_IW2);
    int lq = seen_iw(PR_PORT_IWLQ);
    int lw = pr_at_seen(&L, PR_WHERE_CABLE, P("Office"), P("LaserWriter"), 0);
    pr_at_queried(&L, lw, 1, &info);
    pr_live_t live[PR_MAX];
    memset(live, 0, sizeof live);
    CHECK_EQ_INT(pr_test_target(&L, live), lq);             // nothing there: the port's record
    live[pr_index(&L, lq)].present = live[pr_index(&L, lq)].ready = 1;
    CHECK_EQ_INT(pr_test_target(&L, live), lq);
    live[pr_index(&L, lq)].ready = 0;                       // present is enough: its own page says
    CHECK_EQ_INT(pr_test_target(&L, live), lq);
    live[pr_index(&L, lq)].present = 0;
    live[pr_index(&L, lw)].present = live[pr_index(&L, lw)].ready = 1;
    CHECK_EQ_INT(pr_test_target(&L, live), lw);             // the port's printer away: a ready one
    live[pr_index(&L, lw)].printing = 1;                    // busy is not ready
    CHECK_EQ_INT(pr_test_target(&L, live), lq);
    live[pr_index(&L, lw)].printing = 0;
    pr_set_shared(&L, lw, 0);                               // not shared: not a target
    CHECK_EQ_INT(pr_test_target(&L, live), lq);
    pr_port_seen(&L, 0, PR_PORT_IW2);                          // the II answers: it is the port's
    live[pr_index(&L, iw)].present = 1;
    CHECK_EQ_INT(pr_test_target(&L, live), iw);
    // A port record that is no printer (Something else) is not the page's; the first shared is.
    fresh();
    int u = pr_port_seen(&L, 0, PR_PORT_SILENT);
    pr_set_model(&L, u, PR_MODEL_NONE);
    lw = pr_at_seen(&L, PR_WHERE_CABLE, P("Office"), P("LaserWriter"), 0);
    pr_at_queried(&L, lw, 1, &info);
    memset(live, 0, sizeof live);
    CHECK_EQ_INT(pr_test_target(&L, live), lw);
    live[pr_index(&L, u)].present = 1;
    CHECK_EQ_INT(pr_test_target(&L, live), lw);
}

// W-1116: the page's JSON says which port record is the one on the port (0 for none), whether
// a Something else record listed, the names vintage Macs see in the Chooser, each port
// record's own AirPrint path (the oldest keeps ipp/print, the others ipp/p<id>), and the most shared.
static void test_json_ports(void)
{
    fresh();
    lw_info_t info;
    lw_info_default(&info);
    int iw = seen_iw(PR_PORT_IW2);
    int lq = seen_iw(PR_PORT_IWLQ);
    int lw = pr_at_seen(&L, PR_WHERE_CABLE, P("Office"), P("LaserWriter"), 0);
    pr_at_queried(&L, lw, 1, &info);
    pr_live_t live[PR_MAX];
    memset(live, 0, sizeof live);
    static char buf[4096];
    char want[64];
    CHECK(pr_json(&L, live, buf, sizeof buf) > 0);
    CHECK(strstr(buf, "\"port_on\":0,") != NULL);          // the LQ answered, but is not there
    CHECK(strstr(buf, "\"said_other\":false") != NULL);
    CHECK(strstr(buf, "\"chooser\":[\"ImageWriter II\",\"Office\"]") != NULL);
    CHECK(strstr(buf, "\"max_shared\":32") != NULL);
    CHECK(strstr(buf, "swapped") == NULL);
    snprintf(want, sizeof want, "\"id\":%d,\"name\":\"ImageWriter II\"", iw);
    const char *at = strstr(buf, want);
    CHECK(at != NULL && strstr(at, "\"rp\":\"ipp/print\"") != NULL);
    snprintf(want, sizeof want, "\"rp\":\"ipp/p%d\"", lq);
    CHECK(strstr(buf, want) != NULL);
    snprintf(want, sizeof want, "\"rp\":\"ipp/p%d\"", lw);
    CHECK(strstr(buf, want) != NULL);
    live[pr_index(&L, lq)].present = 1;
    CHECK(pr_json(&L, live, buf, sizeof buf) > 0);
    snprintf(want, sizeof want, "\"port_on\":%d,", lq);
    CHECK(strstr(buf, want) != NULL);
    // The Chooser's names are the ones Macs see: the port ImageWriter's as named on the page,
    // an AppleTalk printer's own NBP name whatever the page calls it.
    pr_rename(&L, iw, "Desk");
    pr_rename(&L, lw, "Kitchen");
    CHECK(pr_json(&L, live, buf, sizeof buf) > 0);
    CHECK(strstr(buf, "\"chooser\":[\"Desk\",\"Office\"]") != NULL);
    // A second port record shared is at its own path; not shared, at none.
    int sw = pr_add_port(&L, PR_MODEL_SW2);
    CHECK(pr_json(&L, live, buf, sizeof buf) > 0);
    snprintf(want, sizeof want, "\"rp\":\"ipp/p%d\"", sw);
    CHECK(strstr(buf, want) != NULL);
    pr_set_shared(&L, sw, 0);
    CHECK(pr_json(&L, live, buf, sizeof buf) > 0);
    CHECK(strstr(buf, want) == NULL);
    CHECK(strstr(buf, "\"chooser\":[\"Desk\",\"Office\"]") != NULL);   // a StyleWriter not shared, and not on the port
    // Set to Something else: said, and no longer an ImageWriter for the Chooser.
    CHECK_EQ_INT(pr_set_model(&L, iw, PR_MODEL_NONE), 0);
    CHECK(pr_json(&L, live, buf, sizeof buf) > 0);
    CHECK(strstr(buf, "\"said_other\":true") != NULL);
    CHECK(strstr(buf, "\"chooser\":[\"ImageWriter LQ\",\"Office\"]") != NULL);
    CHECK(strstr(buf, "\"rp\":\"ipp/print\"") == NULL);     // the oldest record shares nothing
    // No port record at all: 0, nothing said, and the Chooser line is the AppleTalk printers'.
    fresh();
    lw = pr_at_seen(&L, PR_WHERE_CABLE, P("Office"), P("LaserWriter"), 0);
    pr_at_queried(&L, lw, 1, &info);
    memset(live, 0, sizeof live);
    CHECK(pr_json(&L, live, buf, sizeof buf) > 0);
    CHECK(strstr(buf, "\"port_on\":0,\"said_other\":false,\"chooser\":[\"Office\"]") != NULL);
}

// W-1116: while a Something else record is listed no port record gets the test page (the
// button's): an ImageWriter record's would hold the job lock to the stall
// limit. An AppleTalk printer still gets it; with none, nothing does.
static void test_test_target_said_other(void)
{
    fresh();
    pr_live_t live[PR_MAX];
    memset(live, 0, sizeof live);
    int iw = seen_iw(PR_PORT_IW2);
    pr_add_port(&L, PR_MODEL_IWLQ);
    CHECK_EQ_INT(pr_test_target(&L, live), iw);
    CHECK_EQ_INT(pr_set_model(&L, iw, PR_MODEL_NONE), 0);
    CHECK(pr_port_said_other(&L, 0) != NULL);
    CHECK_EQ_INT(pr_test_target(&L, live), -1);
    lw_info_t info;
    lw_info_default(&info);
    int lw = pr_at_seen(&L, PR_WHERE_CABLE, P("Office"), P("LaserWriter"), 0);
    pr_at_queried(&L, lw, 1, &info);
    CHECK_EQ_INT(pr_test_target(&L, live), lw);
}

// W-1116 (R8, R10): the person naming a model on the record that is on the port forgets the
// port's last answer, whatever the model; editing another record leaves the port's as it is.
static void test_set_model_keeps_current(void)
{
    fresh();
    int iw = seen_iw(PR_PORT_IW2);
    int lq = pr_add_port(&L, PR_MODEL_IWLQ);
    CHECK(pr_port_current(&L, 0) == pr_get(&L, iw));
    CHECK_EQ_INT(pr_set_model(&L, lq, PR_MODEL_SW2), 0);
    CHECK_EQ_INT(pr_port_heard(&L, 0), PR_HEARD_IMAGEWRITER);
    CHECK_EQ_INT(L.ports[0].heard_model, PR_MODEL_IW2);
    CHECK(pr_port_current(&L, 0) == pr_get(&L, iw));
    CHECK_EQ_INT(pr_port_is_imagewriter(&L, 0), 1);
    CHECK_EQ_INT(pr_set_model(&L, iw, PR_MODEL_SW1200), 0); // the one on the port: forgotten
    CHECK_EQ_INT(pr_port_heard(&L, 0), PR_HEARD_NONE);
    CHECK_EQ_INT(L.ports[0].heard_model, 0);
    CHECK(pr_port_current(&L, 0) == pr_get(&L, iw));          // the oldest, with nothing heard
    // A StyleWriter answering stays the one on the port while another record is named one.
    fresh();
    int sw = seen_sw(PR_MODEL_SW2);
    int iw1 = pr_add_port(&L, PR_MODEL_IW1);
    CHECK_EQ_INT(pr_set_model(&L, iw1, PR_MODEL_SWC1500), 0);
    CHECK_EQ_INT(pr_port_heard(&L, 0), PR_HEARD_STYLEWRITER);
    CHECK_EQ_INT(L.ports[0].heard_model, PR_MODEL_SW2);
    CHECK(pr_port_current(&L, 0) == pr_get(&L, sw));
    // R10: a change within a family forgets the answer too, so a record added later with
    // the old model is never the one on the port without its printer answering.
    fresh();
    int lq2 = pr_add_port(&L, PR_MODEL_IWLQ);              // the oldest, so the fallback
    iw = seen_iw(PR_PORT_IW2);
    CHECK(pr_port_current(&L, 0) == pr_get(&L, iw));
    CHECK_EQ_INT(pr_set_model(&L, iw, PR_MODEL_IW1), 0);    // "it's an original"
    CHECK_EQ_INT(pr_port_heard(&L, 0), PR_HEARD_NONE);
    CHECK_EQ_INT(L.ports[0].heard_model, 0);
    CHECK(pr_port_current(&L, 0) == pr_get(&L, lq2));
    int again = pr_add_port(&L, PR_MODEL_IW2);
    CHECK(again >= 0);
    CHECK(pr_port_current(&L, 0) == pr_get(&L, lq2));         // not the new II: it never answered
    CHECK(pr_port_current(&L, 0) != pr_get(&L, again));
    CHECK_EQ_INT(pr_port_seen(&L, 0, PR_PORT_IW2), again);     // once it does, it is
    CHECK(pr_port_current(&L, 0) == pr_get(&L, again));
    // And a StyleWriter's answer, corrected to another StyleWriter model, the same.
    fresh();
    sw = seen_sw(PR_MODEL_SW2);
    CHECK_EQ_INT(pr_set_model(&L, sw, PR_MODEL_SW1200), 0);
    CHECK_EQ_INT(pr_port_heard(&L, 0), PR_HEARD_NONE);
    CHECK_EQ_INT(L.ports[0].heard_model, 0);
}

// W-1116 (R9): every port record answers at ipp/p<id>; the oldest is also ipp/print. Removing
// the oldest moves ipp/print to the next one, whose own path keeps working (the board's
// routing, in a later commit).
static void test_path_moves_on_removal(void)
{
    fresh();
    int iw = seen_iw(PR_PORT_IW2);
    int sw = seen_sw(PR_MODEL_SW2);
    pr_live_t live[PR_MAX];
    memset(live, 0, sizeof live);
    static char buf[4096];
    char want[32];
    CHECK(pr_json(&L, live, buf, sizeof buf) > 0);
    snprintf(want, sizeof want, "\"id\":%d,", iw);
    CHECK(strstr(strstr(buf, want), "\"rp\":\"ipp/print\"") != NULL);
    snprintf(want, sizeof want, "\"rp\":\"ipp/p%d\"", sw);
    CHECK(strstr(buf, want) != NULL);
    CHECK_EQ_INT(pr_remove(&L, iw), 0);
    CHECK(pr_port(&L) == pr_get(&L, sw));
    CHECK(pr_json(&L, live, buf, sizeof buf) > 0);
    CHECK(strstr(buf, want) == NULL);
    CHECK(strstr(buf, "\"rp\":\"ipp/print\"") != NULL);
}

// W-1116: what each port record's AirPrint printer says of itself (pr_port_say), beside the
// board's own words for the printer on the port, and which record carries the port's live
// state (pr_port_live_id): the one on the port its own state, every other port record
// offline, in its family's offline words whatever the reason (one kind of Offline, Wells
// 2026-10-31); only the reason keyword (main's port_push) tells a taken port from a quiet one.
static void test_port_say(void)
{
    fresh();
    lw_info_t info;
    lw_info_default(&info);
    int iw = seen_iw(PR_PORT_IW2);
    int lq = seen_iw(PR_PORT_IWLQ);
    int lw = pr_at_seen(&L, PR_WHERE_CABLE, P("Office"), P("LaserWriter"), 0);
    pr_at_queried(&L, lw, 1, &info);
    pr_live_t live[PR_MAX];
    memset(live, 0, sizeof live);
    // Nothing on the port: the one that answered last says its own state (offline, as the
    // board reads it), the other is offline with nothing answering.
    CHECK_EQ_INT(pr_port_live_id(&L, 0), lq);
    CHECK_EQ_INT(pr_port_on(&L, 0, live), 0);
    CHECK_EQ_INT(pr_port_say(&L, live, lq), PR_PORT_SAY_OWN);
    CHECK_EQ_INT(pr_port_say(&L, live, iw), PR_PORT_SAY_OFFLINE);
    CHECK_EQ_INT(pr_port_say(&L, live, lw), PR_PORT_SAY_OWN);    // not the port's
    CHECK_EQ_INT(pr_port_say(&L, live, 99), PR_PORT_SAY_OWN);
    // A job taken for the II on that quiet port: the port's state is the II's while it runs
    // and while its failure shows, and the LQ, which answered last, is the one offline. A job
    // id that is no port record changes nothing.
    CHECK_EQ_INT(pr_port_live_job(&L, 0, iw), iw);
    CHECK_EQ_INT(pr_port_say_job(&L, live, iw, iw), PR_PORT_SAY_OWN);
    CHECK_EQ_INT(pr_port_say_job(&L, live, lq, iw), PR_PORT_SAY_TAKEN);
    CHECK_EQ_INT(pr_port_say_job(&L, live, lw, iw), PR_PORT_SAY_OWN);
    for (int job = 0; job < 3; job++) {
        int none = job == 0 ? 0 : job == 1 ? lw : 99;
        CHECK_EQ_INT(pr_port_live_job(&L, 0, none), lq);
        CHECK_EQ_INT(pr_port_say_job(&L, live, lq, none), PR_PORT_SAY_OWN);
        CHECK_EQ_INT(pr_port_say_job(&L, live, iw, none), PR_PORT_SAY_OFFLINE);
    }
    // The LQ is there: the port is taken for the II, whatever the LQ is called.
    live[pr_index(&L, lq)].present = 1;
    CHECK_EQ_INT(pr_port_on(&L, 0, live), lq);
    CHECK_EQ_INT(pr_port_say(&L, live, iw), PR_PORT_SAY_TAKEN);
    CHECK_EQ_INT(pr_port_say(&L, live, lq), PR_PORT_SAY_OWN);
    pr_rename(&L, lq, "Desk");
    CHECK_EQ_INT(pr_port_say(&L, live, iw), PR_PORT_SAY_TAKEN);
    // The II answers: the other way round.
    memset(live, 0, sizeof live);
    pr_port_seen(&L, 0, PR_PORT_IW2);
    CHECK_EQ_INT(pr_port_live_id(&L, 0), iw);
    CHECK_EQ_INT(pr_port_say(&L, live, lq), PR_PORT_SAY_OFFLINE);
    live[pr_index(&L, iw)].present = 1;
    CHECK_EQ_INT(pr_port_on(&L, 0, live), iw);
    CHECK_EQ_INT(pr_port_say(&L, live, iw), PR_PORT_SAY_OWN);
    CHECK_EQ_INT(pr_port_say(&L, live, lq), PR_PORT_SAY_TAKEN);
    // A Something else record in the list: the port is its (asked nothing), and every other
    // port record's port is taken, whatever answered and whatever is there.
    int se = pr_add_port(&L, PR_MODEL_SW2);
    CHECK(se >= 0);
    CHECK_EQ_INT(pr_set_model(&L, se, PR_MODEL_NONE), 0);
    CHECK(pr_port_said_other(&L, 0) == pr_get(&L, se));
    CHECK_EQ_INT(pr_port_live_id(&L, 0), se);
    CHECK_EQ_INT(pr_port_say(&L, live, iw), PR_PORT_SAY_TAKEN);
    CHECK_EQ_INT(pr_port_say(&L, live, lq), PR_PORT_SAY_TAKEN);
    CHECK_EQ_INT(pr_port_say(&L, live, se), PR_PORT_SAY_OWN);
    CHECK_EQ_INT(pr_remove(&L, se), 0);
    CHECK_EQ_INT(pr_port_live_id(&L, 0), iw);
    CHECK_EQ_INT(pr_port_say(&L, live, lq), PR_PORT_SAY_TAKEN);
    // Alone on the port: its own state, there or not.
    fresh();
    iw = seen_iw(PR_PORT_IW2);
    memset(live, 0, sizeof live);
    CHECK_EQ_INT(pr_port_live_id(&L, 0), iw);
    CHECK_EQ_INT(pr_port_say(&L, live, iw), PR_PORT_SAY_OWN);
    live[pr_index(&L, iw)].present = 1;
    CHECK_EQ_INT(pr_port_say(&L, live, iw), PR_PORT_SAY_OWN);
    // Nothing heard, two records added by hand: the oldest carries the port's state.
    fresh();
    iw = pr_add_port(&L, PR_MODEL_IW2);
    lq = pr_add_port(&L, PR_MODEL_IWLQ);
    memset(live, 0, sizeof live);
    CHECK_EQ_INT(pr_port_live_id(&L, 0), iw);
    CHECK_EQ_INT(pr_port_say(&L, live, iw), PR_PORT_SAY_OWN);
    CHECK_EQ_INT(pr_port_say(&L, live, lq), PR_PORT_SAY_OFFLINE);
    live[pr_index(&L, iw)].present = 1;
    CHECK_EQ_INT(pr_port_say(&L, live, lq), PR_PORT_SAY_TAKEN);
    // A StyleWriter record while an ImageWriter answers, and the reverse.
    fresh();
    int sw = seen_sw(PR_MODEL_SW2);
    iw = seen_iw(PR_PORT_IW2);
    memset(live, 0, sizeof live);
    live[pr_index(&L, iw)].present = 1;
    CHECK_EQ_INT(pr_port_live_id(&L, 0), iw);
    CHECK_EQ_INT(pr_port_say(&L, live, sw), PR_PORT_SAY_TAKEN);
    memset(live, 0, sizeof live);
    pr_port_seen_sw(&L, 0, PR_MODEL_SW2);
    live[pr_index(&L, sw)].present = 1;
    CHECK_EQ_INT(pr_port_live_id(&L, 0), sw);
    CHECK_EQ_INT(pr_port_say(&L, live, iw), PR_PORT_SAY_TAKEN);
    // No port record: nothing carries the port.
    fresh();
    CHECK_EQ_INT(pr_port_live_id(&L, 0), -1);
    lw = pr_at_seen(&L, PR_WHERE_CABLE, P("Office"), P("LaserWriter"), 0);
    CHECK_EQ_INT(pr_port_live_id(&L, 0), -1);
    CHECK_EQ_INT(pr_port_on(&L, 0, live), 0);
}

// W-1116: the name vintage Macs see for the printer port, and the queue name at boot: the
// oldest ImageWriter record's, fixed across swaps; with no ImageWriter the oldest port
// record's; with no port record "AirWriter".
static void test_chooser_name(void)
{
    char name[PR_NAME_MAX];
    lw_info_t info;
    lw_info_default(&info);
    fresh();
    pr_chooser_name(&L, name, sizeof name);
    CHECK(strcmp(name, "AirWriter") == 0);
    int lw = pr_at_seen(&L, PR_WHERE_CABLE, P("Office"), P("LaserWriter"), 0);
    pr_at_queried(&L, lw, 1, &info);
    pr_chooser_name(&L, name, sizeof name);                 // an AppleTalk printer is no name for the port
    CHECK(strcmp(name, "AirWriter") == 0);
    int sw = seen_sw(PR_MODEL_SW2);
    pr_chooser_name(&L, name, sizeof name);
    CHECK(strcmp(name, "StyleWriter II") == 0);             // the oldest port record, no ImageWriter
    int iw = seen_iw(PR_PORT_IW2);
    pr_chooser_name(&L, name, sizeof name);
    CHECK(strcmp(name, "ImageWriter II") == 0);             // the ImageWriter, though newer
    int lq = seen_iw(PR_PORT_IWLQ);
    pr_chooser_name(&L, name, sizeof name);
    CHECK(strcmp(name, "ImageWriter II") == 0);             // the oldest ImageWriter: not the LQ
    pr_rename(&L, iw, "Desk");
    pr_chooser_name(&L, name, sizeof name);
    CHECK(strcmp(name, "Desk") == 0);                       // as named on the page
    pr_port_seen(&L, 0, PR_PORT_IWLQ);                         // the LQ answers: fixed across swaps
    CHECK(pr_port_current(&L, 0) == pr_get(&L, lq));
    pr_chooser_name(&L, name, sizeof name);
    CHECK(strcmp(name, "Desk") == 0);
    // The name follows pr_offers' one port offer (in list order: the LaserWriter came first).
    int ids[8];
    CHECK_EQ_INT(pr_offers(&L, PR_WHERE_TUNNEL, ids, 8), 2);
    CHECK_EQ_INT(ids[0], lw);
    CHECK_EQ_INT(ids[1], iw);
    CHECK_EQ_INT(pr_remove(&L, iw), 0);
    pr_chooser_name(&L, name, sizeof name);
    CHECK(strcmp(name, "ImageWriter LQ") == 0);
    CHECK_EQ_INT(pr_remove(&L, lq), 0);
    pr_chooser_name(&L, name, sizeof name);
    CHECK(strcmp(name, "StyleWriter II") == 0);
    CHECK_EQ_INT(pr_remove(&L, sw), 0);
    pr_chooser_name(&L, name, sizeof name);
    CHECK(strcmp(name, "AirWriter") == 0);
    // Cut to the buffer.
    seen_iw(PR_PORT_IW2);
    pr_chooser_name(&L, name, 6);
    CHECK(strcmp(name, "Image") == 0);
}

#define ICON_NAME(p) #p,
static const char *const k_served[] = { ICON_SETS(ICON_NAME) };

static int served(const char *icon)
{
    for (size_t k = 0; k < sizeof k_served / sizeof k_served[0]; k++)
        if (!strcmp(k_served[k], icon)) return 1;
    return 0;
}

// Every name a Printer Description of Apple's gives, with the icon that file carries.
static void test_icons(void)
{
    static const struct { const char *product, *icon; } lw[] = {
        { "LaserWriter", "lw" }, { "LaserWriter Plus", "lw" },
        { "LaserWriter II NT", "lw2" }, { "LaserWriter II NTX", "lw2" },
        { "LaserWriter IIf", "lw2" }, { "LaserWriter IIg", "lw2" },
        { "LaserWriter Personal NT", "plw" }, { "LaserWriter Personal NTR", "plw" },
        { "LaserWriter Personal 320", "lw4600" }, { "LaserWriter 4/600 PS", "lw4600" },
        { "LaserWriter Select 360", "lwselect" }, { "LaserWriter Select 360f", "lwselect" },
        { "LaserWriter Select 610", "lwselect" },
        { "LaserWriter Pro 400", "lwpro400" }, { "LaserWriter Pro 405", "lwpro400" },
        { "PC-PR3000PS/4", "lwpro400" }, { "PC-PR3000PS/4F", "lwpro400" },
        { "LaserWriter Pro 600", "lwpro600" }, { "LaserWriter Pro 630", "lwpro600" },
        { "LaserWriter 16/600 PS", "lwpro600" }, { "LaserWriter 16/600 PS Fax", "lwpro600" },
        { "LaserWriter 16/600 PS-J", "lwpro600" },
        { "LaserWriter Pro 810", "lwpro810" }, { "LaserWriter Pro 810f", "lwpro810" },
        { "LaserWriter 12/640 PS", "lw12640" }, { "LaserWriter 8500", "lw8500" },
        { "Color LaserWriter 12/600 PS", "clw" }, { "Color LaserWriter 12/600 PS-J", "clw" },
        { "Color LaserWriter 12/660 PS", "clw" },
        { "HP LaserJet 4MP", "lw2" },                   // not one of Apple's
    };
    static const struct { int kind, model; const char *icon; } port[] = {
        { PR_KIND_IMAGEWRITER, PR_MODEL_IW1, "icon" }, { PR_KIND_IMAGEWRITER, PR_MODEL_IW2, "icon" },
        { PR_KIND_IMAGEWRITER, PR_MODEL_IWLQ, "iwlq" },
        { PR_KIND_STYLEWRITER, PR_MODEL_SW1, "sworiginal" }, { PR_KIND_STYLEWRITER, PR_MODEL_SW2, "sw2" },
        { PR_KIND_STYLEWRITER, PR_MODEL_SW1200, "sw1200" }, { PR_KIND_STYLEWRITER, PR_MODEL_SWC1500, "csw1500" },
        { PR_KIND_STYLEWRITER, PR_MODEL_SWC2200, "csw2200" }, { PR_KIND_STYLEWRITER, PR_MODEL_SWC2400, "stylewriter" },
        { PR_KIND_STYLEWRITER, PR_MODEL_SWC2500, "stylewriter" },
        { PR_KIND_STYLEWRITER, PR_MODEL_NONE, "stylewriter" }, { PR_KIND_IMAGEWRITER, PR_MODEL_NONE, "icon" },
    };
    lw_info_t i;
    char path[256];
    for (size_t k = 0; k < sizeof lw / sizeof lw[0]; k++) {
        lw_info_default(&i);
        strcpy(i.product, lw[k].product);
        strcpy(i.version, "47.0");
        const char *icon = pr_icon(PR_KIND_LASERWRITER, PR_MODEL_NONE, &i);
        CHECK(!strcmp(icon, lw[k].icon));
        CHECK(served(icon));
    }
    lw_info_default(&i);                               // never answered: not the first LaserWriter
    CHECK(!strcmp(pr_icon(PR_KIND_LASERWRITER, PR_MODEL_NONE, &i), "lw2"));
    CHECK(!strcmp(pr_icon(PR_KIND_LASERWRITER, PR_MODEL_NONE, NULL), "lw2"));
    for (size_t k = 0; k < sizeof port / sizeof port[0]; k++) {
        const char *icon = pr_icon(port[k].kind, port[k].model, NULL);
        CHECK(!strcmp(icon, port[k].icon));
        CHECK(served(icon));
    }
    CHECK(!strcmp(pr_icon(PR_KIND_UNKNOWN, PR_MODEL_NONE, NULL), ""));
    // Every set the board serves has its three PNGs.
    static const int sizes[] = { 48, 128, 512 };
    for (size_t k = 0; k < sizeof k_served / sizeof k_served[0]; k++)
        for (size_t z = 0; z < sizeof sizes / sizeof sizes[0]; z++) {
            snprintf(path, sizeof path, ICON_DIR "/%s-%d.png", k_served[k], sizes[z]);
            FILE *f = fopen(path, "rb");
            CHECK(f != NULL);
            if (f) fclose(f);
        }
}

static void test_family_of_kind(void)
{
    CHECK_EQ_INT(pr_family_of(PR_KIND_IMAGEWRITER), PR_FAM_IMAGEWRITER);
    CHECK_EQ_INT(pr_family_of(PR_KIND_STYLEWRITER), PR_FAM_STYLEWRITER);
    CHECK_EQ_INT(pr_family_of(PR_KIND_LASERWRITER), PR_FAM_NONE);
    CHECK_EQ_INT(pr_family_of(PR_KIND_UNKNOWN), PR_FAM_NONE);
    CHECK_EQ_INT(pr_family_of(-1), PR_FAM_NONE);
    CHECK_EQ_INT(pr_family_of(PR_KIND_QDLASER), PR_FAM_QDLASER);
}

// ------------------------------------------------------------- W-1102: QuickDraw LaserWriters

static int seen_qd(uint8_t engine) { pr_port_seen_qd(&L, 0, engine); return pr_port_seen_qd(&L, 0, engine); }

// W-1174: a QuickDraw LaserWriter's record on Atkinson moves to blue noise; any other screen,
// and any other printer's record, stays.
static void test_qd_to_bluenoise(void)
{
    fresh();
    int id = seen_qd(0x29);
    CHECK(id > 0);
    pr_rec_t *r = pr_get(&L, id);
    if (!r) return;
    snprintf(r->dither, sizeof r->dither, "atkinson");
    CHECK_EQ_INT(pr_to_bluenoise(&L, PR_KIND_QDLASER), 1);
    CHECK(!strcmp(r->dither, "bluenoise"));
    CHECK_EQ_INT(pr_to_bluenoise(&L, PR_KIND_QDLASER), 0);
    snprintf(r->dither, sizeof r->dither, "floyd");
    CHECK_EQ_INT(pr_to_bluenoise(&L, PR_KIND_QDLASER), 0);
    CHECK(!strcmp(r->dither, "floyd"));
    int iw = pr_add_port(&L, PR_MODEL_IW2);
    CHECK(iw > 0);
    const pr_rec_t *w = pr_get(&L, iw);
    CHECK(w && !strcmp(w->dither, "atkinson"));
    CHECK_EQ_INT(pr_to_bluenoise(&L, PR_KIND_QDLASER), 0);
    CHECK(w && !strcmp(w->dither, "atkinson"));

    // An Unknown printer's record, made when the port said nothing, that a 300 then takes over.
    fresh();
    int u = seen_iw(PR_PORT_SILENT);
    CHECK(u > 0);
    int q = seen_qd(0x29);
    CHECK_EQ_INT(q, u);                                     // the same record, converted
    const pr_rec_t *qr = pr_get(&L, q);
    CHECK(qr && qr->kind == PR_KIND_QDLASER);
    CHECK(qr && !strcmp(qr->dither, "bluenoise"));
}

// W-1177: a StyleWriter takes blue noise as the 300 does: a found one, an Unknown printer's
// record a StyleWriter takes over, one the person names, and once a record left on Atkinson.
static void test_sw_to_bluenoise(void)
{
    fresh();
    int id = seen_sw(PR_MODEL_SWC2500);
    CHECK(id > 0);
    pr_rec_t *r = pr_get(&L, id);
    if (!r) return;
    CHECK(!strcmp(r->dither, "bluenoise"));                 // found
    snprintf(r->dither, sizeof r->dither, "atkinson");      // a record from before
    CHECK_EQ_INT(pr_to_bluenoise(&L, PR_KIND_QDLASER), 0);
    CHECK_EQ_INT(pr_to_bluenoise(&L, PR_KIND_STYLEWRITER), 1);
    CHECK(!strcmp(r->dither, "bluenoise"));
    CHECK_EQ_INT(pr_to_bluenoise(&L, PR_KIND_STYLEWRITER), 0);
    snprintf(r->dither, sizeof r->dither, "apple");         // one picked stays
    CHECK_EQ_INT(pr_to_bluenoise(&L, PR_KIND_STYLEWRITER), 0);
    CHECK(!strcmp(r->dither, "apple"));
    CHECK_EQ_INT(pr_set_model(&L, id, PR_MODEL_SWC2400), 0); // another StyleWriter: stays
    CHECK(!strcmp(r->dither, "apple"));
    snprintf(r->dither, sizeof r->dither, "atkinson");
    CHECK_EQ_INT(pr_set_model(&L, id, PR_MODEL_SW2), 0);
    CHECK(!strcmp(r->dither, "atkinson"));                  // already a StyleWriter's

    fresh();
    int u = seen_iw(PR_PORT_SILENT);
    CHECK(u > 0);
    CHECK_EQ_INT(seen_sw(PR_MODEL_SWC2500), u);             // the same record, converted
    CHECK(pr_get(&L, u) && !strcmp(pr_get(&L, u)->dither, "bluenoise"));

    fresh();
    int iw = seen_iw(PR_PORT_IW2);                          // an ImageWriter keeps Atkinson
    CHECK(iw > 0 && !strcmp(pr_get(&L, iw)->dither, "atkinson"));
    CHECK_EQ_INT(pr_to_bluenoise(&L, PR_KIND_STYLEWRITER), 0);
    CHECK_EQ_INT(pr_set_model(&L, iw, PR_MODEL_SW2), 0);    // named a StyleWriter: blue noise
    CHECK(!strcmp(pr_get(&L, iw)->dither, "bluenoise"));
    CHECK_EQ_INT(pr_set_model(&L, iw, PR_MODEL_IW2), 0);    // an ImageWriter after all: back
    CHECK(!strcmp(pr_get(&L, iw)->dither, "atkinson"));
    CHECK_EQ_INT(pr_set_model(&L, iw, PR_MODEL_SW2), 0);
    CHECK_EQ_INT(pr_set_model(&L, iw, PR_MODEL_NONE), 0);   // Something else: back
    CHECK(!strcmp(pr_get(&L, iw)->dither, "atkinson"));
    CHECK_EQ_INT(pr_set_model(&L, iw, PR_MODEL_SW2), 0);    // a screen picked on the way stays
    snprintf(pr_get(&L, iw)->dither, sizeof pr_get(&L, iw)->dither, "floyd");
    CHECK_EQ_INT(pr_set_model(&L, iw, PR_MODEL_IW2), 0);
    CHECK(!strcmp(pr_get(&L, iw)->dither, "floyd"));
}

static void test_qd_new_record_needs_two_answers(void)
{
    fresh();
    CHECK_EQ_INT(pr_port_seen_qd(&L, 0, 0x29), PR_SEEN_AGAIN);
    CHECK_EQ_INT(L.n, 0);
    int id = pr_port_seen_qd(&L, 0, 0x29);
    CHECK(id > 0);
    const pr_rec_t *r = pr_get(&L, id);
    CHECK(r != NULL);
    if (!r) return;
    CHECK_EQ_INT(r->where, PR_WHERE_PORT);
    CHECK_EQ_INT(r->kind, PR_KIND_QDLASER);
    CHECK_EQ_INT(r->model, PR_MODEL_PLW300);
    CHECK_EQ_INT(r->shared, 1);
    CHECK_EQ_INT(r->found_auto, 1);
    CHECK_EQ_INT(r->identified, 1);
    CHECK(!strcmp(r->name, "Personal LaserWriter 300"));
    CHECK(!strcmp(r->dither, "bluenoise"));                 // W-1174
    CHECK_EQ_INT(pr_family_of(r->kind), PR_FAM_QDLASER);
    CHECK_EQ_INT(pr_port_is_qdlaser(&L, 0), 1);
    CHECK_EQ_INT(pr_port_is_stylewriter(&L, 0), 0);
    CHECK_EQ_INT(pr_port_is_imagewriter(&L, 0), 0);
    CHECK(!strcmp(pr_kind_name(PR_KIND_QDLASER), "qdlaser"));
    CHECK(!strcmp(pr_model_name(PR_MODEL_PLW300), "Personal LaserWriter 300"));
    CHECK_EQ_INT(pr_model_to_qd(PR_MODEL_PLW300), QD_PLW300);
    CHECK_EQ_INT(pr_model_to_qd(PR_MODEL_SW2), QD_NONE);
    CHECK_EQ_INT(pr_model_from_qd(QD_PLW300), PR_MODEL_PLW300);
    CHECK_EQ_INT(pr_model_from_qd(QD_NONE), PR_MODEL_NONE);
    CHECK_EQ_INT(pr_has_apple_screen(PR_KIND_QDLASER), 1);
    CHECK_EQ_INT(pr_has_apple_screen(PR_KIND_STYLEWRITER), 1);
    CHECK_EQ_INT(pr_has_apple_screen(PR_KIND_IMAGEWRITER), 0);
    CHECK_EQ_INT(pr_has_apple_screen(PR_KIND_LASERWRITER), 0);

    // One garbled answer in between starts over: a 300 then an LS then a 300 makes nothing.
    fresh();
    CHECK_EQ_INT(pr_port_seen_qd(&L, 0, 0x29), PR_SEEN_AGAIN);
    CHECK_EQ_INT(pr_port_seen_sw(&L, 0, PR_MODEL_SW2), PR_SEEN_AGAIN);
    CHECK_EQ_INT(pr_port_seen_qd(&L, 0, 0x29), PR_SEEN_AGAIN);
    CHECK_EQ_INT(L.n, 0);

    // The printer that said nothing becomes it.
    fresh();
    int u = pr_port_seen(&L, 0, PR_PORT_SILENT);
    CHECK_EQ_INT(seen_qd(0x29), u);
    CHECK_EQ_INT(pr_get(&L, u)->kind, PR_KIND_QDLASER);
    CHECK_EQ_INT(notes_of(PR_NOTE_UNKNOWN_PORT), 0);
}

static void test_qd_known_record_at_once(void)
{
    fresh();
    int id = seen_qd(0x29);
    seen_iw(PR_PORT_IW2);                                    // another printer answered since
    CHECK_EQ_INT(pr_port_seen_qd(&L, 0, 0x29), id);             // one answer: its record at once
    CHECK_EQ_INT(pr_port_heard(&L, 0), PR_HEARD_QDLASER);
    CHECK(pr_port_current(&L, 0) == pr_get(&L, id));
    CHECK_EQ_INT(L.n, 2);
}

static void test_qd_unsupported_named_not_shared(void)
{
    // A Japanese model (23): named, never a record, and only on the second answer in a row.
    fresh();
    CHECK_EQ_INT(pr_port_seen_qd(&L, 0, 0x23), PR_SEEN_AGAIN);
    CHECK_EQ_INT(L.ports[0].qd_other, 0);
    CHECK_EQ_INT(pr_port_seen_qd(&L, 0, 0x23), -1);
    CHECK_EQ_INT(L.n, 0);
    CHECK_EQ_INT(L.ports[0].qd_other, 0x23);
    pr_live_t live[PR_MAX];
    memset(live, 0, sizeof live);
    static char buf[4096];
    pr_json(&L, live, buf, sizeof buf);
    CHECK(strstr(buf, "\"port_unsupported\":\"QuickDraw LaserWriter\"") != NULL);
    pr_port_clock_gone(&L, 0);
    CHECK_EQ_INT(L.ports[0].qd_other, 0);
    pr_json(&L, live, buf, sizeof buf);
    CHECK(strstr(buf, "\"port_unsupported\":\"\"") != NULL);
    CHECK_EQ_INT(pr_port_seen_qd(&L, 0, 0x23), PR_SEEN_AGAIN); // and a pending one is forgotten too
    // A 300 after it: named and shared, and the unsupported one is gone.
    fresh();
    seen_qd(0x23);
    seen_qd(0x29);
    CHECK_EQ_INT(L.ports[0].qd_other, 0);
    CHECK_EQ_INT(L.n, 1);
}

// W-1146: any answer but the 300's, the LS's and a Japanese model's is a Select 300, found and
// shared as they are: a model of its own (its name, icon and uuid), stored only in a version 6
// list.
static void test_qd_select_record(void)
{
    fresh();
    CHECK_EQ_INT(pr_port_seen_qd(&L, 0, 0x55), PR_SEEN_AGAIN);
    int id = pr_port_seen_qd(&L, 0, 0x55);
    CHECK(id > 0);
    const pr_rec_t *r = pr_get(&L, id);
    CHECK(r != NULL);
    if (!r) return;
    CHECK_EQ_INT(r->kind, PR_KIND_QDLASER);
    CHECK_EQ_INT(r->model, PR_MODEL_SEL300);
    CHECK_EQ_INT(r->shared, 1);
    CHECK_EQ_INT(L.ports[0].qd_other, 0);
    CHECK(!strcmp(r->name, "LaserWriter Select 300"));
    CHECK(!strcmp(pr_icon(r->kind, r->model, NULL), qd_spec(QD_SEL300)->icon));
    CHECK(!strncmp(r->uuid + 28, "0d03", 4));
    CHECK_EQ_INT(pr_model_to_qd(PR_MODEL_SEL300), QD_SEL300);
    CHECK_EQ_INT(pr_model_from_qd(QD_SEL300), PR_MODEL_SEL300);
    pr_live_t live[PR_MAX];
    memset(live, 0, sizeof live);
    static char buf[4096];
    pr_json(&L, live, buf, sizeof buf);
    CHECK(strstr(buf, "\"port_unsupported\":\"\"") != NULL);
    // Another answer that is not the 300's or the LS's is the same Select: the same record.
    CHECK_EQ_INT(pr_port_seen_qd(&L, 0, 0x31), id);
    // Never named by hand, as the 300 isn't.
    int iw = seen_iw(PR_PORT_IW2);
    CHECK_EQ_INT(pr_set_model(&L, iw, PR_MODEL_SEL300), -1);
    CHECK_EQ_INT(pr_add_port(&L, PR_MODEL_SEL300), -1);

    // Stored as 6; a 5 never holds one, a 6 loads back the same.
    static uint8_t blob[4096];
    size_t n = pr_save(&L, blob, sizeof blob);
    CHECK(n > 0);
    CHECK_EQ_INT(blob[2], 6);
    pr_list_t M;
    pr_init(&M, MAC, 1);
    CHECK_EQ_INT(pr_load(&M, blob, n), 0);
    CHECK_EQ_INT(M.n, L.n);
    CHECK(memcmp(M.r, L.r, sizeof L.r[0] * L.n) == 0);
    uint8_t bad[4096];
    memcpy(bad, blob, n);
    bad[2] = 5;
    CHECK_EQ_INT(pr_load(&M, bad, n), -1);
    // Two different answers in a row are not a Select (another printer's reply garbled): the
    // same one twice is.
    fresh();
    CHECK_EQ_INT(pr_port_seen_qd(&L, 0, 0x31), PR_SEEN_AGAIN);
    CHECK_EQ_INT(pr_port_seen_qd(&L, 0, 0x55), PR_SEEN_AGAIN);
    CHECK_EQ_INT(L.n, 0);
    CHECK(pr_port_seen_qd(&L, 0, 0x55) > 0);
    CHECK_EQ_INT(L.n, 1);
    // An LS with it: still 6. Without it, the LS's 5.
    fresh();
    seen_qd(0x0D);
    seen_qd(0x55);
    n = pr_save(&L, blob, sizeof blob);
    CHECK_EQ_INT(blob[2], 6);
    fresh();
    seen_qd(0x0D);
    n = pr_save(&L, blob, sizeof blob);
    CHECK_EQ_INT(blob[2], 5);
}

// W-1145: an LS is found and shared as the 300 is: two answers make its record, a model of its
// own (its own name, icon and uuid), stored only in a version 5 list.
static void test_qd_ls_record(void)
{
    fresh();
    CHECK_EQ_INT(pr_port_seen_qd(&L, 0, 0x0D), PR_SEEN_AGAIN);
    CHECK_EQ_INT(L.n, 0);
    int id = pr_port_seen_qd(&L, 0, 0x0D);
    CHECK(id > 0);
    const pr_rec_t *r = pr_get(&L, id);
    CHECK(r != NULL);
    if (!r) return;
    CHECK_EQ_INT(r->kind, PR_KIND_QDLASER);
    CHECK_EQ_INT(r->model, PR_MODEL_PLWLS);
    CHECK_EQ_INT(r->shared, 1);
    CHECK_EQ_INT(L.ports[0].qd_other, 0);
    CHECK(!strcmp(r->name, "Personal LaserWriter LS"));
    CHECK(!strcmp(pr_icon(r->kind, r->model, NULL), "plwls"));
    CHECK(!strncmp(r->uuid + 28, "0c03", 4));
    CHECK_EQ_INT(pr_model_to_qd(PR_MODEL_PLWLS), QD_PLWLS);
    CHECK_EQ_INT(pr_model_from_qd(QD_PLWLS), PR_MODEL_PLWLS);
    pr_live_t live[PR_MAX];
    memset(live, 0, sizeof live);
    static char buf[4096];
    pr_json(&L, live, buf, sizeof buf);
    CHECK(strstr(buf, "\"port_unsupported\":\"\"") != NULL);
    // Never named by hand, as the 300 isn't.
    int iw = seen_iw(PR_PORT_IW2);
    CHECK_EQ_INT(pr_set_model(&L, iw, PR_MODEL_PLWLS), -1);
    CHECK_EQ_INT(pr_add_port(&L, PR_MODEL_PLWLS), -1);
    // A 300 on the port afterwards is a record of its own.
    int lw = seen_qd(0x29);
    CHECK(lw > 0 && lw != id);
    CHECK_EQ_INT(pr_get(&L, lw)->model, PR_MODEL_PLW300);

    // Stored as 5; a 4 never holds one, a 5 loads back the same.
    static uint8_t blob[4096];
    size_t n = pr_save(&L, blob, sizeof blob);
    CHECK(n > 0);
    CHECK_EQ_INT(blob[2], 5);
    pr_list_t M;
    pr_init(&M, MAC, 1);
    CHECK_EQ_INT(pr_load(&M, blob, n), 0);
    CHECK_EQ_INT(M.n, L.n);
    CHECK(memcmp(M.r, L.r, sizeof L.r[0] * L.n) == 0);
    uint8_t bad[4096];
    memcpy(bad, blob, n);
    bad[2] = 4;
    CHECK_EQ_INT(pr_load(&M, bad, n), -1);
    memcpy(bad, blob, n);                                    // kind and model must agree
    size_t at = 6 + (size_t)pr_index(&L, id) * sizeof(pr_rec_t) + offsetof(pr_rec_t, kind);
    bad[at] = PR_KIND_IMAGEWRITER;
    CHECK_EQ_INT(pr_load(&M, bad, n), -1);
    // Without it, the list goes back to 4.
    fresh();
    seen_qd(0x29);
    n = pr_save(&L, blob, sizeof blob);
    CHECK_EQ_INT(blob[2], 4);
}

static void test_qd_uuid_family_3(void)
{
    fresh();
    int id = seen_qd(0x29);
    const pr_rec_t *r = pr_get(&L, id);
    CHECK(r && !strncmp(r->uuid + 28, "0b03", 4));
}

static void test_qd_blob_v4(void)
{
    fresh();
    seen_iw(PR_PORT_IW2);
    static uint8_t buf[4096];
    size_t n = pr_save(&L, buf, sizeof buf);
    CHECK_EQ_INT(buf[2], 1);                                 // a list without one saves as before
    int id = seen_qd(0x29);
    n = pr_save(&L, buf, sizeof buf);
    CHECK(n > 0);
    CHECK_EQ_INT(buf[2], 4);
    pr_list_t M;
    pr_init(&M, MAC, 1);
    CHECK_EQ_INT(pr_load(&M, buf, n), 0);
    CHECK_EQ_INT(M.n, L.n);
    CHECK(memcmp(M.r, L.r, sizeof L.r[0] * L.n) == 0);
    CHECK_EQ_INT(pr_get(&M, id)->kind, PR_KIND_QDLASER);
    uint8_t bad[4096];
    memcpy(bad, buf, n);
    bad[2] = 3;                                              // a 3 never holds one
    CHECK_EQ_INT(pr_load(&M, bad, n), -1);
    memcpy(bad, buf, n);                                     // kind and model must agree
    size_t at = 6 + (size_t)pr_index(&L, id) * sizeof(pr_rec_t) + offsetof(pr_rec_t, model);
    bad[at] = PR_MODEL_SW2;
    CHECK_EQ_INT(pr_load(&M, bad, n), -1);
    CHECK_EQ_INT(pr_blob_newer(buf, n), 0);
    memcpy(bad, buf, n);
    bad[2] = 7;
    CHECK_EQ_INT(pr_blob_newer(bad, n), 1);
    CHECK_EQ_INT(PR_BLOB_VER, 6);
    CHECK_EQ_INT(sizeof(pr_rec_t), 284);
}

static void test_qd_apple_screen_allowed(void)
{
    fresh();
    pr_post_t r;
    char body[96];
    int qd = seen_qd(0x29);
    snprintf(body, sizeof body, "{\"id\":%d,\"dither\":\"apple\"}", qd);
    CHECK_EQ_INT(pr_post(&L, body, &r), 0);
    CHECK(!strcmp(pr_get(&L, qd)->dither, "apple"));
    int iw = seen_iw(PR_PORT_IW2);
    snprintf(body, sizeof body, "{\"id\":%d,\"dither\":\"apple\"}", iw);
    CHECK_EQ_INT(pr_post(&L, body, &r), -1);
}

static void test_qd_takes_port_from_imagewriter(void)
{
    fresh();
    int iw = seen_iw(PR_PORT_IW2);
    int qd = seen_qd(0x29);
    pr_live_t live[PR_MAX];
    memset(live, 0, sizeof live);
    live[pr_index(&L, qd)].present = 1;
    CHECK_EQ_INT(pr_port_absent(&L, live, iw), 1);
    CHECK_EQ_INT(pr_port_absent(&L, live, qd), 0);
    CHECK_EQ_INT(pr_job_gate(&L, iw, PR_HEARD_QDLASER, PR_MODEL_NONE, 1), PR_GATE_OTHER);
    CHECK_EQ_INT(pr_port_say(&L, live, iw), PR_PORT_SAY_TAKEN);
    CHECK_EQ_INT(pr_port_live_id(&L, 0), qd);
    CHECK_EQ_INT(pr_test_target(&L, live), qd);
    int ids[PR_MAX];
    int n = pr_offers(&L, PR_WHERE_CABLE, ids, PR_MAX);      // vintage Macs get the ImageWriter only
    CHECK_EQ_INT(n, 1);
    CHECK_EQ_INT(ids[0], iw);
    pr_port_answered(&L, 0, PR_HEARD_QDLASER);                  // its own answer names it
    CHECK_EQ_INT(pr_port_heard(&L, 0), PR_HEARD_QDLASER);
    CHECK(pr_port_current(&L, 0) == pr_get(&L, qd));
    live[pr_index(&L, qd)].attention = 1;
    live[pr_index(&L, qd)].fault = PR_FAULT_JAM;
    static char buf[4096];
    pr_json(&L, live, buf, sizeof buf);
    CHECK(strstr(buf, "\"kind\":\"qdlaser\"") != NULL);
    CHECK(strstr(buf, "\"fault\":\"jam\"") != NULL);
    // Its AirPrint path, for the settings page's AirPrint list: its own, as any second port
    // record's (printers.c serves it there).
    CHECK_EQ_INT(pr_get(&L, qd)->shared, 1);
    char want[64];
    snprintf(want, sizeof want, "\"id\":%d,\"name\":\"Personal LaserWriter 300\"", qd);
    const char *rec = strstr(buf, want);
    CHECK(rec != NULL);
    snprintf(want, sizeof want, "\"rp\":\"ipp/p%d\"", qd);
    CHECK(rec && strstr(rec, want) != NULL && strstr(rec, want) < strstr(rec, "}"));
}

static void test_qd_not_addable_by_hand(void)
{
    fresh();
    pr_post_t r;
    CHECK_EQ_INT(pr_post(&L, "{\"add_port\":\"Personal LaserWriter 300\"}", &r), -1);
    CHECK_EQ_INT(L.n, 0);
    int qd = seen_qd(0x29);
    CHECK_EQ_INT(pr_set_model(&L, qd, PR_MODEL_IW2), -1);
    CHECK_EQ_INT(pr_set_model(&L, qd, PR_MODEL_NONE), -1);
    CHECK_EQ_INT(pr_get(&L, qd)->model, PR_MODEL_PLW300);
    int iw = seen_iw(PR_PORT_IW2);
    CHECK_EQ_INT(pr_set_model(&L, iw, PR_MODEL_PLW300), -1);
    CHECK_EQ_INT(pr_add_port(&L, PR_MODEL_PLW300), -1);
}

static void test_qd_icon_served(void)
{
    const char *icon = pr_icon(PR_KIND_QDLASER, PR_MODEL_PLW300, NULL);
    CHECK(!strcmp(icon, "lw4600"));
    CHECK(served(icon));
    CHECK(!strcmp(pr_icon(PR_KIND_QDLASER, PR_MODEL_NONE, NULL), "lw4600"));
}

// ------------------------------------------------------------- W-1179: two printer sockets

static void fresh2(void) { fresh(); L.n_ports = 2; }
static int seen_iw_on(int s, pr_port_seen_t what) { pr_port_seen(&L, s, what); return pr_port_seen(&L, s, what); }
static int seen_sw_on(int s, pr_model_t m) { pr_port_seen_sw(&L, s, m); return pr_port_seen_sw(&L, s, m); }
static void live_on(pr_live_t live[PR_MAX], int id) { live[pr_index(&L, id)].present = live[pr_index(&L, id)].ready = 1; }

static void test_two_sockets_two_printers(void)
{
    fresh2();
    int iw = seen_iw_on(0, PR_PORT_IW2), sw = seen_sw_on(1, PR_MODEL_SWC2500);
    CHECK(iw > 0 && sw > 0 && iw != sw);
    CHECK_EQ_INT(L.n, 2);
    CHECK_EQ_INT(pr_get(&L, iw)->port, 0);
    CHECK_EQ_INT(pr_get(&L, sw)->port, 1);
    CHECK_EQ_INT(pr_port_current(&L, 0)->id, iw);
    CHECK_EQ_INT(pr_port_current(&L, 1)->id, sw);
    CHECK_EQ_INT(pr_port_heard(&L, 0), PR_HEARD_IMAGEWRITER);
    CHECK_EQ_INT(pr_port_heard(&L, 1), PR_HEARD_STYLEWRITER);
    CHECK(pr_port_is_imagewriter(&L, 0) && pr_port_is_stylewriter(&L, 1));
    CHECK(!pr_port_other_family(&L, 0, PR_HEARD_IMAGEWRITER));
    CHECK(!pr_port_other_family(&L, 1, PR_HEARD_STYLEWRITER));
    // Both shared and both there: each is its own socket's, neither takes the other's port.
    CHECK(pr_get(&L, iw)->shared && pr_get(&L, sw)->shared);
    pr_live_t live[PR_MAX] = { 0 };
    live_on(live, iw);
    live_on(live, sw);
    CHECK_EQ_INT(pr_port_say(&L, live, iw), PR_PORT_SAY_OWN);
    CHECK_EQ_INT(pr_port_say(&L, live, sw), PR_PORT_SAY_OWN);
    CHECK(!pr_port_absent(&L, live, iw) && !pr_port_absent(&L, live, sw));
    CHECK_EQ_INT(pr_port_on(&L, 0, live), iw);
    CHECK_EQ_INT(pr_port_on(&L, 1, live), sw);
    CHECK_EQ_INT(pr_port_live_id(&L, 0), iw);
    CHECK_EQ_INT(pr_port_live_id(&L, 1), sw);
    // The test page: port 1's printer first, then port 2's while port 1's is not there.
    CHECK_EQ_INT(pr_test_target(&L, live), iw);
    live[pr_index(&L, iw)].present = 0;
    CHECK_EQ_INT(pr_test_target(&L, live), sw);
    // One socket's answers never move the other's: port 2 answering again leaves port 1 as it is.
    CHECK_EQ_INT(pr_port_seen_sw(&L, 1, PR_MODEL_SWC2500), sw);
    CHECK_EQ_INT(pr_port_current(&L, 0)->id, iw);
    CHECK_EQ_INT(pr_port_heard(&L, 0), PR_HEARD_IMAGEWRITER);
}

static void test_moved_printer_keeps_its_record(void)
{
    fresh2();
    int iw = seen_iw_on(0, PR_PORT_IW2);
    char uuid[46], name[PR_NAME_MAX];
    memcpy(uuid, pr_get(&L, iw)->uuid, sizeof uuid);
    memcpy(name, pr_get(&L, iw)->name, sizeof name);
    pr_port_up(&L, 0, 1);
    pr_rename(&L, iw, "Kitchen");
    // Unplugged from port 1 (nothing shows itself there) and plugged into port 2: its first
    // answer there is its own record's, at once, with its name, uuid and id.
    pr_port_up(&L, 0, 0);
    CHECK_EQ_INT(pr_port_seen(&L, 1, PR_PORT_IW2), iw);
    CHECK_EQ_INT(L.n, 1);
    CHECK_EQ_INT(pr_get(&L, iw)->port, 1);
    CHECK(strcmp(pr_get(&L, iw)->uuid, uuid) == 0);
    CHECK(strcmp(pr_get(&L, iw)->name, "Kitchen") == 0);
    (void)name;
    CHECK_EQ_INT(pr_port_current(&L, 1)->id, iw);
    // Port 1 forgot it: its answer was the printer that left.
    CHECK(pr_port_current(&L, 0) == NULL);
    CHECK_EQ_INT(pr_port_heard(&L, 0), PR_HEARD_NONE);
    // And back again.
    CHECK_EQ_INT(pr_port_seen(&L, 0, PR_PORT_IW2), iw);
    CHECK_EQ_INT(pr_get(&L, iw)->port, 0);
    CHECK(pr_port_current(&L, 1) == NULL);
    CHECK_EQ_INT(L.n, 1);
}

static void test_second_printer_of_a_model(void)
{
    fresh2();
    int a = seen_iw_on(0, PR_PORT_IW2);
    pr_port_up(&L, 0, 1);
    // Port 1's II is there: port 2's II is another printer, a record of its own on its second
    // answer in a row (R16), named apart.
    CHECK_EQ_INT(pr_port_seen(&L, 1, PR_PORT_IW2), PR_SEEN_AGAIN);
    CHECK_EQ_INT(L.n, 1);
    int b = pr_port_seen(&L, 1, PR_PORT_IW2);
    CHECK(b > 0 && b != a);
    CHECK_EQ_INT(L.n, 2);
    CHECK_EQ_INT(pr_get(&L, b)->port, 1);
    CHECK_EQ_INT(pr_get(&L, b)->model, PR_MODEL_IW2);
    CHECK(strcmp(pr_get(&L, b)->name, "ImageWriter II 2") == 0);
    CHECK(strcmp(pr_get(&L, a)->uuid, pr_get(&L, b)->uuid) != 0);
    CHECK_EQ_INT(pr_get(&L, b)->shared, 1);
    // Each socket keeps its own, however often both answer.
    pr_port_up(&L, 1, 1);
    for (int k = 0; k < 3; k++) {
        CHECK_EQ_INT(pr_port_seen(&L, 0, PR_PORT_IW2), a);
        CHECK_EQ_INT(pr_port_seen(&L, 1, PR_PORT_IW2), b);
    }
    CHECK_EQ_INT(L.n, 2);
    CHECK_EQ_INT(pr_port_current(&L, 0)->id, a);
    CHECK_EQ_INT(pr_port_current(&L, 1)->id, b);
}

static void test_unknown_and_said_other_per_socket(void)
{
    fresh2();
    int iw = seen_iw_on(0, PR_PORT_IW2);
    pr_port_up(&L, 0, 1);
    // A silent printer on port 2 is port 2's Unknown printer; port 1's II stays its own.
    int u = pr_port_seen(&L, 1, PR_PORT_SILENT);
    CHECK(u > 0 && u != iw);
    CHECK_EQ_INT(pr_get(&L, u)->kind, PR_KIND_UNKNOWN);
    CHECK_EQ_INT(pr_get(&L, u)->port, 1);
    CHECK_EQ_INT(notes_of(PR_NOTE_UNKNOWN_PORT), 1);
    CHECK_EQ_INT(pr_port_current(&L, 0)->id, iw);
    // Silence on port 1 is a lost answer there, never port 2's Unknown printer.
    CHECK_EQ_INT(pr_port_seen(&L, 0, PR_PORT_SILENT), iw);
    // The person says port 2's printer is something else: port 2 is its, port 1 is not.
    CHECK_EQ_INT(pr_set_model(&L, u, PR_MODEL_NONE), 0);
    CHECK(pr_port_said_other(&L, 1) != NULL && pr_port_said_other(&L, 0) == NULL);
    pr_live_t live[PR_MAX] = { 0 };
    live_on(live, iw);
    CHECK_EQ_INT(pr_port_say(&L, live, iw), PR_PORT_SAY_OWN);
    CHECK_EQ_INT(pr_port_live_id(&L, 1), u);
    CHECK_EQ_INT(pr_test_target(&L, live), iw);
    // Port 1 may have a Something else of its own beside it, once per socket.
    CHECK_EQ_INT(pr_set_model(&L, iw, PR_MODEL_NONE), 0);
    CHECK(pr_port_said_other(&L, 0) != NULL);
    // A model answering on port 2 twice replaces port 2's Something else, not port 1's.
    int sw = seen_sw_on(1, PR_MODEL_SW2);
    CHECK(sw > 0);
    CHECK(pr_port_said_other(&L, 1) == NULL && pr_port_said_other(&L, 0) != NULL);
}

static void test_original_imagewriter_moves_when_its_socket_is_quiet(void)
{
    fresh2();
    int iw1 = pr_add_port(&L, PR_MODEL_IW1);
    CHECK(iw1 > 0);
    CHECK_EQ_INT(pr_get(&L, iw1)->port, 0);           // port 1's until it answers on one
    // Port 1 shows nothing: a silent line on port 2 is the original ImageWriter, moved.
    CHECK_EQ_INT(pr_port_seen(&L, 1, PR_PORT_SILENT), iw1);
    CHECK_EQ_INT(pr_get(&L, iw1)->port, 1);
    // While it is there on port 2, a silent line on port 1 is not it: port 1's Unknown printer.
    pr_port_up(&L, 1, 1);
    int u = pr_port_seen(&L, 0, PR_PORT_SILENT);
    CHECK(u > 0 && u != iw1);
    CHECK_EQ_INT(pr_get(&L, iw1)->port, 1);
}

static void test_two_sockets_removal_and_model(void)
{
    fresh2();
    int iw = seen_iw_on(0, PR_PORT_IW2), sw = seen_sw_on(1, PR_MODEL_SW2);
    // Removing port 2's record forgets port 2's answer alone (R19).
    CHECK_EQ_INT(pr_remove(&L, sw), 0);
    CHECK_EQ_INT(pr_port_heard(&L, 1), PR_HEARD_NONE);
    CHECK_EQ_INT(pr_port_heard(&L, 0), PR_HEARD_IMAGEWRITER);
    CHECK_EQ_INT(pr_port_current(&L, 0)->id, iw);
    // A model named on port 1's record forgets port 1's answer alone (R10).
    sw = seen_sw_on(1, PR_MODEL_SW2);
    CHECK_EQ_INT(pr_set_model(&L, iw, PR_MODEL_IWLQ), 0);
    CHECK_EQ_INT(pr_port_heard(&L, 0), PR_HEARD_NONE);
    CHECK_EQ_INT(pr_port_heard(&L, 1), PR_HEARD_STYLEWRITER);
    CHECK_EQ_INT(pr_port_current(&L, 1)->id, sw);
}

// A device on a port that answers nothing, beside records for printers that do: the page is
// told which port, and the list is left as it is.
static void test_port_unrecognized(void)
{
    static char buf[8192];
    pr_live_t live[PR_MAX] = { 0 };
    fresh();
    seen_iw(PR_PORT_IW2);
    CHECK(pr_json(&L, live, buf, sizeof buf) > 0);
    CHECK(strstr(buf, "\"port_unrecognized\":[]") != NULL);
    pr_port_unrecognized(&L, 0, 1);
    CHECK(pr_json(&L, live, buf, sizeof buf) > 0);
    CHECK(strstr(buf, "\"port_unrecognized\":[1]") != NULL);
    CHECK_EQ_INT(L.n, 1);
    CHECK_EQ_INT(L.n_notes, 0);
    pr_port_unrecognized(&L, 0, 0);
    CHECK(pr_json(&L, live, buf, sizeof buf) > 0);
    CHECK(strstr(buf, "\"port_unrecognized\":[]") != NULL);
    // An Unknown printer record, or the person's Something else, is that device's row already.
    fresh();
    int u = pr_port_seen(&L, 0, PR_PORT_SILENT);
    pr_port_unrecognized(&L, 0, 1);
    CHECK(pr_json(&L, live, buf, sizeof buf) > 0);
    CHECK(strstr(buf, "\"port_unrecognized\":[]") != NULL);
    CHECK_EQ_INT(pr_set_model(&L, u, PR_MODEL_NONE), 0);
    CHECK(pr_json(&L, live, buf, sizeof buf) > 0);
    CHECK(strstr(buf, "\"port_unrecognized\":[]") != NULL);
    // Two sockets, each its own.
    fresh2();
    seen_iw_on(0, PR_PORT_IW2);
    seen_sw_on(1, PR_MODEL_SW2);
    pr_port_unrecognized(&L, 1, 1);
    CHECK(pr_json(&L, live, buf, sizeof buf) > 0);
    CHECK(strstr(buf, "\"port_unrecognized\":[2]") != NULL);
    pr_port_unrecognized(&L, 0, 1);
    CHECK(pr_json(&L, live, buf, sizeof buf) > 0);
    CHECK(strstr(buf, "\"port_unrecognized\":[1,2]") != NULL);
}

// The model a person picked, for a printer whose reply AirWriter doesn't know. Never one the
// board found, whose printer gave a reply it does.
static void test_port_picked(void)
{
    fresh();
    seen_iw(PR_PORT_IWLQ);
    seen_sw(PR_MODEL_SW2);
    CHECK_EQ_INT(pr_port_picked(&L, 0, PR_MODEL_IWLQ), PR_MODEL_NONE);
    CHECK_EQ_INT(pr_port_picked(&L, 0, PR_MODEL_SW2), PR_MODEL_NONE);
    CHECK_EQ_INT(pr_port_picked(&L, 0, PR_MODEL_NONE), PR_MODEL_NONE);
    fresh();
    CHECK(pr_add_port(&L, PR_MODEL_IWLQ) > 0);
    CHECK_EQ_INT(pr_port_picked(&L, 0, PR_MODEL_IWLQ), PR_MODEL_IWLQ);
    CHECK_EQ_INT(pr_port_picked(&L, 0, PR_MODEL_NONE), PR_MODEL_NONE);     // no StyleWriter
    CHECK(pr_add_port(&L, PR_MODEL_SW1200) > 0);
    CHECK(pr_add_port(&L, PR_MODEL_SWC1500) > 0);
    CHECK_EQ_INT(pr_port_picked(&L, 0, PR_MODEL_SW1200), PR_MODEL_SW1200); // a job's own
    CHECK_EQ_INT(pr_port_picked(&L, 0, PR_MODEL_SW2), PR_MODEL_NONE);
    CHECK_EQ_INT(pr_port_picked(&L, 0, PR_MODEL_NONE), PR_MODEL_SWC1500);  // the newest
    pr_port_seen_sw(&L, 0, PR_MODEL_SW1200);                               // until one is on the port
    CHECK_EQ_INT(pr_port_picked(&L, 0, PR_MODEL_NONE), PR_MODEL_SW1200);
    // Two sockets: not the pick whose printer the other socket holds.
    fresh2();
    CHECK(pr_add_port(&L, PR_MODEL_SW1200) > 0);
    CHECK_EQ_INT(pr_port_picked(&L, 1, PR_MODEL_NONE), PR_MODEL_SW1200);
    pr_port_seen_sw(&L, 0, PR_MODEL_SW1200);
    pr_port_up(&L, 0, 1);
    CHECK_EQ_INT(pr_port_picked(&L, 1, PR_MODEL_NONE), PR_MODEL_NONE);
    CHECK_EQ_INT(pr_port_picked(&L, 0, PR_MODEL_NONE), PR_MODEL_SW1200);
}

static void test_two_sockets_json(void)
{
    static char buf[8192];
    pr_live_t live[PR_MAX] = { 0 };
    // One socket: the page reads what it always did.
    fresh();
    seen_iw_on(0, PR_PORT_IW2);
    CHECK(pr_json(&L, live, buf, sizeof buf) > 0);
    CHECK(!strstr(buf, "\"port\":") && !strstr(buf, "port2_on") && !strstr(buf, "port_unsupported_port"));
    // AirWriter LC: one socket, which its case calls port 1.
    L.port_names = 1;
    CHECK(pr_json(&L, live, buf, sizeof buf) > 0);
    CHECK(strstr(buf, "\"port\":1") && !strstr(buf, "port2_on") &&
          strstr(buf, "\"port_unsupported_port\":0"));
    // ...and an unsupported QuickDraw LaserWriter on it is on port 1 (review of #51).
    pr_port_seen_qd(&L, 0, 0x23);
    pr_port_seen_qd(&L, 0, 0x23);
    CHECK(pr_json(&L, live, buf, sizeof buf) > 0);
    CHECK(strstr(buf, "\"port_unsupported_port\":1") != NULL);
    // Two: each record's port, port 2's printer, and which port an unsupported LaserWriter is on.
    fresh2();
    int iw = seen_iw_on(0, PR_PORT_IW2), sw = seen_sw_on(1, PR_MODEL_SW2);
    live_on(live, iw);
    live_on(live, sw);
    CHECK(pr_at_seen(&L, PR_WHERE_CABLE, P("LW"), P("LaserWriter"), 0) > 0);
    L.lt_port = 2;
    pr_port_seen_qd(&L, 1, 0x23);
    pr_port_seen_qd(&L, 1, 0x23);
    CHECK(pr_json(&L, live, buf, sizeof buf) > 0);
    char want[64];
    snprintf(want, sizeof want, "\"id\":%d,", iw);
    const char *a = strstr(buf, want);
    CHECK(a && strstr(a, "\"port\":1") && strstr(a, "\"port\":1") < strstr(a, "}"));
    snprintf(want, sizeof want, "\"id\":%d,", sw);
    const char *b = strstr(buf, want);
    CHECK(b && strstr(b, "\"port\":2") && strstr(b, "\"port\":2") < strstr(b, "}"));
    CHECK(strstr(buf, "\"where\":\"cable\"") && strstr(strstr(buf, "\"where\":\"cable\""), "\"port\":2"));
    snprintf(want, sizeof want, "\"port_on\":%d,\"port2_on\":%d", iw, sw);
    CHECK(strstr(buf, want) != NULL);
    CHECK(strstr(buf, "\"port_unsupported_port\":2") != NULL);
}

static void test_one_socket_reads_no_port_byte(void)
{
    // Rev A: a record's port byte, whatever it holds, never moves it off the one socket.
    fresh();
    int iw = seen_iw_on(0, PR_PORT_IW2);
    pr_get(&L, iw)->port = 1;
    CHECK_EQ_INT(pr_port_current(&L, 0)->id, iw);
    CHECK_EQ_INT(pr_port_seen(&L, 0, PR_PORT_IW2), iw);
    CHECK_EQ_INT(pr_get(&L, iw)->port, 1);            // and the core never writes it there
    CHECK_EQ_INT(L.n, 1);
    // A stored list keeps a record's socket, and reads a byte out of range as port 1.
    fresh2();
    iw = seen_iw_on(1, PR_PORT_IW2);
    static uint8_t blob[4096];
    size_t n = pr_save(&L, blob, sizeof blob);
    CHECK(n > 0);
    pr_list_t M2;
    pr_init(&M2, MAC, 1);
    M2.n_ports = 2;
    CHECK_EQ_INT(pr_load(&M2, blob, n), 0);
    CHECK_EQ_INT(pr_get(&M2, iw)->port, 1);
    CHECK_EQ_INT(pr_port_current(&M2, 1)->id, iw);
    pr_get(&L, iw)->port = 7;
    n = pr_save(&L, blob, sizeof blob);
    CHECK_EQ_INT(pr_load(&M2, blob, n), 0);
    CHECK_EQ_INT(pr_get(&M2, iw)->port, 0);
}

// ------------------------------------------------------------- W-1193: the adapter's offers

// What link `cable_port` offers through the adapter: how many, and into ids/obj/type.
static int swa_on(int cable_port, uint8_t ids[PR_SWA_MAX], uint8_t obj[PR_SWA_MAX][33],
                  uint8_t type[PR_SWA_MAX][33])
{
    int n = pr_offers_swa(&L, cable_port, ids);
    for (int k = 0; k < n; k++) CHECK(pr_offer_swa_as(&L, ids[k], cable_port, obj[k], type[k]));
    return n;
}

static void test_swa_offers_by_model_and_type(void)
{
    uint8_t ids[PR_SWA_MAX], obj[PR_SWA_MAX][33], type[PR_SWA_MAX][33];
    static const struct { pr_model_t m; const char *type; } M[] = {
        { PR_MODEL_SW1, "StyleWriter1200AT" }, { PR_MODEL_SW2, "StyleWriter1200AT" },
        { PR_MODEL_SW1200, "StyleWriter1200AT" }, { PR_MODEL_SWC1500, "StyleWriter1200AT" },
        { PR_MODEL_SWC2200, "ColorStyleWriter2400AT" }, { PR_MODEL_SWC2400, "ColorStyleWriter2400AT" },
        { PR_MODEL_SWC2500, "ColorStyleWriter2400AT" },
    };
    for (size_t i = 0; i < sizeof M / sizeof M[0]; i++) {
        fresh();
        int sw = seen_sw(M[i].m);
        CHECK(sw > 0);
        CHECK_EQ_INT(swa_on(0, ids, obj, type), 1);
        CHECK_EQ_INT(ids[0], sw);
        CHECK_EQ_MEM(type[0], P(M[i].type), 1 + strlen(M[i].type));
        CHECK_EQ_MEM(obj[0], P(pr_model_name(M[i].m)), 1 + strlen(pr_model_name(M[i].m)));
        CHECK(!strcmp(pr_swa_type(M[i].m), M[i].type));
        // On every link alike, rev A's cable (port 2 there) too; and it is no PAP offer.
        CHECK_EQ_INT(pr_offers_swa(&L, 2, ids), 1);
        int pap[8];
        CHECK_EQ_INT(pr_offers(&L, PR_WHERE_TUNNEL, pap, 8), 0);
    }
    CHECK(pr_swa_type(PR_MODEL_IW2) == NULL);
    CHECK(pr_swa_type(PR_MODEL_NONE) == NULL);

    // Under the name the page gives it, whatever the model; a name too long for NBP is cut.
    fresh();
    int sw = seen_sw(PR_MODEL_SWC2500);
    pr_rename(&L, sw, "Inkwell");
    CHECK_EQ_INT(swa_on(0, ids, obj, type), 1);
    CHECK_EQ_MEM(obj[0], P("Inkwell"), 8);
    // Not an id of the list, or a record not offered: nothing.
    CHECK_EQ_INT(pr_offer_swa_as(&L, 99, 0, obj[0], type[0]), 0);
    CHECK_EQ_INT(obj[0][0], 0);
    // Beside an ImageWriter record whose printer is not the one on the port: both lists.
    int iw = pr_add_port(&L, PR_MODEL_IW2);
    CHECK(iw > 0);
    int pap[8];
    CHECK_EQ_INT(pr_offers(&L, PR_WHERE_TUNNEL, pap, 8), 1);
    CHECK_EQ_INT(pap[0], iw);
    CHECK_EQ_INT(pr_offers_swa(&L, 0, ids), 1);
    CHECK_EQ_INT(ids[0], sw);
    pr_live_t live[PR_MAX];
    memset(live, 0, sizeof live);
    static char js[4096];
    CHECK(pr_json(&L, live, js, sizeof js) > 0);
    CHECK(strstr(js, "\"chooser\":[\"Inkwell\",\"ImageWriter II\"]") != NULL);
}

// Review focus 4: a StyleWriter record whose printer is not the one on its port now, or
// whose port is not a printer's, is offered to no Mac.
static void test_swa_not_offered(void)
{
    uint8_t ids[PR_SWA_MAX];
    pr_live_t live[PR_MAX];
    memset(live, 0, sizeof live);
    static char js[4096];
    // Not shared over AirPrint: not offered; shared again, offered.
    fresh();
    int sw = seen_sw(PR_MODEL_SWC2500);
    CHECK_EQ_INT(pr_offers_swa(&L, 0, ids), 1);
    pr_set_shared(&L, sw, 0);
    CHECK_EQ_INT(pr_offers_swa(&L, 0, ids), 0);
    CHECK(pr_json(&L, live, js, sizeof js) > 0);
    CHECK(strstr(js, "\"chooser\":[]") != NULL);
    pr_set_shared(&L, sw, 1);
    CHECK_EQ_INT(pr_offers_swa(&L, 0, ids), 1);
    CHECK(pr_json(&L, live, js, sizeof js) > 0);
    CHECK(strstr(js, "\"chooser\":[\"Color StyleWriter 2500\"]") != NULL);

    // An ImageWriter plugged in its place: the port is the ImageWriter's, the StyleWriter's
    // name goes, and comes back when the StyleWriter answers again.
    int iw = seen_iw(PR_PORT_IW2);
    CHECK(iw > 0 && pr_port_current(&L, 0) == pr_get(&L, iw));
    CHECK_EQ_INT(pr_offers_swa(&L, 0, ids), 0);
    uint8_t o[33], t[33];
    CHECK_EQ_INT(pr_offer_swa_as(&L, sw, 0, o, t), 0);
    CHECK(pr_json(&L, live, js, sizeof js) > 0);
    CHECK(strstr(js, "\"chooser\":[\"ImageWriter II\"]") != NULL);
    CHECK_EQ_INT(pr_port_seen_sw(&L, 0, PR_MODEL_SWC2500), sw);
    CHECK_EQ_INT(pr_offers_swa(&L, 0, ids), 1);
    CHECK_EQ_INT(ids[0], sw);
    // Another StyleWriter in its place: that one's record is offered, not this.
    int sw2 = seen_sw(PR_MODEL_SW2);
    CHECK(sw2 > 0 && sw2 != sw);
    CHECK_EQ_INT(pr_offers_swa(&L, 0, ids), 1);
    CHECK_EQ_INT(ids[0], sw2);

    // The person said Something else is on the port: nothing of the port's is offered.
    fresh();
    sw = seen_sw(PR_MODEL_SWC2500);
    int other = pr_add_port(&L, PR_MODEL_IW2);
    CHECK(other > 0);
    CHECK_EQ_INT(pr_set_model(&L, other, PR_MODEL_NONE), 0);
    CHECK(pr_port_said_other(&L, 0) != NULL);
    CHECK(pr_port_current(&L, 0) == pr_get(&L, sw));      // the last to answer, all the same
    CHECK_EQ_INT(pr_offers_swa(&L, 0, ids), 0);

    // Its socket does LocalTalk (rev 2026.11): not offered on any link, by any of the ways
    // the list knows it. The other socket's StyleWriter still is.
    fresh2();
    int a = seen_sw_on(0, PR_MODEL_SWC2500), b = seen_sw_on(1, PR_MODEL_SW2);
    CHECK(a > 0 && b > 0 && a != b);
    CHECK_EQ_INT(pr_offers_swa(&L, 0, ids), 2);
    L.lt_port = 2;                                        // port 2 went to LocalTalk
    CHECK_EQ_INT(pr_offers_swa(&L, 0, ids), 1);
    CHECK_EQ_INT(ids[0], a);
    CHECK_EQ_INT(pr_offers_swa(&L, 2, ids), 1);           // on that cable too
    CHECK_EQ_INT(ids[0], a);
    L.lt_port = 0;
    L.lt_socks = 1 << 1;
    CHECK_EQ_INT(pr_offers_swa(&L, 0, ids), 1);
    CHECK_EQ_INT(ids[0], a);
    L.lt_socks = 0;                                       // the list not told yet: the cable asking is
    CHECK_EQ_INT(pr_offers_swa(&L, 2, ids), 1);           // port 2's, so port 2 holds no printer
    CHECK_EQ_INT(ids[0], a);
    CHECK_EQ_INT(pr_offers_swa(&L, 1, ids), 1);
    CHECK_EQ_INT(ids[0], b);
    L.lt_socks = 3;                                       // LocalTalk on both: none
    L.lt_port = 1;
    CHECK_EQ_INT(pr_offers_swa(&L, 0, ids), 0);
    CHECK_EQ_INT(pr_offers_swa(&L, 1, ids), 0);
    CHECK(pr_json(&L, live, js, sizeof js) > 0);
    CHECK(strstr(js, "\"chooser\":[]") != NULL);
    // Rev A: its AppleTalk port is port 2 and its one printer socket is never LocalTalk's.
    fresh();
    sw = seen_sw(PR_MODEL_SWC2500);
    L.lt_port = 2;
    L.lt_socks = 1 << 1;
    CHECK_EQ_INT(pr_offers_swa(&L, 2, ids), 1);
    CHECK_EQ_INT(pr_offers_swa(&L, 0, ids), 1);
}

static void test_swa_two_stylewriters(void)
{
    uint8_t ids[PR_SWA_MAX], obj[PR_SWA_MAX][33], type[PR_SWA_MAX][33];
    // One on each socket, of different drivers: both, oldest first, each by its type.
    fresh2();
    int a = seen_sw_on(1, PR_MODEL_SW2), b = seen_sw_on(0, PR_MODEL_SWC2500);
    CHECK_EQ_INT(swa_on(0, ids, obj, type), 2);
    CHECK_EQ_INT(ids[0], a);
    CHECK_EQ_INT(ids[1], b);
    CHECK_EQ_MEM(obj[0], P("StyleWriter II"), 15);
    CHECK_EQ_MEM(type[0], P("StyleWriter1200AT"), 18);
    CHECK_EQ_MEM(obj[1], P("Color StyleWriter 2500"), 23);
    CHECK_EQ_MEM(type[1], P("ColorStyleWriter2400AT"), 23);
    // One name on both, but two types: the Chooser shows each under its own driver, no number.
    pr_rename(&L, a, "Ink");
    snprintf(pr_get(&L, b)->name, PR_NAME_MAX, "Ink");
    CHECK_EQ_INT(swa_on(0, ids, obj, type), 2);
    CHECK_EQ_MEM(obj[0], P("Ink"), 4);
    CHECK_EQ_MEM(obj[1], P("Ink"), 4);
    // A socket's older records, whose printers are not on it now, take no place.
    int c = seen_sw_on(1, PR_MODEL_SW1200);
    CHECK(c > 0 && c != a);
    CHECK_EQ_INT(swa_on(0, ids, obj, type), 2);
    CHECK_EQ_INT(ids[0], b);
    CHECK_EQ_INT(ids[1], c);

    // Two of one model and one name: the second, the younger record, gets " 2".
    fresh2();
    a = seen_sw_on(0, PR_MODEL_SWC2500);
    pr_port_up(&L, 0, 1);                                 // it is still there
    b = seen_sw_on(1, PR_MODEL_SWC2400);
    CHECK(a > 0 && b > 0 && a != b);
    snprintf(pr_get(&L, a)->name, PR_NAME_MAX, "Inkwell");
    snprintf(pr_get(&L, b)->name, PR_NAME_MAX, "inkwell");   // NBP folds case
    CHECK_EQ_INT(swa_on(0, ids, obj, type), 2);
    CHECK_EQ_INT(ids[0], a);
    CHECK_EQ_MEM(obj[0], P("Inkwell"), 8);
    CHECK_EQ_MEM(obj[1], P("inkwell 2"), 10);
    CHECK_EQ_MEM(type[0], type[1], 23);
    pr_live_t live[PR_MAX];
    memset(live, 0, sizeof live);
    static char js[4096];
    CHECK(pr_json(&L, live, js, sizeof js) > 0);
    CHECK(strstr(js, "\"chooser\":[\"Inkwell\",\"inkwell 2\"]") != NULL);
    // Alone on a link (the first one's socket is that cable's), the second keeps its name.
    CHECK_EQ_INT(swa_on(1, ids, obj, type), 1);
    CHECK_EQ_INT(ids[0], b);
    CHECK_EQ_MEM(obj[0], P("inkwell"), 8);
    // A name of 32: cut to make room for the number.
    snprintf(pr_get(&L, a)->name, PR_NAME_MAX, "12345678901234567890123456789012");
    snprintf(pr_get(&L, b)->name, PR_NAME_MAX, "12345678901234567890123456789012");
    CHECK_EQ_INT(swa_on(0, ids, obj, type), 2);
    CHECK_EQ_INT(obj[0][0], 32);
    CHECK_EQ_MEM(obj[1], P("123456789012345678901234567890 2"), 33);
}

// W-1301: the port's QuickDraw LaserWriters, for Apple's LaserWriter 300 driver: every model
// under that driver's one type, on the terms a StyleWriter is offered on, and in its own list.
static void test_lws_offers(void)
{
    static const struct { uint8_t engine; pr_model_t m; } M[] = {
        { 0x29, PR_MODEL_PLW300 }, { 0x0D, PR_MODEL_PLWLS }, { 0x31, PR_MODEL_SEL300 },
    };
    uint8_t ids[PR_SWA_MAX], obj[33], type[33];
    pr_live_t live[PR_MAX];
    memset(live, 0, sizeof live);
    static char js[4096];
    for (size_t i = 0; i < sizeof M / sizeof M[0]; i++) {
        fresh();
        int qd = seen_qd(M[i].engine);
        CHECK(qd > 0);
        CHECK_EQ_INT(pr_offers_lws(&L, 0, ids), 1);
        CHECK_EQ_INT(ids[0], qd);
        CHECK_EQ_INT(pr_offers_swa(&L, 0, ids), 0);
        CHECK_EQ_INT(pr_offer_swa_as(&L, qd, 0, obj, type), 0);
        CHECK_EQ_INT(pr_offer_lws_as(&L, qd, 0, obj, type), 1);
        CHECK_EQ_MEM(type, P("LWSelect300"), 12);
        CHECK_EQ_MEM(obj, P(pr_model_name(M[i].m)), 1 + strlen(pr_model_name(M[i].m)));
        CHECK(pr_json(&L, live, js, sizeof js) > 0);
        char want[64];
        snprintf(want, sizeof want, "\"chooser\":[\"%s\"]", pr_model_name(M[i].m));
        CHECK(strstr(js, want) != NULL);
        // Not on the cable its own socket is, nor unshared, nor with another printer in its place.
        CHECK_EQ_INT(pr_offers_lws(&L, 1, ids), 0);
        pr_set_shared(&L, qd, 0);
        CHECK_EQ_INT(pr_offers_lws(&L, 0, ids), 0);
        pr_set_shared(&L, qd, 1);
        CHECK_EQ_INT(pr_offers_lws(&L, 0, ids), 1);
        CHECK(seen_sw(PR_MODEL_SWC2500) > 0);
        CHECK_EQ_INT(pr_offers_lws(&L, 0, ids), 0);
        CHECK_EQ_INT(pr_offers_swa(&L, 0, ids), 1);
        CHECK_EQ_INT(pr_offer_lws_as(&L, qd, 0, obj, type), 0);
    }
}

int main(void)
{
    test_icons();
    test_qd_fault();
    test_at_renamed();
    test_at_renamed_named();
    test_at_not_renamed();
    test_seen_save_load();
    test_add_port();
    test_defaults();
    test_post();
    test_port_identified();
    test_port_silent();
    test_port_two_records();
    test_twice_seen();
    test_add_port_adds();
    test_unknown_goes();
    test_something_else_replaced();
    test_port_uuid_per_model();
    test_port_nothing();
    test_at_laserwriter();
    test_at_no_answer();
    test_at_imagewriter();
    test_at_imagewriter_from_before();
    test_link_preference();
    test_skip_airwriter();
    test_cap();
    test_store_parts();
    test_json_full();
    test_names_unique();
    test_macroman_name();
    test_remove();
    test_two_cables();
    test_offer_names();
    test_offers();
    test_box_state();
    test_migrate();
    test_migrate_port_off();
    test_save_load();
    test_load_garbage();
    test_load_newer();
    test_json();
    test_start_page_kept();
    test_sw_models();
    test_sw_port_found();
    test_sw_found();
    test_pending_forgotten();
    test_sw_set_model();
    test_sw_add_port();
    test_sw_clean();
    test_sw_apple_screen();
    test_dark();
    test_sw_json();
    test_sw_fault();
    test_sw_cleaning();
    test_family_of_kind();
    test_qd_new_record_needs_two_answers();
    test_qd_to_bluenoise();
    test_sw_to_bluenoise();
    test_qd_known_record_at_once();
    test_qd_unsupported_named_not_shared();
    test_qd_ls_record();
    test_qd_select_record();
    test_qd_uuid_family_3();
    test_qd_blob_v4();
    test_qd_apple_screen_allowed();
    test_qd_takes_port_from_imagewriter();
    test_qd_not_addable_by_hand();
    test_qd_icon_served();
    test_sw_test_target();
    test_sw_offers();
    test_sw_box_state();
    test_sw_blob();
    test_sw_blob_stamp();
    test_one_port_unchanged();
    test_blob_v3();
    test_load_drops_changed();
    test_job_gate();
    test_offers_one_iw();
    test_port_absent();
    test_test_target_current();
    test_json_ports();
    test_test_target_said_other();
    test_set_model_keeps_current();
    test_path_moves_on_removal();
    test_port_say();
    test_chooser_name();
    test_two_sockets_two_printers();
    test_moved_printer_keeps_its_record();
    test_second_printer_of_a_model();
    test_unknown_and_said_other_per_socket();
    test_original_imagewriter_moves_when_its_socket_is_quiet();
    test_two_sockets_removal_and_model();
    test_port_unrecognized();
    test_port_picked();
    test_two_sockets_json();
    test_one_socket_reads_no_port_byte();
    test_swa_offers_by_model_and_type();
    test_swa_not_offered();
    test_lws_offers();
    test_swa_two_stylewriters();
    TEST_END;
}
