// SPDX-License-Identifier: GPL-3.0-or-later
#include "computers_core.h"
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CP_ABOUT_S 120              // two heard this close together are two computers

static const char *const k_where[CP_WHERE_N] = { "cable", "network", "tunnel", "zone", "port" };
static const char *const k_kind[CP_KIND_N] = {
    "", "mac-compact", "mac-all-in-one", "mac-modular", "mac-tower", "powerbook", "lisa",
    "apple-iigs", "apple-iie", "apple-iic", "computer", "basilisk", "infinite-mac",
};

// Cut at a whole UTF-8 character. 1 if dst changed.
static int put(char *dst, size_t cap, const char *src)
{
    size_t n = strlen(src);
    if (n >= cap) {
        n = cap - 1;
        while (n && ((unsigned char)src[n] & 0xC0) == 0x80) n--;
    }
    if (strlen(dst) == n && !memcmp(dst, src, n)) return 0;
    memcpy(dst, src, n);
    dst[n] = '\0';
    return 1;
}

static void drop(cp_list_t *l, int i)
{
    memmove(&l->r[i], &l->r[i + 1], (size_t)(l->n - i - 1) * sizeof l->r[0]);
    l->n--;
}

// ------------------------------------------------------------- models

// Gestalt's machine types by the shape of the case. The Responder sends one
// byte, less 1, so a Power Macintosh past 255 can look like an older one: with a Power
// Macintosh's ROM only the types no later one shares count, and none that came in two cases (the
// 7200 and 8200) or that a reading put in doubt (the 7500 and 8500).
cp_kind_t cp_mac_kind(uint8_t rom, uint8_t model)
{
    static const struct { uint8_t kind, n, id[22]; } old[] = {
        { CP_MAC_COMPACT, 6, { 3, 4, 5, 9, 17, 23 } },
        { CP_LISA, 1, { 2 } },
        { CP_MAC_MODULAR, 21, { 6, 7, 8, 11, 13, 18, 19, 27, 30, 36, 37, 44, 45, 48, 52, 53, 60, 62,
                                89, 94, 98 } },
        { CP_MAC_TOWER, 5, { 20, 22, 26, 35, 78 } },
        { CP_MAC_AIO, 6, { 49, 56, 80, 88, 92, 99 } },
        { CP_POWERBOOK, 19, { 10, 21, 24, 25, 29, 32, 33, 34, 38, 50, 54, 71, 72, 77, 84, 85, 102,
                              103, 115 } },
    }, ppc[] = {
        { CP_MAC_MODULAR, 5, { 42, 47, 75, 100, 112 } },     // 6200, 7100, 6100
        { CP_MAC_TOWER, 4, { 40, 55, 65, 67 } },             // 8100, 9500
        { CP_MAC_AIO, 1, { 41 } },                           // 5200
        { CP_POWERBOOK, 2, { 124, 128 } },                   // Duo 2300, 5300
    };
    if (!rom || !model) return CP_KIND_NONE;
    for (size_t i = 0; i < (rom < 0x7D ? sizeof old / sizeof *old : sizeof ppc / sizeof *ppc); i++) {
        const uint8_t *id = rom < 0x7D ? old[i].id : ppc[i].id;
        for (int k = 0; k < (rom < 0x7D ? old[i].n : ppc[i].n); k++)
            if (id[k] == model) return (cp_kind_t)(rom < 0x7D ? old[i].kind : ppc[i].kind);
    }
    return CP_KIND_NONE;
}

// ------------------------------------------------------------- hearing

static int on_link(const cp_rec_t *r, cp_where_t where, int port)
{
    return r->where == where && r->port == port;
}

static int live(const cp_rec_t *r, uint32_t now_s)
{
    return r->heard && now_s - r->heard_s < CP_LIVE_S;
}

static int was_at(const cp_rec_t *r, int port, const cp_item_t *it)
{
    return r->moved && r->was_port == port && !memcmp(r->was, it->key, CP_KEY);
}

