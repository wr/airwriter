// SPDX-License-Identifier: GPL-3.0-or-later
#include "lw_core.h"
#include <stdio.h>
#include <string.h>

static uint64_t since(uint64_t now, uint64_t then) { return now > then ? now - then : 0; }

static int same_name(const uint8_t *a, const uint8_t *b)
{
    return a[0] == b[0] && !memcmp(a + 1, b + 1, a[0]);
}

static int type_is(const uint8_t *p, const char *s)
{
    size_t n = strlen(s);
    if (p[0] != n) return 0;
    for (size_t i = 0; i < n; i++) {
        uint8_t a = p[1 + i], b = (uint8_t)s[i];
        if (a >= 'a' && a <= 'z') a = (uint8_t)(a - 32);
        if (b >= 'a' && b <= 'z') b = (uint8_t)(b - 32);
        if (a != b) return 0;
    }
    return 1;
}

void lwc_init(lwc_t *c, uint64_t now)
{
    memset(c, 0, sizeof *c);                          // nothing heard, looked or served
    c->burst_from = now;
    c->look_due = 1;
}

void lwc_look_now(lwc_t *c, uint64_t now)
{
    c->burst_from = now;
    c->look_due = 1;
}

// The order a printer heard on two links is reached by: the cable, the
// network, the tunnel, the zone.
static int link_rank(uint8_t link)
{
    switch (link) {
    case LW_LINK_CABLE:
    case LW_LINK_CABLE_P1: return 0;
    case LW_LINK_RADIO:  return 1;
    case LW_LINK_TUNNEL: return 2;
    default:             return 3;
    }
}

static int is_cable(uint8_t link) { return link == LW_LINK_CABLE || link == LW_LINK_CABLE_P1; }

// The heard[] entry target ti rides, or -1 when it has not been heard. W-1186: never the other
// cable's printer of its name.
static int heard_of(const lwc_t *c, int ti)
{
    const lwc_target_t *t = &c->t[ti];
    int best = -1;
    for (int i = 0; i < LW_HEARD_MAX; i++) {
        const lw_heard_t *h = &c->heard[i];
        if (!h->used || h->aw || h->kind != t->kind || !same_name(h->name, t->name)) continue;
        if (t->cable != LWC_ANY && is_cable(h->link) &&
            h->link != (t->cable == LWC_ON_CABLE_P1 ? LW_LINK_CABLE_P1 : LW_LINK_CABLE))
            continue;
        if (best < 0 || link_rank(h->link) < link_rank(c->heard[best].link)) best = i;
    }
    return best;
}

static void reset_target(lwc_target_t *t)
{
    t->online = t->queried = t->printing = t->fails = 0;
    t->answered = t->asked = t->query_at = 0;
    t->status[0] = '\0';
    lw_status_map(NULL, &t->st);
    t->iw_word = -1;
    t->iw_ribbon = -1;
    t->iw_ribbon_since = 0;
    t->ask_now = t->missed = 0;
    t->checked = t->powered_up = 0;
}

static void answered(lwc_t *c, int ti, uint64_t now)
{
    lwc_target_t *t = &c->t[ti];
    t->answered = now ? now : 1;
    t->missed = 0;
    // An ImageWriter back is asked its word at once: the word is its ribbon. lwc_status's own
    // answer clears it. A LaserWriter's query goes first, its status a round later.
    if (!t->online && t->kind == LWC_KIND_IW) t->ask_now = 1;
    else if (!t->online) t->asked = t->answered;
    t->online = 1;
}

// The last check of ti's name came from the address it answers at: the printer itself, as it
// was switched on. Until it answers the check may be a Mac's, about to print to it.
static void check_powered_up(lwc_t *c, int ti)
{
    lwc_target_t *t = &c->t[ti];
    int h = t->checked ? heard_of(c, ti) : -1;
    if (h < 0) return;
    const lw_heard_t *e = &c->heard[h];
    if (e->link != t->check_link || e->route.addr.node != t->check_node ||
        (e->route.addr.net && t->check_net && e->route.addr.net != t->check_net))
        return;
    t->checked = 0;
    t->powered_up = 1;
}

int lwc_powered_up(lwc_t *c, int ti)
{
    if (ti < 0 || ti >= LWC_TARGETS || !c->t[ti].used || !c->t[ti].powered_up) return 0;
    c->t[ti].powered_up = 0;
    return 1;
}

