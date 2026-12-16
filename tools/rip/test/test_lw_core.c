// SPDX-License-Identifier: GPL-3.0-or-later
//
// The AppleTalk printers' policy (W-1082, W-1088): when the board looks for
// printers, which it tells the printer list about, asks each its status,
// runs the query job, and what the phone is told, with a fake clock.
#include "test_util.h"
#include "lw_core.h"

static lt_route_t route(uint8_t node) { lt_route_t r = { { 0, node, 0x85 }, node, 0 }; return r; }

static void found_t(lwc_t *c, const char *name, const char *type, uint8_t link, uint8_t node,
                    uint64_t now)
{
    nbp_tuple_t t = { .addr = { 0, node, 0x85 } };
    nbp_name(t.obj, name);
    nbp_name(t.type, type);
    t.zone[0] = 1; t.zone[1] = '*';
    lt_route_t r = route(node);
    lwc_found(c, &t, link, &r, now);
}

static void found(lwc_t *c, const char *name, uint8_t link, uint8_t node, uint64_t now)
{
    found_t(c, name, "LaserWriter", link, node, now);
}

static void status(lwc_t *c, int ti, const char *s, uint64_t now)
{
    uint8_t p[81];
    p[0] = (uint8_t)strlen(s);
    memcpy(p + 1, s, p[0]);
    lwc_status(c, ti, p, now);
}

static lwc_target_in_t target(uint8_t id, const char *name, uint8_t kind)
{
    lwc_target_in_t t = { .id = id, .kind = kind };
    nbp_name(t.name, name);
    return t;
}

// Lookups at boot and every 30 s for 5 minutes, then every 5 minutes; "Look
// for printers" starts the 30 s run again.
static void test_cadence(void)
{
    static lwc_t c;
    lwc_init(&c, 0);
    uint64_t looks[64];
    int n = 0;
    for (uint64_t t = 0; t <= 1200000 && n < 64; t += 1000)
        if (lwc_tick(&c, t).look) looks[n++] = t;
    static const uint64_t want[] = { 0, 30000, 60000, 90000, 120000, 150000, 180000, 210000,
                                     240000, 270000, 300000, 600000, 900000, 1200000 };
    CHECK_EQ_INT(n, (int)(sizeof want / sizeof want[0]));
    for (int i = 0; i < n && i < (int)(sizeof want / sizeof want[0]); i++)
        CHECK_EQ_INT((long)looks[i], (long)want[i]);
    lwc_look_now(&c, 1250000);
    CHECK(lwc_tick(&c, 1250000).look);
    CHECK(!lwc_tick(&c, 1270000).look);
    CHECK(lwc_tick(&c, 1280000).look);
}

// What was heard is told to the printer list once, a second after it was
// first heard, unless it came from another AirWriter.
static void test_tell(void)
{
    static lwc_t c;
    lwc_init(&c, 0);
    found(&c, "LaserWriter II NT", LW_LINK_TUNNEL, 30, 100);
    found_t(&c, "Den ImageWriter", "ImageWriter", LW_LINK_CABLE, 12, 200);
    found_t(&c, "imagewriter-2434", "AirWriter", LW_LINK_RADIO, 50, 300);
    found(&c, "Office", LW_LINK_RADIO, 50, 400);          // relayed by that AirWriter
    CHECK_EQ_INT(lwc_tick(&c, 500).tell, LWC_NONE);        // too soon
    int told[LW_HEARD_MAX] = { 0 }, n = 0;
    for (uint64_t t = 1100; t < 3000; t += 100) {
        uint8_t i = lwc_tick(&c, t).tell;
        if (i != LWC_NONE) { told[n++] = i; CHECK(c.heard[i].told); }
    }
    CHECK_EQ_INT(n, 2);
    int lw = 0, iw = 0;
    for (int k = 0; k < n; k++) {
        const lw_heard_t *h = &c.heard[told[k]];
        lw |= h->kind == LWC_KIND_LW && h->link == LW_LINK_TUNNEL;
        iw |= h->kind == LWC_KIND_IW && h->link == LW_LINK_CABLE;
    }
    CHECK(lw && iw);
    // Heard again: not told again.
    found(&c, "LaserWriter II NT", LW_LINK_TUNNEL, 30, 5000);
    for (uint64_t t = 6100; t < 7000; t += 100) CHECK_EQ_INT(lwc_tick(&c, t).tell, LWC_NONE);
}