// The record `it` is by the name it gives: the one at its address, else one whose Mac took this
// address (it restarted, or moved to the other port), so heard here later than there. One heard
// again where the record's Mac was, while that Mac is still about, is another of the same name.
// On EtherTalk over Wi-Fi the address is enough, and two may well be called Macintosh.
static int by_name(const cp_list_t *l, cp_where_t where, int port, const cp_item_t *it, uint32_t at_s)
{
    int other = -1;
    if (!it->name[0]) return -1;
    for (int i = 0; i < l->n; i++) {
        const cp_rec_t *r = &l->r[i];
        if (r->taken || r->where != where || !(r->flags & CP_NAMED) || strcmp(r->name, it->name)) continue;
        if (r->port == port && !memcmp(r->key, it->key, CP_KEY)) return i;
        if (where == CP_NETWORK) continue;
        if (r->heard && (int32_t)(at_s - r->heard_s) <= 0) continue;
        if (was_at(r, port, it) && at_s - r->heard_s < CP_ABOUT_S) continue;
        other = i;
    }
    return other;
}

// Its Mac's old address, not a word from there since it moved.
static int left(const cp_list_t *l, cp_where_t where, int port, const cp_item_t *it, uint32_t at_s)
{
    for (int i = 0; i < l->n; i++)
        if (l->r[i].where == where && was_at(&l->r[i], port, it) && !strcmp(l->r[i].name, it->name) &&
            (int32_t)(at_s - l->r[i].moved_s) <= 0) return 1;
    return 0;
}

// By its address. An EtherTalk address is the computer's own. A cable's node is whoever took it:
// one that has given another name is someone else, and one that gives none is the record's only
// while the record is still being heard there, or never gave a name either.
static int by_key(const cp_list_t *l, cp_where_t where, int port, const cp_item_t *it, uint32_t now_s)
{
    for (int i = 0; i < l->n; i++) {
        const cp_rec_t *r = &l->r[i];
        if (r->taken || !on_link(r, where, port) || memcmp(r->key, it->key, CP_KEY)) continue;
        if (where != CP_CABLE || !(r->flags & CP_NAMED)) return i;
        if (!it->name[0] && live(r, now_s)) return i;
    }
    return -1;
}

// Infinite Mac makes an address up each time it starts, so one with no name is any of the
// records with none.
static int by_zone(const cp_list_t *l, cp_where_t where, const cp_item_t *it)
{
    if (where != CP_ZONE || it->name[0]) return -1;
    for (int i = 0; i < l->n; i++)
        if (!l->r[i].taken && l->r[i].where == where && !(l->r[i].flags & CP_NAMED)) return i;
    return -1;
}

// Dropped, and not a word from it since. One a person removed is back only for something it said
// unasked, not for its answers to its link's checks.
static int gone(const cp_list_t *l, cp_where_t where, int port, const cp_item_t *it, uint32_t at_s,
                uint32_t now_s)
{
    for (int i = 0; i < l->n_gone; i++) {
        uint32_t said = l->gone[i].by && it->asked ? now_s - it->said_s : at_s;
        if (l->gone[i].where == where && l->gone[i].port == port &&
            !memcmp(l->gone[i].key, it->key, CP_KEY) && (int32_t)(said - l->gone[i].at_s) <= 0)
            return 1;
    }
    return 0;
}

// Room for one more: the one heard longest ago goes, if nobody set anything on it and it isn't
// being heard now. -1 for none.
static int make(cp_list_t *l, uint32_t now_s)
{
    if (l->n == CP_MAX) {
        int k = -1;
        for (int i = 0; i < l->n; i++) {
            const cp_rec_t *r = &l->r[i];
            if (r->taken || (r->flags & CP_KEPT) || live(r, now_s)) continue;
            if (k < 0 || (l->r[k].heard && (!r->heard || (int32_t)(r->heard_s - l->r[k].heard_s) < 0))) k = i;
        }
        if (k < 0) return -1;
        drop(l, k);
    }
    cp_rec_t *r = &l->r[l->n];
    memset(r, 0, sizeof *r);
    r->id = ++l->last_id;
    return l->n++;
}

// The kind of the same Mac's row on the other sort of link, for a Mac that gives its name there
// and not its model: an SE/30 does on EtherTalk (board 1, 2026-12-24). Its name
// is all there is to go by, so not the name any Mac may have, nor a row that was heard after this
// one was, which is another Mac.
static int same_mac(const cp_list_t *l, const cp_rec_t *me)
{
    int kind = CP_KIND_NONE;
    if ((me->where != CP_CABLE && me->where != CP_NETWORK) || !(me->flags & CP_NAMED) ||
        !strcmp(me->name, "Macintosh")) return kind;
    for (int i = 0; i < l->n; i++) {
        const cp_rec_t *r = &l->r[i];
        if (r->where != (me->where == CP_CABLE ? CP_NETWORK : CP_CABLE) || !r->kind ||
            r->flags & CP_KNOWN || !(r->flags & CP_NAMED) || strcmp(r->name, me->name)) continue;
        if ((r->heard && (int32_t)(r->heard_s - me->since_s) > 0) || (kind && kind != r->kind))
            return CP_KIND_NONE;
        kind = r->kind;
    }
    return kind;
}