// Whether ti's silence is told in seconds: an idle printer on a cable, with no job of ours
// anywhere. An ImageWriter's card answered every one of 719 asks on board 1 (2026-12-14).
static int missed_soon(const lwc_t *c, int ti)
{
    const lwc_target_t *t = &c->t[ti];
    if (!t->online || t->st.busy) return 0;
    for (int i = 0; i < LWC_TARGETS; i++) if (c->t[i].used && c->t[i].printing) return 0;
    int h = heard_of(c, ti);
    return h >= 0 && is_cable(c->heard[h].link);
}

void lwc_targets(lwc_t *c, const lwc_target_in_t *in, int n, uint64_t now)
{
    lwc_target_t *old = c->was;
    memcpy(old, c->t, sizeof c->was);
    memset(c->t, 0, sizeof c->t);
    for (int k = 0; k < n && k < LWC_TARGETS; k++) {
        lwc_target_t *t = &c->t[k];
        int kept = 0;
        for (int j = 0; j < LWC_TARGETS && !kept; j++) {
            if (!old[j].used || old[j].id != in[k].id || old[j].kind != in[k].kind ||
                !same_name(old[j].name, in[k].name))
                continue;
            *t = old[j];
            kept = 1;
        }
        // W-1186: its cable is in another port: it starts again there. One that only learns
        // which cable it is on (a record from before, heard for the first time since) is the
        // printer it was, and stays online.
        if (kept && t->cable != in[k].cable) {
            if (t->cable != LWC_ANY) reset_target(t);
            t->cable = in[k].cable;
        }
        if (kept) continue;
        t->used = 1;
        t->id = in[k].id;
        t->kind = in[k].kind;
        t->cable = in[k].cable;
        memcpy(t->name, in[k].name, 1 + (size_t)(in[k].name[0] <= NBP_NAME_MAX ? in[k].name[0]
                                                                               : NBP_NAME_MAX));
        if (t->name[0] > NBP_NAME_MAX) t->name[0] = NBP_NAME_MAX;
        reset_target(t);
        int h = heard_of(c, k);                       // already heard: answering now
        if (h >= 0 && since(now, c->heard[h].heard) < LW_GONE_MS) answered(c, k, c->heard[h].heard);
    }
    c->next = 0;
}

int lwc_target(const lwc_t *c, int id)
{
    for (int i = 0; i < LWC_TARGETS; i++) if (c->t[i].used && c->t[i].id == id) return i;
    return -1;
}

static int aw_node(const lwc_t *c, uint8_t link, const lt_route_t *r)
{
    for (int i = 0; i < LWC_AW_MAX; i++)
        if (c->aw[i].at && c->aw[i].link == link && c->aw[i].node == r->addr.node &&
            c->aw[i].net == r->addr.net)
            return 1;
    return 0;
}

static void aw_add(lwc_t *c, uint8_t link, const lt_route_t *r, uint64_t now)
{
    int slot = 0;
    for (int i = 0; i < LWC_AW_MAX; i++) {
        if (c->aw[i].at && c->aw[i].link == link && c->aw[i].node == r->addr.node &&
            c->aw[i].net == r->addr.net) { slot = i; break; }
        if (c->aw[i].at < c->aw[slot].at) slot = i;
    }
    c->aw[slot].link = link;
    c->aw[slot].node = r->addr.node;
    c->aw[slot].net = r->addr.net;
    c->aw[slot].at = now ? now : 1;
    for (int i = 0; i < LW_HEARD_MAX; i++)
        if (c->heard[i].used && aw_node(c, c->heard[i].link, &c->heard[i].route)) c->heard[i].aw = 1;
}

void lwc_found(lwc_t *c, const nbp_tuple_t *t, uint8_t link, const lt_route_t *r, uint64_t now)
{
    if (type_is(t->type, "AirWriter")) {
        aw_add(c, link, r, now);
        return;
    }
    uint8_t kind = type_is(t->type, "LaserWriter") ? LWC_KIND_LW
                 : type_is(t->type, "ImageWriter") ? LWC_KIND_IW : 0;
    if (!kind || !t->obj[0]) return;
    lw_heard_t *h = NULL;
    for (int i = 0; i < LW_HEARD_MAX && !h; i++)
        if (c->heard[i].used && c->heard[i].link == link && c->heard[i].kind == kind &&
            same_name(c->heard[i].name, t->obj))
            h = &c->heard[i];
    for (int i = 0; i < LW_HEARD_MAX && !h; i++)
        if (!c->heard[i].used) h = &c->heard[i];
    if (!h) {                                         // full: the one quiet longest goes
        h = &c->heard[0];
        for (int i = 1; i < LW_HEARD_MAX; i++)
            if (c->heard[i].heard < h->heard) h = &c->heard[i];
        h->used = 0;
    }
    if (!h->used) {
        memset(h, 0, sizeof *h);
        h->used = 1;
        h->link = link;
        h->kind = kind;
        h->first = now ? now : 1;
        memcpy(h->name, t->obj, 1 + (size_t)(t->obj[0] <= NBP_NAME_MAX ? t->obj[0] : NBP_NAME_MAX));
        if (h->name[0] > NBP_NAME_MAX) h->name[0] = NBP_NAME_MAX;
    }
    h->route = *r;
    h->heard = now ? now : 1;
    h->aw = (uint8_t)aw_node(c, link, r);
    for (int ti = 0; ti < LWC_TARGETS; ti++)
        if (c->t[ti].used && heard_of(c, ti) == (int)(h - c->heard)) {
            answered(c, ti, now);
            check_powered_up(c, ti);
        }
}