// A target heard on two links rides the cable's; its first answer wants the
// query; status every 5 s, 2 s while printing; the phone's view.
static void test_one(void)
{
    static lwc_t c;
    lwc_init(&c, 0);
    lwc_target_in_t in = target(2, "LaserWriter II NT", LWC_KIND_LW);
    lwc_targets(&c, &in, 1, 0);
    int ti = lwc_target(&c, 2);
    CHECK(ti >= 0);
    lwc_view_t v = lwc_view(&c, ti, 0);
    CHECK(!v.online);
    CHECK_EQ_INT(v.ipp_state, LWC_STOPPED);
    CHECK(!strcmp(v.reason, "offline-report"));

    found(&c, "LaserWriter II NT", LW_LINK_TUNNEL, 30, 100100);
    found(&c, "LaserWriter II NT", LW_LINK_CABLE, 12, 100200);
    v = lwc_view(&c, ti, 100200);
    CHECK(v.online);
    CHECK(v.idx >= 0 && c.heard[v.idx].link == LW_LINK_CABLE && c.heard[v.idx].route.addr.node == 12);
    lwc_want_t w = lwc_tick(&c, 100400);
    CHECK_EQ_INT(w.query_ti, ti);                      // back after boot: asked again
    CHECK_EQ_INT(lwc_tick(&c, 100500).query_ti, LWC_NONE);
    lwc_queried(&c, ti, 1, 101000);

    w = lwc_tick(&c, 105500);
    CHECK_EQ_INT(w.status_ti, ti);
    status(&c, ti, "status: idle", 105510);
    CHECK_EQ_INT(lwc_tick(&c, 108000).status_ti, LWC_NONE);
    CHECK_EQ_INT(lwc_tick(&c, 110600).status_ti, ti);
    status(&c, ti, "status: idle", 110610);
    v = lwc_view(&c, ti, 110610);
    CHECK_EQ_INT(v.ipp_state, LWC_IDLE);
    CHECK(!strcmp(v.reason, "none"));
    lwc_job(&c, ti, 1);
    CHECK_EQ_INT(lwc_tick(&c, 112700).status_ti, ti);
    status(&c, ti, "job: Letter; status: busy; source: AppleTalk", 112710);
    v = lwc_view(&c, ti, 112710);
    CHECK_EQ_INT(v.ipp_state, LWC_PROCESSING);
    CHECK(v.busy);

    status(&c, ti, "status: PrinterError: out of paper", 113000);
    v = lwc_view(&c, ti, 113000);
    CHECK_EQ_INT(v.ipp_state, LWC_STOPPED);
    CHECK(!strcmp(v.reason, "media-empty-error"));
    CHECK(!strcmp(v.message, "status: PrinterError: out of paper"));
    lwc_job(&c, ti, 0);
    status(&c, ti, "status: idle", 114000);
    CHECK_EQ_INT(lwc_view(&c, ti, 114000).ipp_state, LWC_IDLE);

    // Review I3: a warning with the printer idle; warming up keeps it processing.
    status(&c, ti, "status: PrinterError: toner low", 114100);
    v = lwc_view(&c, ti, 114100);
    CHECK_EQ_INT(v.ipp_state, LWC_IDLE);
    CHECK(!strcmp(v.reason, "toner-low-warning"));
    CHECK(!strcmp(v.message, "status: PrinterError: toner low"));
    status(&c, ti, "status: warming up", 114200);
    v = lwc_view(&c, ti, 114200);
    CHECK_EQ_INT(v.ipp_state, LWC_PROCESSING);

    // Review I4: a classic Mac's job name (MacRoman) comes out UTF-8.
    status(&c, ti, "job: Wells\xd5s Letter; status: busy; source: AppleTalk", 114300);
    CHECK(strstr(lwc_view(&c, ti, 114300).message, "Wells\xe2\x80\x99s Letter") != NULL);
    status(&c, ti, "status: idle", 114400);

    // Silent for 30 s: offline. Back: the query again.
    uint64_t t = 114400;
    for (; t < 144500; t += 500) lwc_tick(&c, t);
    v = lwc_view(&c, ti, t);
    CHECK(!v.online);
    CHECK(!strcmp(v.reason, "offline-report"));
    found(&c, "LaserWriter II NT", LW_LINK_CABLE, 12, t + 10);
    CHECK(lwc_view(&c, ti, t + 10).online);
    CHECK_EQ_INT(lwc_tick(&c, t + 20).query_ti, ti);

    // Set again with the same id and name: its state stays.
    lwc_targets(&c, &in, 1, t + 30);
    CHECK(lwc_view(&c, lwc_target(&c, 2), t + 30).online);
    // Gone from the list: no target.
    lwc_targets(&c, NULL, 0, t + 40);
    CHECK_EQ_INT(lwc_target(&c, 2), -1);
}

// A query that fails is tried again at +60 s and +120 s, then every 5 minutes.
static void test_query_retry(void)
{
    static lwc_t c;
    lwc_init(&c, 0);
    lwc_target_in_t in = target(3, "Office", LWC_KIND_LW);
    lwc_targets(&c, &in, 1, 0);
    int ti = lwc_target(&c, 3);
    uint64_t asked[8];
    int n = 0;
    for (uint64_t t = 1000; t <= 800000 && n < 8; t += 500) {
        if (t % 20000 == 1000) found(&c, "Office", LW_LINK_TUNNEL, 30, t);   // keeps answering
        if (lwc_tick(&c, t).query_ti == ti) {
            asked[n++] = t;
            lwc_queried(&c, ti, 0, t + 400);
        }
    }
    CHECK(n >= 5);
    CHECK_EQ_INT((long)asked[0], 1000);
    CHECK(asked[1] >= 61400 && asked[1] < 62000);
    CHECK(asked[2] >= 121800 && asked[2] < 123000);
    CHECK(asked[3] >= 422000 && asked[3] < 424000);    // three failed: every 5 minutes
    // An ImageWriter on AppleTalk is never queried: its type says what it is.
    lwc_init(&c, 0);
    in = target(4, "Den ImageWriter", LWC_KIND_IW);
    lwc_targets(&c, &in, 1, 0);
    found_t(&c, "Den ImageWriter", "ImageWriter", LW_LINK_CABLE, 12, 1000);
    for (uint64_t t = 1000; t < 70000; t += 500) CHECK_EQ_INT(lwc_tick(&c, t).query_ti, LWC_NONE);
}