static void take(cp_list_t *l, int i, cp_where_t where, int port, const cp_item_t *it, uint32_t at_s)
{
    cp_rec_t *r = &l->r[i];
    int moved = r->port != port || memcmp(r->key, it->key, CP_KEY);
    if (!r->heard || moved) r->since_s = at_s;
    if (moved) l->dirty |= CP_DIRTY_HEARD;          // where it is, is stored
    if (r->heard && moved) {
        r->moved = 1;
        r->was_port = r->port;
        memcpy(r->was, r->key, CP_KEY);
        r->moved_s = at_s;
    }
    r->where = (uint8_t)where;
    r->port = (uint8_t)port;
    r->taken = r->heard = 1;
    r->heard_s = at_s;
    r->mute = it->mute;
    memcpy(r->key, it->key, CP_KEY);
    put(r->addr, sizeof r->addr, it->addr);
    if (it->name[0]) {
        int was = r->flags & CP_NAMED;
        r->flags |= CP_NAMED;
        if (put(r->name, sizeof r->name, it->name) || !was) l->dirty |= CP_DIRTY_HEARD;
    }
    if (it->answers ? !(r->flags & CP_ANSWERS) : it->mute && r->flags & CP_ANSWERS) {
        r->flags ^= CP_ANSWERS;
        l->dirty |= CP_DIRTY_HEARD;
    }
    int kind = where == CP_TUNNEL ? CP_BASILISK : where == CP_ZONE ? CP_INFINITE_MAC
             : it->iigs ? CP_IIGS : CP_KIND_NONE;
    if (kind && (r->kind != kind || !(r->flags & CP_KNOWN))) {
        r->kind = (uint8_t)kind;
        r->flags |= CP_KNOWN;
        l->dirty |= CP_DIRTY_HEARD;
    }
    // A Mac's own word for its model, unless a person picked one.
    kind = cp_mac_kind(it->rom, it->model);
    if (!kind && !r->kind) kind = same_mac(l, r);
    if (kind && !(r->flags & CP_KNOWN) && (!r->kind || r->flags & CP_READ) && r->kind != kind) {
        r->kind = (uint8_t)kind;
        r->flags |= CP_READ;
        l->dirty |= CP_DIRTY_HEARD;
    }
}

// A Mac starting up is heard a while before it gives its name, perhaps at a new node: the record
// that made goes into its own, with the kind a person gave it.
static void fold(cp_list_t *l, cp_where_t where, int port, const cp_item_t *it, uint32_t id)
{
    int at = -1, from = -1;
    for (int i = 0; i < l->n; i++) {
        cp_rec_t *r = &l->r[i];
        if (r->id == id) at = i;
        else if (!r->taken && on_link(r, where, port) && !(r->flags & CP_NAMED) &&
                 !memcmp(r->key, it->key, CP_KEY)) from = i;
    }
    if (at < 0 || from < 0) return;
    if (l->r[from].kind && (!l->r[at].kind || l->r[at].flags & CP_READ)) {
        l->r[at].kind = l->r[from].kind;
        l->r[at].flags &= (uint8_t)~CP_READ;
        l->r[at].flags |= l->r[from].flags & (CP_KNOWN | CP_KEPT | CP_READ);
    }
    drop(l, from);
    l->dirty |= CP_DIRTY_HEARD;
}

static void gone_add(cp_list_t *l, uint8_t where, uint8_t port, const uint8_t *key, uint32_t now_s, int by)
{
    int k = 0;                                      // one entry to an address, the newest last
    while (k < l->n_gone && (l->gone[k].where != where || l->gone[k].port != port ||
                             memcmp(l->gone[k].key, key, CP_KEY))) k++;
    if (k == CP_GONE_MAX) k = 0;
    if (k < l->n_gone)
        memmove(&l->gone[k], &l->gone[k + 1], (size_t)(--l->n_gone - k) * sizeof l->gone[0]);
    k = l->n_gone++;
    l->gone[k].where = where;
    l->gone[k].port = port;
    l->gone[k].by = (uint8_t)by;
    memcpy(l->gone[k].key, key, CP_KEY);
    l->gone[k].at_s = now_s;
}