void lwc_name_check(lwc_t *c, const nbp_tuple_t *t, uint8_t link, uint64_t now)
{
    uint8_t kind = type_is(t->type, "LaserWriter") ? LWC_KIND_LW
                 : type_is(t->type, "ImageWriter") ? LWC_KIND_IW : 0;
    if (!kind || !t->obj[0] || (t->obj[0] == 1 && t->obj[1] == '=')) return;
    c->checks.n++;
    c->checks.link = link;
    memcpy(c->checks.last, t->obj, 1 + (size_t)(t->obj[0] <= NBP_NAME_MAX ? t->obj[0] : NBP_NAME_MAX));
    if (c->checks.last[0] > NBP_NAME_MAX) c->checks.last[0] = NBP_NAME_MAX;
    for (int i = 0; i < LW_HEARD_MAX; i++) {
        lw_heard_t *h = &c->heard[i];
        if (!h->used || h->link != link || same_name(h->name, t->obj) ||
            h->route.addr.node != t->addr.node ||
            (h->route.addr.net && t->addr.net && h->route.addr.net != t->addr.net))
            continue;
        for (int ti = 0; ti < LWC_TARGETS; ti++)      // renamed: gone, as lwc_tick's gone
            if (c->t[ti].used && heard_of(c, ti) == i) {
                c->t[ti].online = 0;
                c->t[ti].queried = 0;
                c->t[ti].fails = 0;
                c->t[ti].query_at = 0;
            }
        h->used = 0;
        c->checks.dropped++;
    }
    for (int ti = 0; ti < LWC_TARGETS; ti++) {
        lwc_target_t *g = &c->t[ti];
        if (!g->used || g->kind != kind || !same_name(g->name, t->obj)) continue;
        g->checked = 1;
        g->check_link = link;
        g->check_node = t->addr.node;
        g->check_net = t->addr.net;
        check_powered_up(c, ti);
    }
    for (int i = 0; i < LW_HEARD_MAX; i++) {
        const lw_heard_t *h = &c->heard[i];
        if (h->used && h->link == link && h->kind == kind && same_name(h->name, t->obj) &&
            since(now, h->heard) < LW_GONE_MS)
            return;                                   // up: a Mac about to print to it
    }
    if (!c->check_look_at) c->checks.looks++;
    c->check_look_at = now + LW_CHECK_SETTLE_MS;      // the next check puts it off again
}

// W-1090: an ImageWriter's state from its Option Card's word, in the words the phone shows for
// the port's printers: the port ImageWriter's for paper out or deselected, the StyleWriter's
// (sw_status.c) for the faults the port can't see. TailTalk read a real card: out of paper is
// 0x002A, paper out with off line and fault, so the named faults come first.
#define IW_ATTENTION "Needs attention: check paper and SELECT"   // main.c's, the port's
static void iw_state(uint16_t w, lw_state_t *st, const char **words)
{
    st->reason = "none";
    st->stopped = 0;
    st->busy = 0;
    *words = "";
    if (w & LT_IW_PAPER_OUT)    { st->reason = "media-empty-error"; *words = IW_ATTENTION; }
    else if (w & LT_IW_JAM)     { st->reason = "media-jam-error";   *words = "Needs attention: clear the paper jam"; }
    else if (w & LT_IW_COVER)   { st->reason = "door-open-error";   *words = "Needs attention: close the cover"; }
    else if (w & LT_IW_FAULT)   { st->reason = "other";             *words = "Needs attention: check the printer"; }
    else if (w & LT_IW_OFFLINE) { st->reason = "other";             *words = IW_ATTENTION; }
    else if (w & (LT_IW_BUSY | LT_IW_ACTIVE)) {
        st->busy = 1;
        *words = "Printing";
        return;
    }
    st->stopped = strcmp(st->reason, "none") != 0;
}