// Two printers asked their status in turn, each every 5 s; a job's every 2 s.
static void test_two_lw_status(void)
{
    static lwc_t c;
    lwc_init(&c, 0);
    lwc_target_in_t in[2] = { target(2, "A", LWC_KIND_LW), target(5, "B", LWC_KIND_LW) };
    lwc_targets(&c, in, 2, 0);
    int a = lwc_target(&c, 2), b = lwc_target(&c, 5);
    found(&c, "A", LW_LINK_TUNNEL, 30, 0);
    found(&c, "B", LW_LINK_TUNNEL, 31, 0);
    int na = 0, nb = 0, last = -1, alternated = 1;
    for (uint64_t t = 100; t <= 30000; t += 100) {
        lwc_want_t w = lwc_tick(&c, t);
        if (w.query_ti != LWC_NONE) lwc_queried(&c, w.query_ti, 1, t);
        if (w.status_ti == LWC_NONE) continue;
        if (w.status_ti == last) alternated = 0;
        last = w.status_ti;
        na += w.status_ti == a;
        nb += w.status_ti == b;
        status(&c, w.status_ti, "status: idle", t + 10);
    }
    CHECK(alternated);
    CHECK(na >= 5 && na <= 6 && nb >= 5 && nb <= 6);
    lwc_job(&c, a, 1);
    na = nb = 0;
    for (uint64_t t = 30100; t <= 50000; t += 100) {
        lwc_want_t w = lwc_tick(&c, t);
        if (w.status_ti == LWC_NONE) continue;
        na += w.status_ti == a;
        nb += w.status_ti == b;
        status(&c, w.status_ti, "status: busy", t + 10);
    }
    CHECK(na >= 9 && na <= 11);
    CHECK(nb >= 3 && nb <= 5);
}

// The heard list: full, the quietest goes; ten minutes unheard, forgotten.
static void test_heard_list(void)
{
    static lwc_t c;
    lwc_init(&c, 0);
    char name[16];
    for (int i = 0; i < LW_HEARD_MAX; i++) {
        snprintf(name, sizeof name, "LW %d", i);
        found(&c, name, LW_LINK_RADIO, (uint8_t)(10 + i), 1000 + (uint64_t)i * 10);
    }
    found(&c, "LW 0", LW_LINK_RADIO, 10, 2000);           // LW 1 is now the quietest
    found(&c, "LW 99", LW_LINK_RADIO, 99, 2100);
    int have1 = 0, have99 = 0;
    for (int i = 0; i < LW_HEARD_MAX; i++) {
        if (!c.heard[i].used) continue;
        if (c.heard[i].name[0] == 4 && !memcmp(c.heard[i].name + 1, "LW 1", 4)) have1 = 1;
        if (c.heard[i].name[0] == 5 && !memcmp(c.heard[i].name + 1, "LW 99", 5)) have99 = 1;
    }
    CHECK(!have1 && have99);
    lwc_tick(&c, 2100 + LW_FORGET_MS + 1000);
    int n = 0;
    for (int i = 0; i < LW_HEARD_MAX; i++) n += c.heard[i].used;
    CHECK_EQ_INT(n, 0);
}

static void name_check_at(lwc_t *c, const char *name, const char *type, uint8_t link,
                          uint8_t node, uint64_t now)
{
    nbp_tuple_t t = { .addr = { 0, node, 2 } };
    nbp_name(t.obj, name);
    nbp_name(t.type, type);
    t.zone[0] = 1; t.zone[1] = '*';
    lwc_name_check(c, &t, link, now);
}

static void name_check(lwc_t *c, const char *name, const char *type, uint8_t link, uint64_t now)
{
    name_check_at(c, name, type, link, 233, now);
}

// When the next look is due from `from`, ticking every 100 ms up to `to`, or 0.
static uint64_t next_look(lwc_t *c, uint64_t from, uint64_t to)
{
    for (uint64_t s = from; s <= to; s += 100)
        if (lwc_tick(c, s).look) return s;
    return 0;
}

// W-1098: a printer switched on checks no one has its name, looking it up by
// name a few times about 2 s apart (the NTR on 2026-10-24: five). One look
// follows a moment after the last check, then the 5-minute ones as before.
static void test_name_check(void)
{
    static lwc_t c;
    lwc_init(&c, 0);
    for (uint64_t s = 0; s <= 310000; s += 1000) lwc_tick(&c, s);   // past the start's run
    uint64_t look = 0;
    for (uint64_t s = 320000; s < 340000; s += 100) {
        if (s <= 328000 && !((s - 320000) % 2000))
            name_check(&c, "Personal LaserWriter NTR", "LaserWriter", LW_LINK_CABLE, s);
        if (lwc_tick(&c, s).look) { CHECK_EQ_INT((long)look, 0); look = s; }
    }
    CHECK_EQ_INT((long)look, 328000 + LW_CHECK_SETTLE_MS);
    CHECK_EQ_INT((long)next_look(&c, 340000, 1000000), (long)(look + LW_LOOK_SLOW_MS));

    // An ImageWriter's check too, on any link.
    uint64_t t = look + LW_LOOK_SLOW_MS + 1000;
    name_check(&c, "Den ImageWriter", "ImageWriter", LW_LINK_ZONE, t);
    CHECK_EQ_INT((long)next_look(&c, t, t + 10000), (long)(t + LW_CHECK_SETTLE_MS));

    // Not one: a Chooser's =:LaserWriter@*, a Mac's own name, or a printer
    // heard lately on that link (a Mac about to print to it looks it up).
    t += 20000;
    name_check(&c, "=", "LaserWriter", LW_LINK_CABLE, t);
    name_check(&c, "SE30", "Workstation", LW_LINK_CABLE, t);
    found(&c, "LaserWriter II NT", LW_LINK_CABLE, 12, t);
    name_check(&c, "LaserWriter II NT", "LaserWriter", LW_LINK_CABLE, t + 500);
    CHECK_EQ_INT((long)next_look(&c, t, t + 10000), 0);

    // Quiet since, or heard on another link: it is coming up.
    t += LW_GONE_MS + 1000;
    name_check(&c, "LaserWriter II NT", "LaserWriter", LW_LINK_CABLE, t);
    CHECK_EQ_INT((long)next_look(&c, t, t + 10000), (long)(t + LW_CHECK_SETTLE_MS));
    t += 20000;
    found(&c, "Office", LW_LINK_RADIO, 30, t);
    name_check(&c, "Office", "LaserWriter", LW_LINK_TUNNEL, t);
    CHECK_EQ_INT((long)next_look(&c, t, t + 10000), (long)(t + LW_CHECK_SETTLE_MS));
}