static void forget(cp_list_t *l, int i, uint32_t now_s, int by)
{
    const cp_rec_t *r = &l->r[i];
    if (r->heard) gone_add(l, r->where, r->port, r->key, now_s, by);
    if (r->heard && r->moved) gone_add(l, r->where, r->was_port, r->was, now_s, by);
    drop(l, i);
}

// What was listed here before its link knew it for a printer.
static void not_printer(cp_list_t *l, cp_where_t where, int port, const cp_item_t *it)
{
    for (int i = l->n - 1; i >= 0; i--) {
        const cp_rec_t *r = &l->r[i];
        if (!on_link(r, where, port) || memcmp(r->key, it->key, CP_KEY) || !r->heard ||
            r->flags & (CP_NAMED | CP_KNOWN | CP_KEPT)) continue;
        drop(l, i);
        l->dirty |= CP_DIRTY_HEARD;
    }
}

// A Mac starting up can take one node, go quiet and come back at another before it gives its
// name (board 1, 2026-12-23: 83, then 69). The first left a row nobody will speak for again: it
// goes once its link's checks there go unanswered, unless it ever answered one or a person set
// something on it. Were it another computer, its next word lists it.
static void tidy(cp_list_t *l, uint32_t now_s)
{
    for (int i = l->n - 1; i >= 0; i--) {
        const cp_rec_t *y = &l->r[i];
        if (y->where != CP_CABLE || y->flags || !y->heard || !y->mute) continue;
        for (int k = 0; k < l->n; k++) {
            const cp_rec_t *r = &l->r[k];
            if (r->where != CP_CABLE || r->port != y->port || !(r->flags & CP_NAMED) || !r->heard) continue;
            uint32_t gap = r->since_s - y->heard_s;     // huge if it spoke since
            if (!gap || gap > CP_ABOUT_S) continue;
            forget(l, i, now_s, 0);
            l->dirty |= CP_DIRTY_HEARD;
            break;
        }
    }
}

void cp_hear(cp_list_t *l, cp_where_t where, int port, const cp_item_t *it, int n, uint32_t now_s)
{
    for (int i = 0; i < l->n; i++) l->r[i].taken = 0;
    // The surest first: every name, then every address, then the rest.
    uint32_t done = 0;
    for (int k = 0; k < n && k < 32; k++)
        if (it[k].printer) {
            not_printer(l, where, port, &it[k]);
            done |= 1u << k;
        }
    for (int pass = 0; pass < 3; pass++) {
        for (int k = 0; k < n && k < 32; k++) {
            if (done & (1u << k)) continue;
            uint32_t at_s = now_s - it[k].ago_s;
            int i = pass == 0 ? by_name(l, where, port, &it[k], at_s)
                  : pass == 1 ? by_key(l, where, port, &it[k], now_s) : by_zone(l, where, &it[k]);
            if (i < 0 && pass == 2 && !it[k].called && (!it[k].fresh || it[k].name[0] || it[k].iigs) && !gone(l, where, port, &it[k], at_s, now_s) &&
                !left(l, where, port, &it[k], at_s)) {
                i = make(l, now_s);
                if (i >= 0) l->dirty |= CP_DIRTY_HEARD;
            }
            if (i < 0) continue;
            done |= 1u << k;
            uint32_t id = l->r[i].id;
            take(l, i, where, port, &it[k], at_s);
            if (pass == 0) fold(l, where, port, &it[k], id);
        }
    }
    if (where == CP_CABLE) tidy(l, now_s);
}

void cp_serial(cp_list_t *l, int port, uint32_t now_s)
{
    const cp_item_t it = { .ago_s = 0 };
    cp_hear(l, CP_PORT, port, &it, 1, now_s);
}

// ------------------------------------------------------------- the page

typedef struct { char *p; size_t cap, n; int bad; } out_t;