// W-1090: a word's ribbon counts only with the printer ready (busy and active are ready). The
// first ready word's is the ribbon, and colour is at once: the sensor sees only a colour
// cartridge. Black after colour (a black ribbon, or none) is the ribbon once said for
// LWC_RIBBON_MS; a colour word, or a printer not ready, starts that count again.
static void iw_ribbon_seen(lwc_target_t *t, uint16_t w, uint64_t now)
{
    int ready = !(w & (LT_IW_OFFLINE | LT_IW_COVER | LT_IW_FAULT | LT_IW_JAM | LT_IW_PAPER_OUT));
    int8_t r = (w & LT_IW_RIBBON) ? 1 : 0;
    if (!now) now = 1;
    if (!ready || r == t->iw_ribbon) {
        t->iw_ribbon_since = 0;
    } else if (t->iw_ribbon < 0 || r == 1) {
        t->iw_ribbon = r;
        t->iw_ribbon_since = 0;
    } else if (!t->iw_ribbon_since) {
        t->iw_ribbon_since = now;
    } else if (now - t->iw_ribbon_since >= LWC_RIBBON_MS) {
        t->iw_ribbon = r;
        t->iw_ribbon_since = 0;
    }
}

void lwc_status(lwc_t *c, int ti, const uint8_t *p, uint64_t now)
{
    if (ti < 0 || ti >= LWC_TARGETS || !c->t[ti].used) return;
    lwc_target_t *t = &c->t[ti];
    if (t->kind == LWC_KIND_IW) {
        if (p[0] == 2) {
            const char *words;
            t->iw_word = (int32_t)(p[1] | p[2] << 8);
            iw_state((uint16_t)t->iw_word, &t->st, &words);
            iw_ribbon_seen(t, (uint16_t)t->iw_word, now);
            snprintf(t->status, sizeof t->status, "%s", words);
        }
    } else {
        nbp_utf8(t->status, sizeof t->status, p);     // MacRoman: a Mac's job name (review I4)
        lw_status_map(t->status, &t->st);
    }
    int h = heard_of(c, ti);
    if (h >= 0) c->heard[h].heard = now ? now : 1;
    answered(c, ti, now);
    t->ask_now = 0;                                   // this was its answer
}

void lwc_not_asked(lwc_t *c, int ti)
{
    if (ti >= 0 && ti < LWC_TARGETS) c->t[ti].missed = 0;
}

int32_t lwc_iw_word(const lwc_t *c, int ti)
{
    if (ti < 0 || ti >= LWC_TARGETS || !c->t[ti].used || c->t[ti].kind != LWC_KIND_IW) return -1;
    return c->t[ti].iw_word;
}

int lwc_iw_ribbon(const lwc_t *c, int ti)
{
    if (ti < 0 || ti >= LWC_TARGETS || !c->t[ti].used || c->t[ti].kind != LWC_KIND_IW) return -1;
    return c->t[ti].iw_ribbon;
}

void lwc_queried(lwc_t *c, int ti, int ok, uint64_t now)
{
    if (ti < 0 || ti >= LWC_TARGETS || !c->t[ti].used) return;
    lwc_target_t *t = &c->t[ti];
    if (ok) {
        t->queried = 1;
        t->fails = 0;
        return;
    }
    if (t->fails < 255) t->fails++;
    t->query_at = now + (t->fails < LW_QUERY_TRIES ? LW_QUERY_RETRY_MS : LW_LOOK_SLOW_MS);
}

void lwc_job(lwc_t *c, int ti, int printing)
{
    if (ti >= 0 && ti < LWC_TARGETS) c->t[ti].printing = printing ? 1 : 0;
}