// A printer renamed answers status at its address under the old name's
// target, and status carries no name. Its check of the new name, from the
// address the old name was heard at, ends the old one there: no more status
// for it, offline at once (so the list can tell the printer renamed). A
// check from another node, or of the same name, leaves it.
static void test_name_check_renamed(void)
{
    static lwc_t c;
    lwc_init(&c, 0);
    lwc_target_in_t in[1] = { target(4, "Personal LaserWriter NTR", LWC_KIND_LW) };
    lwc_targets(&c, in, 1, 0);
    found(&c, "Personal LaserWriter NTR", LW_LINK_CABLE, 233, 1000);
    CHECK(lwc_view(&c, 0, 1000).online);
    name_check_at(&c, "Personal LaserWriter NTR", "LaserWriter", LW_LINK_CABLE, 233, 1500);
    name_check_at(&c, "Wells's LaserWriter", "LaserWriter", LW_LINK_CABLE, 83, 1600);
    name_check_at(&c, "Wells's LaserWriter", "LaserWriter", LW_LINK_TUNNEL, 233, 1700);
    CHECK(lwc_view(&c, 0, 1800).online);
    CHECK(lwc_view(&c, 0, 1800).idx >= 0);

    name_check_at(&c, "Wells's LaserWriter", "LaserWriter", LW_LINK_CABLE, 233, 2000);
    lwc_view_t v = lwc_view(&c, 0, 2000);
    CHECK(!v.online);
    CHECK_EQ_INT(v.idx, -1);
    for (uint64_t s = 2000; s < 2000 + 2 * LW_STATUS_MS; s += 100)
        CHECK_EQ_INT(lwc_tick(&c, s).status_ti, LWC_NONE);
    CHECK_EQ_INT(c.checks.dropped, 1);
}

// A target's check of its own name from the address it answers at is that printer switched on,
// told once, whether the check or the answer comes first: a Mac about to print to it looks the
// name up too, from the Mac's address.
static void test_powered_up(void)
{
    static lwc_t c;
    lwc_init(&c, 0);
    lwc_target_in_t in[2] = { target(4, "ImageWriter II", LWC_KIND_IW), target(5, "Den", LWC_KIND_IW) };
    lwc_targets(&c, in, 2, 0);
    found_t(&c, "ImageWriter II", "ImageWriter", LW_LINK_CABLE, 160, 1000);
    found_t(&c, "Den", "ImageWriter", LW_LINK_CABLE, 170, 1000);
    CHECK_EQ_INT(lwc_powered_up(&c, 0), 0);                  // heard is not switched on
    CHECK_EQ_INT(lwc_powered_up(&c, -1), 0);

    // On again at its old address: told at the check, which it repeats.
    name_check_at(&c, "ImageWriter II", "ImageWriter", LW_LINK_CABLE, 160, 2000);
    CHECK_EQ_INT(lwc_powered_up(&c, 0), 1);
    CHECK_EQ_INT(lwc_powered_up(&c, 0), 0);
    CHECK_EQ_INT(lwc_powered_up(&c, 1), 0);
    found_t(&c, "ImageWriter II", "ImageWriter", LW_LINK_CABLE, 160, 6000);
    CHECK_EQ_INT(lwc_powered_up(&c, 0), 0);

    // A Mac's lookup, another link's, another type's.
    name_check_at(&c, "ImageWriter II", "ImageWriter", LW_LINK_CABLE, 83, 10000);
    found_t(&c, "ImageWriter II", "ImageWriter", LW_LINK_CABLE, 160, 10500);
    name_check_at(&c, "ImageWriter II", "ImageWriter", LW_LINK_TUNNEL, 160, 11000);
    found_t(&c, "ImageWriter II", "ImageWriter", LW_LINK_CABLE, 160, 11500);
    name_check_at(&c, "ImageWriter II", "LaserWriter", LW_LINK_CABLE, 160, 12000);
    found_t(&c, "ImageWriter II", "ImageWriter", LW_LINK_CABLE, 160, 12500);
    CHECK_EQ_INT(lwc_powered_up(&c, 0), 0);

    // On again at a new address: told once it answers there.
    name_check_at(&c, "ImageWriter II", "ImageWriter", LW_LINK_CABLE, 185, 20000);
    CHECK_EQ_INT(lwc_powered_up(&c, 0), 0);
    found_t(&c, "ImageWriter II", "ImageWriter", LW_LINK_CABLE, 185, 23000);
    CHECK_EQ_INT(lwc_powered_up(&c, 0), 1);
    CHECK_EQ_INT(lwc_powered_up(&c, 0), 0);
}