__attribute__((format(printf, 2, 3)))
static void outf(out_t *o, const char *fmt, ...)
{
    if (o->bad) return;
    va_list a;
    va_start(a, fmt);
    int k = vsnprintf(o->p + o->n, o->cap - o->n, fmt, a);
    va_end(a);
    if (k < 0 || (size_t)k >= o->cap - o->n) o->bad = 1;
    else o->n += (size_t)k;
}

static void outs(out_t *o, const char *s)
{
    outf(o, "\"");
    for (; *s; s++) {
        if (*s == '"' || *s == '\\') outf(o, "\\%c", *s);
        else outf(o, "%c", (unsigned char)*s < 0x20 || *s == 0x7F ? ' ' : *s);
    }
    outf(o, "\"");
}

int cp_json(const cp_list_t *l, uint32_t now_s, char *out, size_t cap)
{
    if (!cap) return -1;
    out_t o = { out, cap, 0, 0 };
    outf(&o, "{\"computers\":[");
    for (int i = 0; i < l->n; i++) {
        const cp_rec_t *r = &l->r[i];
        outf(&o, "%s{\"id\":%lu,\"name\":", i ? "," : "", (unsigned long)r->id);
        outs(&o, r->name);
        outf(&o, ",\"kind\":\"%s\",\"where\":\"%s\"", k_kind[r->kind], k_where[r->where]);
        if (r->port) outf(&o, ",\"port\":%u", r->port);
        if (r->heard) {
            outf(&o, ",\"addr\":");
            outs(&o, r->addr);
            outf(&o, ",\"ago\":%lu", (unsigned long)(now_s - r->heard_s));
        }
        // After a restart the links call for real Macs by name; any other is found when it speaks.
        int called = (r->where == CP_CABLE || r->where == CP_NETWORK) && r->flags & CP_NAMED;
        if (r->flags & CP_ANSWERS && (r->heard || (called && now_s >= CP_START_S)))
            outf(&o, ",\"here\":%s", r->heard && now_s - r->heard_s < CP_HERE_S ? "true" : "false");
        outf(&o, ",\"named\":%s,\"known\":%s}", r->flags & CP_NAMED ? "true" : "false",
             r->flags & CP_KNOWN ? "true" : "false");
    }
    outf(&o, l->serial ? "],\"serial\":true}" : "]}");
    if (o.bad) { out[0] = '\0'; return -1; }
    return (int)o.n;
}

// Where the value of the object's own "key" starts, or NULL: a string that is a value, which
// may hold anything, is stepped over.
static const char *json_at(const char *b, const char *key)
{
    size_t kl = strlen(key);
    for (const char *p = b; *p; p++) {
        if (*p != '"') continue;
        const char *s = ++p;
        while (*p && *p != '"') p += *p == '\\' && p[1] ? 2 : 1;
        if (!*p) return NULL;
        const char *e = p + 1;
        while (*e == ' ') e++;
        if (*e != ':') continue;
        for (e++; *e == ' '; ) e++;
        if ((size_t)(p - s) == kl && !memcmp(s, key, kl)) return e;
    }
    return NULL;
}

// A JSON string as UTF-8; -1 for a value that isn't one, or is too long.
static int json_str(const char *p, char *out, size_t cap)
{
    size_t k = 0;
    if (*p++ != '"') return -1;
    for (; *p != '"'; p++) {
        if (!*p || k + 4 >= cap) return -1;
        if (*p != '\\') { out[k++] = *p; continue; }
        if (!*++p) return -1;
        if (*p != 'u') { out[k++] = *p == 'n' || *p == 't' || *p == 'r' ? ' ' : *p; continue; }
        unsigned u = 0;
        for (int i = 0; i < 4; i++) {
            int c = tolower((unsigned char)*++p);
            if (!isxdigit(c)) return -1;
            u = u * 16 + (unsigned)(isdigit(c) ? c - '0' : c - 'a' + 10);
        }
        if (!u || (u >= 0xD800 && u < 0xE000)) return -1;      // no Mac could give it either
        if (u < 0x80) out[k++] = (char)u;
        else if (u < 0x800) { out[k++] = (char)(0xC0 | u >> 6); out[k++] = (char)(0x80 | (u & 0x3F)); }
        else { out[k++] = (char)(0xE0 | u >> 12); out[k++] = (char)(0x80 | ((u >> 6) & 0x3F));
               out[k++] = (char)(0x80 | (u & 0x3F)); }
    }
    out[k] = '\0';
    return 0;
}