lwc_want_t lwc_tick(lwc_t *c, uint64_t now)
{
    lwc_want_t w = { .status_ti = LWC_NONE, .query_ti = LWC_NONE, .tell = LWC_NONE };
    for (int i = 0; i < LW_HEARD_MAX; i++)
        if (c->heard[i].used && since(now, c->heard[i].heard) >= LW_FORGET_MS) c->heard[i].used = 0;
    for (int i = 0; i < LWC_AW_MAX; i++)
        if (c->aw[i].at && since(now, c->aw[i].at) >= LW_FORGET_MS) c->aw[i].at = 0;

    if (c->check_look_at && now >= c->check_look_at) {
        c->check_look_at = 0;
        c->look_due = 1;
    }
    uint64_t every = since(now, c->burst_from) <= LW_LOOK_BURST_MS ? LW_LOOK_MS : LW_LOOK_SLOW_MS;
    if (c->look_due || since(now, c->looked) >= every) {
        w.look = 1;
        c->looks++;
        c->look_due = 0;
        c->looked = now;
        c->cable_looked = now;
    } else if (since(now, c->cable_looked) >= LW_CABLE_LOOK_MS) {
        // The cables alone in between, but not into a job: its printer is answering already.
        int printing = 0;
        for (int ti = 0; ti < LWC_TARGETS; ti++) printing |= c->t[ti].used && c->t[ti].printing;
        if (!printing) {
            w.look_cable = 1;
            c->cable_looks++;
            c->cable_looked = now;
        }
    }

    for (int i = 0; i < LW_HEARD_MAX; i++) {
        lw_heard_t *h = &c->heard[i];
        if (!h->used || h->told || h->aw || since(now, h->first) < LW_TELL_MS) continue;
        h->told = 1;
        w.tell = (uint8_t)i;
        for (int j = 0; j < LW_HEARD_MAX && is_cable(h->link); j++) {
            const lw_heard_t *o = &c->heard[j];
            if (o->used && !o->aw && o->kind == h->kind && is_cable(o->link) && o->link != h->link &&
                same_name(o->name, h->name) && since(now, o->heard) < LW_TWIN_MS)
                w.tell_twin = 1;
        }
        break;
    }

    for (int ti = 0; ti < LWC_TARGETS; ti++) {
        lwc_target_t *t = &c->t[ti];
        if (!t->used || !t->online) continue;
        if (since(now, t->answered) >= LW_GONE_MS ||
            (t->missed >= LW_MISSES && since(now, t->asked) >= LW_MISS_MS && missed_soon(c, ti))) {
            t->online = 0;                            // gone: query again when it is back
            t->queried = 0;
            t->fails = 0;
            t->query_at = 0;
        }
    }

    // Status, one printer a tick, each in turn, by when it was last asked: a look's answer
    // every 5 s must not put it off (board 1, W-1283: 2 asks a minute). The PAP client takes
    // only its latest ask's answer, so each has LW_ANSWER_MS before the next printer's.
    int waiting = 0;
    for (int ti = 0; ti < LWC_TARGETS; ti++)
        waiting |= c->t[ti].used && c->t[ti].missed && since(now, c->t[ti].asked) < LW_ANSWER_MS;
    for (int k = 0; k < LWC_TARGETS && !waiting; k++) {
        int ti = (c->next + k) % LWC_TARGETS;
        lwc_target_t *t = &c->t[ti];
        if (!t->used || heard_of(c, ti) < 0) continue;
        uint32_t ev = t->printing ? LW_STATUS_JOB_MS : LW_STATUS_MS;
        if (t->missed && missed_soon(c, ti)) ev = LW_MISS_MS;
        if (!t->ask_now && since(now, t->asked) < ev) continue;
        t->ask_now = 0;
        t->asked = now ? now : 1;
        if (t->missed < 255) t->missed++;
        w.status_ti = (uint8_t)ti;
        c->next = (uint8_t)((ti + 1) % LWC_TARGETS);
        break;
    }

    for (int ti = 0; ti < LWC_TARGETS; ti++) {
        lwc_target_t *t = &c->t[ti];
        if (!t->used || t->kind != LWC_KIND_LW || !t->online || t->queried || t->printing ||
            now < t->query_at)
            continue;
        t->query_at = now + LW_QUERY_RETRY_MS;        // asked: lwc_queried says when next
        w.query_ti = (uint8_t)ti;
        break;
    }
    return w;
}

lwc_view_t lwc_view(const lwc_t *c, int ti, uint64_t now)
{
    (void)now;
    lwc_view_t v = { .online = 0, .idx = -1, .ipp_state = LWC_STOPPED,
                     .reason = "offline-report", .message = "Offline" };
    if (ti < 0 || ti >= LWC_TARGETS || !c->t[ti].used) return v;
    const lwc_target_t *t = &c->t[ti];
    v.idx = heard_of(c, ti);
    v.online = t->online;
    if (!t->online) return v;
    v.ipp_state = LWC_IDLE;
    v.reason = t->st.reason;
    v.busy = t->st.busy;
    // The printer's own words go with a fault, a warning or busy (review I3).
    int say = t->st.stopped || t->st.busy || strcmp(t->st.reason, "none");
    v.message = say ? t->status : "";
    if (t->st.stopped) v.ipp_state = LWC_STOPPED;
    else if (t->st.busy || t->printing) v.ipp_state = LWC_PROCESSING;
    return v;
}