// W-1186: two LaserWriters with one name, one on each of rev 2026.11's two cables, are two
// targets: each rides its own cable's printer, never the other's, and the second told is told
// as a twin while the first still answers; a name that turns up on the other cable after the
// first went quiet is one printer moved.
static void test_two_cables(void)
{
    static lwc_t c;
    lwc_init(&c, 0);
    lwc_target_in_t in[2] = { target(2, "LaserWriter", LWC_KIND_LW), target(3, "LaserWriter", LWC_KIND_LW) };
    in[0].cable = LWC_ON_CABLE_P1;
    in[1].cable = LWC_ON_CABLE;
    lwc_targets(&c, in, 2, 0);
    int a = lwc_target(&c, 2), b = lwc_target(&c, 3);
    CHECK(a >= 0 && b >= 0 && a != b);
    found(&c, "LaserWriter", LW_LINK_CABLE_P1, 200, 1000);
    CHECK(lwc_view(&c, a, 1000).online);
    CHECK(!lwc_view(&c, b, 1000).online);
    CHECK_EQ_INT(lwc_view(&c, b, 1000).idx, -1);
    lwc_want_t w = lwc_tick(&c, 2500);
    CHECK(w.tell != LWC_NONE);
    CHECK_EQ_INT(w.tell_twin, 0);
    found(&c, "LaserWriter", LW_LINK_CABLE, 200, 3000);      // the same node ID on the other network
    CHECK(lwc_view(&c, b, 3000).online);
    int ha = lwc_view(&c, a, 3000).idx, hb = lwc_view(&c, b, 3000).idx;
    CHECK(ha >= 0 && hb >= 0 && ha != hb);
    CHECK_EQ_INT(c.heard[ha].link, LW_LINK_CABLE_P1);
    CHECK_EQ_INT(c.heard[hb].link, LW_LINK_CABLE);
    w = lwc_tick(&c, 4500);
    CHECK_EQ_INT(w.tell, hb);
    CHECK_EQ_INT(w.tell_twin, 1);
    // A target that names no cable rides either, as before.
    lwc_init(&c, 0);
    in[0] = target(4, "Office", LWC_KIND_LW);
    lwc_targets(&c, in, 1, 0);
    found(&c, "Office", LW_LINK_CABLE_P1, 20, 1000);
    CHECK(lwc_view(&c, lwc_target(&c, 4), 1000).online);
    // Its cable moved to the other port: heard there long after the first went quiet, no twin.
    w = lwc_tick(&c, 2500);
    CHECK_EQ_INT(w.tell_twin, 0);
    found(&c, "Office", LW_LINK_CABLE, 20, 2500 + LW_TWIN_MS);
    w = lwc_tick(&c, 4000 + LW_TWIN_MS);
    CHECK(w.tell != LWC_NONE);
    CHECK_EQ_INT(w.tell_twin, 0);
    // A name on EtherTalk and a cable is one printer heard twice, never a twin.
    lwc_init(&c, 0);
    found(&c, "Den", LW_LINK_RADIO, 20, 1000);
    w = lwc_tick(&c, 2500);
    found(&c, "Den", LW_LINK_CABLE, 21, 3000);
    w = lwc_tick(&c, 4500);
    CHECK(w.tell != LWC_NONE);
    CHECK_EQ_INT(w.tell_twin, 0);
    // The list gives its target the cable once it knows it (a record from before, on rev A
    // too): the same printer, still online and not asked again.
    lwc_init(&c, 0);
    in[0] = target(5, "Hall", LWC_KIND_LW);
    lwc_targets(&c, in, 1, 0);
    found(&c, "Hall", LW_LINK_CABLE, 30, 1000);
    CHECK(lwc_view(&c, lwc_target(&c, 5), 1000).online);
    lwc_queried(&c, lwc_target(&c, 5), 1, 1500);
    in[0].cable = LWC_ON_CABLE;
    lwc_targets(&c, in, 1, 2000);
    CHECK(lwc_view(&c, lwc_target(&c, 5), 2000).online);
    CHECK(lwc_view(&c, lwc_target(&c, 5), 2000).idx >= 0);
    CHECK_EQ_INT(c.t[lwc_target(&c, 5)].queried, 1);
    // Its cable moved to the other port, says the list: the target starts again there.
    in[0].cable = LWC_ON_CABLE_P1;
    lwc_targets(&c, in, 1, 2000);
    CHECK(!lwc_view(&c, lwc_target(&c, 5), 2000).online);
    CHECK_EQ_INT(lwc_view(&c, lwc_target(&c, 5), 2000).idx, -1);
    found(&c, "Hall", LW_LINK_CABLE_P1, 30, 3000);
    CHECK(lwc_view(&c, lwc_target(&c, 5), 3000).online);
}

// W-1090: an ImageWriter's LocalTalk Option Card answers SendStatus with a two-byte word, low
// byte first (lt_node.h LT_IW_*): its state in the port ImageWriter's and the StyleWriter's words, the
// ribbon from bit 0x80, never a query.
static void word(lwc_t *c, int ti, uint16_t w, uint64_t now)
{
    uint8_t p[3] = { 2, (uint8_t)(w & 0xFF), (uint8_t)(w >> 8) };
    lwc_status(c, ti, p, now);
}