static int no(char *err, size_t cap, const char *why)
{
    snprintf(err, cap, "%s", why);
    return -1;
}

int cp_post(cp_list_t *l, const char *body, uint32_t now_s, char *err, size_t cap)
{
    const char *p = json_at(body, "id");
    unsigned long id = p ? strtoul(p, NULL, 10) : 0;
    int i = 0;
    while (i < l->n && l->r[i].id != id) i++;
    if (i == l->n) return no(err, cap, "That computer is no longer in the list.");
    cp_rec_t *r = &l->r[i];

    if ((p = json_at(body, "remove")) && !strncmp(p, "true", 4)) {
        forget(l, i, now_s, 1);
        l->dirty |= CP_DIRTY_PERSON;
        return 0;
    }

    char name[CP_NAME_MAX + 4], kind[24];
    const char *pn = json_at(body, "name"), *pk = json_at(body, "kind");
    int k = 0;
    if (!pn && !pk) return no(err, cap, "name, kind or remove");
    if (pn) {
        if (r->flags & CP_NAMED) return no(err, cap, "This computer gives its own name.");
        if (json_str(pn, name, sizeof name)) return no(err, cap, "That name is too long.");
    }
    if (pk) {
        if (r->flags & CP_KNOWN) return no(err, cap, "This computer’s model is already known.");
        if (json_str(pk, kind, sizeof kind)) kind[0] = '\0';
        for (k = 1; k < CP_BASILISK && strcmp(kind, k_kind[k]); k++) { }
        if (k == CP_BASILISK) return no(err, cap, "Unknown model.");       // an emulator's is its link's
    }
    if (pn) put(r->name, sizeof r->name, name);
    if (pk) {
        r->kind = (uint8_t)k;
        r->flags &= (uint8_t)~CP_READ;
    }
    if (r->name[0] || (r->kind && !(r->flags & CP_READ))) r->flags |= CP_KEPT;
    else r->flags &= (uint8_t)~CP_KEPT;
    l->dirty |= CP_DIRTY_PERSON;
    return 0;
}

// ------------------------------------------------------------- the blob
// 'C', version 1, last_id (4, little-endian), then each: id (4), where, port, kind, flags,
// key (6), the name's length and the name.

static void w32(uint8_t *b, uint32_t v) { for (int i = 0; i < 4; i++) b[i] = (uint8_t)(v >> (8 * i)); }
static uint32_t r32(const uint8_t *b) { return b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24; }

size_t cp_save(const cp_list_t *l, uint8_t *b, size_t cap)
{
    size_t k = 6;
    if (cap < k) return 0;
    b[0] = 'C';
    b[1] = 1;
    w32(b + 2, l->last_id);
    for (int i = 0; i < l->n; i++) {
        const cp_rec_t *r = &l->r[i];
        size_t nl = strlen(r->name);
        if (k + 15 + nl > cap) return 0;
        w32(b + k, r->id);
        b[k + 4] = r->where; b[k + 5] = r->port; b[k + 6] = r->kind; b[k + 7] = r->flags;
        memcpy(b + k + 8, r->key, CP_KEY);
        b[k + 14] = (uint8_t)nl;
        memcpy(b + k + 15, r->name, nl);
        k += 15 + nl;
    }
    return k;
}

int cp_load(cp_list_t *l, const uint8_t *b, size_t n)
{
    memset(l, 0, sizeof *l);
    if (n < 6 || b[0] != 'C' || b[1] != 1) return -1;
    l->last_id = r32(b + 2);
    for (size_t k = 6; k < n; ) {
        if (l->n == CP_MAX || n - k < 15 || b[k + 14] >= CP_NAME_MAX || n - k < 15u + b[k + 14] ||
            b[k + 4] >= CP_WHERE_N || b[k + 6] >= CP_KIND_N || !r32(b + k) || r32(b + k) > l->last_id) {
            memset(l, 0, sizeof *l);
            return -1;
        }
        cp_rec_t *r = &l->r[l->n++];
        r->id = r32(b + k);
        r->where = b[k + 4]; r->port = b[k + 5]; r->kind = b[k + 6]; r->flags = b[k + 7];
        memcpy(r->key, b + k + 8, CP_KEY);
        memcpy(r->name, b + k + 15, b[k + 14]);
        k += 15u + b[k + 14];
    }
    return 0;
}