// W-1090 bench: the printer senses only a colour cartridge, so with the colour ribbon lifted
// out its card says black (board 1, 2026-12-11: 0x009a, 0x0088, then 0x0000 for 7 s with the
// ribbon out, then 0x0080 with it back). The first ready word says the ribbon, and colour
// counts at once; black after colour waits until the card has said it for 15 s, ready.
static void test_iw_ribbon(void)
{
    static lwc_t c;
    lwc_init(&c, 0);
    lwc_target_in_t in = target(4, "ImageWriter II", LWC_KIND_IW);
    lwc_targets(&c, &in, 1, 0);
    int ti = lwc_target(&c, 4);
    found_t(&c, "ImageWriter II", "ImageWriter", LW_LINK_CABLE, 9, 1000);
    CHECK_EQ_INT(lwc_iw_ribbon(&c, ti), -1);           // nothing said yet
    // Its first words: deselected, then ready with the colour ribbon: known at that word.
    word(&c, ti, 0x0088, 2000);
    word(&c, ti, 0x0088, 30000);
    CHECK_EQ_INT(lwc_iw_ribbon(&c, ti), -1);           // not ready: nothing counts
    word(&c, ti, 0x0080, 35000);
    CHECK_EQ_INT(lwc_iw_ribbon(&c, ti), 1);
    CHECK_EQ_INT(lwc_iw_word(&c, ti), 0x0080);         // the raw word as it came
    // Board 1's ribbon lifted out and put back, as it went: nothing on the way changes it.
    static const uint16_t lid[] = { 0x009a, 0x0088, 0x0000, 0x0000, 0x0080,
                                    0x001a, 0x0008, 0x0000, 0x0000, 0x0080 };
    uint64_t t = 50000;
    for (size_t i = 0; i < sizeof lid / sizeof lid[0]; i++) {
        word(&c, ti, lid[i], t += 5000);
        CHECK_EQ_INT(lwc_iw_ribbon(&c, ti), 1);
    }
    CHECK_EQ_INT(lwc_iw_word(&c, ti), 0x0080);
    // A ribbon swapped for black: black once the card has said so, ready, for 15 s. A word
    // with the old ribbon on the way starts the count again.
    word(&c, ti, 0x0000, t += 5000);
    word(&c, ti, 0x0000, t += 10000);
    word(&c, ti, 0x0080, t += 1000);
    word(&c, ti, 0x0000, t += 1000);
    word(&c, ti, 0x0000, t += 10000);
    CHECK_EQ_INT(lwc_iw_ribbon(&c, ti), 1);
    word(&c, ti, 0x0000, t += 5000);
    CHECK_EQ_INT(lwc_iw_ribbon(&c, ti), 0);
    // A colour ribbon put in counts at once; a printing card's word (busy, active) is a ready one.
    word(&c, ti, 0x8081, t += 5000);
    CHECK_EQ_INT(lwc_iw_ribbon(&c, ti), 1);
    // A deselect in the middle starts the count again.
    word(&c, ti, 0x0001, t += 5000);
    word(&c, ti, 0x0008, t += 10000);
    word(&c, ti, 0x0000, t += 5000);
    word(&c, ti, 0x0000, t += 10000);
    CHECK_EQ_INT(lwc_iw_ribbon(&c, ti), 1);
    word(&c, ti, 0x0000, t += 5000);
    CHECK_EQ_INT(lwc_iw_ribbon(&c, ti), 0);
    // A black ribbon's first ready word is black at once too, and colour still at once after.
    lwc_targets(&c, NULL, 0, t);
    lwc_targets(&c, &in, 1, t);
    ti = lwc_target(&c, 4);
    CHECK_EQ_INT(lwc_iw_ribbon(&c, ti), -1);
    word(&c, ti, 0x0000, t += 1000);
    CHECK_EQ_INT(lwc_iw_ribbon(&c, ti), 0);
    word(&c, ti, 0x0080, t += 5000);
    CHECK_EQ_INT(lwc_iw_ribbon(&c, ti), 1);
    // A LaserWriter's target, and no target, have none.
    CHECK_EQ_INT(lwc_iw_ribbon(&c, -1), -1);
}

// A printer whose LocalTalk cable is plugged in while it is on says nothing until asked (board
// 1, 2026-12-14: the LocalTalk Option Card waited for the 5-minute look). Between the whole
// looks the cables alone are looked on every 5 s, never in the same tick as a whole look and
// never while a printer prints.
static void test_cable_look(void)
{
    static lwc_t c;
    lwc_init(&c, 0);
    int n = 0, both = 0;
    uint64_t last = 0;
    for (uint64_t t = 0; t <= 700000; t += 100) {
        lwc_want_t w = lwc_tick(&c, t);
        both |= w.look && w.look_cable;
        if (!w.look_cable) continue;
        if (t > 300000 && t < 600000) {
            n++;
            CHECK_EQ_INT((long)(t - (last ? last : 300000)), LW_CABLE_LOOK_MS);
            last = t;
        }
    }
    CHECK(!both);
    CHECK_EQ_INT(n, 300000 / LW_CABLE_LOOK_MS - 1);    // 305 s to 595 s: 600 s is a whole look
    // Every 5 s slot to 700 s but the 11 whole looks after the first (30 s to 300 s, and 600 s).
    CHECK_EQ_INT((long)c.cable_looks, (long)(700000 / LW_CABLE_LOOK_MS - 11));

    // Not into a job; the next tick after it ends.
    lwc_target_in_t in = target(7, "ImageWriter", LWC_KIND_IW);
    lwc_targets(&c, &in, 1, 700000);
    int ti = lwc_target(&c, 7);
    lwc_job(&c, ti, 1);
    for (uint64_t t = 700100; t <= 720000; t += 100) CHECK(!lwc_tick(&c, t).look_cable);
    lwc_job(&c, ti, 0);
    CHECK(lwc_tick(&c, 720100).look_cable);
}

// The plug-in, end to end: an ImageWriter of the list, never heard since start, answers a
// cable look. It is online at its answer, asked its word at the next tick rather than a status
// round later, and its colour ribbon is offered at that word.
static void test_iw_plugged_in(void)
{
    static lwc_t c;
    lwc_init(&c, 0);
    lwc_target_in_t in = target(7, "ImageWriter", LWC_KIND_IW);
    lwc_targets(&c, &in, 1, 0);
    int ti = lwc_target(&c, 7);
    uint64_t t = 400000, looked = 0;
    for (; t < 410000 && !looked; t += 100) if (lwc_tick(&c, t).look_cable) looked = t;
    CHECK(looked > 0);
    CHECK(!lwc_view(&c, ti, looked).online);
    found_t(&c, "ImageWriter", "ImageWriter", LW_LINK_CABLE, 252, looked + 700);
    CHECK(lwc_view(&c, ti, looked + 700).online);
    CHECK_EQ_INT(lwc_tick(&c, looked + 800).status_ti, ti);
    word(&c, ti, 0x0080, looked + 900);
    CHECK_EQ_INT(lwc_iw_ribbon(&c, ti), 1);
    // Answered: the next ask is a status round later, as before.
    for (uint64_t s = looked + 1000; s < looked + 800 + LW_STATUS_MS; s += 100)
        CHECK_EQ_INT(lwc_tick(&c, s).status_ti, LWC_NONE);
    CHECK_EQ_INT(lwc_tick(&c, looked + 900 + LW_STATUS_MS).status_ti, ti);
    // Quiet 30 s, then heard again by a look: asked at once again.
    uint64_t s = looked + 900 + LW_STATUS_MS;
    for (; s < looked + 900 + LW_GONE_MS + 1000; s += 100) lwc_tick(&c, s);
    CHECK(!lwc_view(&c, ti, s).online);
    found_t(&c, "ImageWriter", "ImageWriter", LW_LINK_CABLE, 252, s);
    CHECK_EQ_INT(lwc_tick(&c, s + 100).status_ti, ti);
    // A LaserWriter back is not asked out of turn: its query comes first, as before.
    lwc_init(&c, 0);
    lwc_target_in_t lw = target(2, "Office", LWC_KIND_LW);
    lwc_targets(&c, &lw, 1, 0);
    found(&c, "Office", LW_LINK_CABLE, 30, 1000);
    lwc_want_t w = lwc_tick(&c, 1100);
    CHECK_EQ_INT(w.status_ti, LWC_NONE);
    CHECK_EQ_INT(w.query_ti, lwc_target(&c, 2));
}

static void test_iw_status(void)
{
    static lwc_t c;
    lwc_init(&c, 0);
    lwc_target_in_t in = target(4, "ImageWriter II", LWC_KIND_IW);
    lwc_targets(&c, &in, 1, 0);
    int ti = lwc_target(&c, 4);
    CHECK_EQ_INT(lwc_iw_word(&c, ti), -1);             // nothing said yet
    found_t(&c, "ImageWriter II", "ImageWriter", LW_LINK_CABLE, 9, 1000);
    for (uint64_t t = 1100; t < 20000; t += 100) {
        lwc_want_t w = lwc_tick(&c, t);
        CHECK_EQ_INT(w.query_ti, LWC_NONE);            // no PostScript to ask
        if (w.status_ti != LWC_NONE) word(&c, w.status_ti, 0x0000, t + 10);
    }
    lwc_view_t v = lwc_view(&c, ti, 20000);
    CHECK(v.online);
    CHECK_EQ_INT(v.ipp_state, LWC_IDLE);
    CHECK(!strcmp(v.reason, "none"));
    CHECK(!strcmp(v.message, ""));
    CHECK_EQ_INT(lwc_iw_word(&c, ti), 0);

    static const struct { uint16_t w; uint8_t state; const char *reason, *message; } k[] = {
        { 0x0080, LWC_IDLE,       "none",              "" },                  // colour ribbon, ready
        { 0x00AA, LWC_STOPPED,    "media-empty-error", "Needs attention: check paper and SELECT" },
        { 0x0020, LWC_STOPPED,    "media-empty-error", "Needs attention: check paper and SELECT" },
        { 0x000C, LWC_STOPPED,    "media-jam-error",   "Needs attention: clear the paper jam" },
        { 0x0018, LWC_STOPPED,    "door-open-error",   "Needs attention: close the cover" },
        { 0x000A, LWC_STOPPED,    "other",             "Needs attention: check the printer" },
        { 0x0088, LWC_STOPPED,    "other",             "Needs attention: check paper and SELECT" },
        { 0x8000, LWC_PROCESSING, "none",              "Printing" },
        { 0x0081, LWC_PROCESSING, "none",              "Printing" },
        { 0x0040, LWC_IDLE,       "none",              "" },                  // a sheet feeder
    };
    for (size_t i = 0; i < sizeof k / sizeof k[0]; i++) {
        word(&c, ti, k[i].w, 20100 + i);
        v = lwc_view(&c, ti, 20100 + i);
        CHECK_EQ_INT(v.ipp_state, k[i].state);
        CHECK(!strcmp(v.reason, k[i].reason));
        CHECK(!strcmp(v.message, k[i].message));
        CHECK_EQ_INT(lwc_iw_word(&c, ti), k[i].w);
    }
    word(&c, ti, 0x0000, 21000);
    lwc_job(&c, ti, 1);                                // our own job: printing while it lasts
    CHECK_EQ_INT(lwc_view(&c, ti, 21000).ipp_state, LWC_PROCESSING);
    lwc_job(&c, ti, 0);

    // An answer that is no word (a LaserWriter's string under the same name) says nothing
    // about the printer's state: it is online and keeps the last word it gave.
    status(&c, ti, "status: idle", 21100);
    v = lwc_view(&c, ti, 21100);
    CHECK(v.online);
    CHECK_EQ_INT(v.ipp_state, LWC_IDLE);
    CHECK_EQ_INT(lwc_iw_word(&c, ti), 0);
    // A LaserWriter target has no word.
    lwc_target_in_t lw = target(6, "LaserWriter II NT", LWC_KIND_LW);
    lwc_targets(&c, &lw, 1, 22000);
    CHECK_EQ_INT(lwc_iw_word(&c, lwc_target(&c, 6)), -1);
    CHECK_EQ_INT(lwc_iw_word(&c, -1), -1);
}

// One printer (7) of either kind and what it answers, from `from` to `to` in 100 ms ticks: every
// look on its link while `plugged`, and each status ask but the first `lose`. Returns the asks;
// *gone is the first tick it was offline at, or 0.
static int run_one(lwc_t *c, uint8_t link, int busy, int plugged, int lose, uint64_t from,
                   uint64_t to, uint64_t *gone)
{
    int ti = lwc_target(c, 7), asks = 0, iw = c->t[ti].kind == LWC_KIND_IW;
    *gone = 0;
    for (uint64_t t = from; t < to; t += 100) {
        lwc_want_t k = lwc_tick(c, t);
        if (!*gone && !lwc_view(c, ti, t).online) *gone = t;
        if (plugged && (k.look || (k.look_cable && link == LW_LINK_CABLE)))
            found_t(c, "Den", iw ? "ImageWriter" : "LaserWriter", link, 252, t + 50);
        if (k.query_ti == ti) lwc_queried(c, ti, 1, t + 50);
        if (k.status_ti != ti) continue;
        asks++;
        if (!plugged || asks <= lose) continue;
        if (iw) word(c, ti, busy ? 0x8081 : 0x0080, t + 50);
        else status(c, ti, busy ? "status: busy; source: LocalTalk" : "status: idle", t + 50);
    }
    return asks;
}

static void one_up(lwc_t *c, uint8_t kind, uint8_t link, int busy)
{
    uint64_t gone;
    lwc_init(c, 0);
    lwc_target_in_t in = target(7, "Den", kind);
    lwc_targets(c, &in, 1, 0);
    run_one(c, link, busy, 1, 0, 0, 10000, &gone);
    lwc_view_t v = lwc_view(c, lwc_target(c, 7), 10000);
    CHECK(v.online);
    CHECK_EQ_INT(v.busy, busy);
}

// The looks' answers do not put a printer's status off: 12 asks a minute, as without them.
static void test_status_beside_looks(uint8_t kind)
{
    static lwc_t c;
    uint64_t gone;
    one_up(&c, kind, LW_LINK_CABLE, 0);
    int n = run_one(&c, LW_LINK_CABLE, 0, 1, 0, 10000, 70000, &gone);
    CHECK(n >= 11 && n <= 12);
    CHECK_EQ_INT((long)gone, 0);
}

// Unplugged or switched off: an idle printer on a cable, of either kind, is offline within 8 s (a
// 5 s round, then three asks a second apart). Two lost answers are not it, and neither is an ask
// that was never sent. Busy, with a job of ours running, or on another link, it keeps 30 s.
static void test_unplugged(uint8_t kind)
{
    static lwc_t c;
    uint64_t gone;
    one_up(&c, kind, LW_LINK_CABLE, 0);
    run_one(&c, LW_LINK_CABLE, 0, 0, 0, 10000, 30000, &gone);
    CHECK(gone >= 13000 && gone <= 18200);
    run_one(&c, LW_LINK_CABLE, 0, 1, 0, 30000, 36000, &gone);   // back: within a look
    CHECK(lwc_view(&c, lwc_target(&c, 7), 36000).online);
    if (kind == LWC_KIND_IW) CHECK_EQ_INT(lwc_iw_ribbon(&c, lwc_target(&c, 7)), 1);

    one_up(&c, kind, LW_LINK_CABLE, 0);
    run_one(&c, LW_LINK_CABLE, 0, 1, 2, 10000, 40000, &gone);
    CHECK_EQ_INT((long)gone, 0);

    one_up(&c, kind, LW_LINK_CABLE, 0);
    int ti = lwc_target(&c, 7);
    for (uint64_t t = 10000; t < 30000; t += 100) {
        lwc_want_t w = lwc_tick(&c, t);
        if (w.status_ti == ti) lwc_not_asked(&c, ti);
        CHECK(lwc_view(&c, ti, t).online);
    }

    one_up(&c, kind, LW_LINK_CABLE, 1);                         // a Mac's job: busy
    run_one(&c, LW_LINK_CABLE, 1, 0, 0, 10000, 50000, &gone);
    CHECK(gone >= 35000 && gone <= 40200);
    one_up(&c, kind, LW_LINK_CABLE, 0);                         // ours
    lwc_job(&c, lwc_target(&c, 7), 1);
    run_one(&c, LW_LINK_CABLE, 0, 0, 0, 10000, 50000, &gone);
    CHECK(gone >= 35000 && gone <= 40200);
    one_up(&c, kind, LW_LINK_TUNNEL, 0);
    run_one(&c, LW_LINK_TUNNEL, 0, 0, 0, 10000, 50000, &gone);
    CHECK(gone >= 35000 && gone <= 40200);
}

// Two LaserWriters on one cable, asked one after the other. At 20 s B is unplugged and A starts
// taking 300 ms to answer: B's asks never cut A's answer off (the client takes only the latest
// ask's), so A stays and B alone goes.
static void test_unplugged_beside_slow(void)
{
    static lwc_t c;
    lwc_init(&c, 0);
    lwc_target_in_t in[2] = { target(2, "A", LWC_KIND_LW), target(5, "B", LWC_KIND_LW) };
    lwc_targets(&c, in, 2, 0);
    int a = lwc_target(&c, 2), b = lwc_target(&c, 5), last = -1;
    uint64_t due = 0, gone = 0;
    found(&c, "A", LW_LINK_CABLE, 30, 0);
    found(&c, "B", LW_LINK_CABLE, 31, 0);
    for (uint64_t t = 100; t <= 60000; t += 100) {
        if (due && t >= due) {
            status(&c, last, "status: idle", t);
            due = 0;
        }
        lwc_want_t w = lwc_tick(&c, t);                         // no look answers: status alone
        if (w.query_ti != LWC_NONE) lwc_queried(&c, w.query_ti, 1, t);
        if (w.status_ti != LWC_NONE) {
            last = w.status_ti;
            due = t < 20000 ? t + 10 : last == a ? t + 300 : 0;
        }
        CHECK(lwc_view(&c, a, t).online);
        if (!gone && !lwc_view(&c, b, t).online) gone = t;
    }
    CHECK(gone >= 22000 && gone <= 29500);
}

int main(void)
{
    test_cadence();
    test_tell();
    test_one();
    test_query_retry();
    test_two_lw_status();
    test_heard_list();
    test_name_check();
    test_name_check_renamed();
    test_powered_up();
    test_two_cables();
    test_iw_status();
    test_iw_ribbon();
    test_cable_look();
    test_iw_plugged_in();
    test_status_beside_looks(LWC_KIND_IW);
    test_status_beside_looks(LWC_KIND_LW);
    test_unplugged(LWC_KIND_IW);
    test_unplugged(LWC_KIND_LW);
    test_unplugged_beside_slow();
    TEST_END;
}
