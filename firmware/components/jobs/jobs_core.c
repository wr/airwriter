// SPDX-License-Identifier: GPL-3.0-or-later
#include "jobs_core.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Cut at a whole UTF-8 character: a name cut inside one is not valid JSON.
static void put(char *dst, size_t cap, const char *src)
{
    size_t n = src ? strlen(src) : 0;
    if (n >= cap) n = cap - 1;
    // The last character's first byte, and whether all of it is here. A name may have come
    // cut already (IPP's own limit), so this looks at every one.
    size_t at = n;
    while (at && ((unsigned char)src[at - 1] & 0xC0) == 0x80) at--;
    if (at) {
        unsigned char c = (unsigned char)src[at - 1];
        size_t want = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
        if (n - (at - 1) < want) n = at - 1;
    }
    if (n) memcpy(dst, src, n);
    dst[n] = '\0';
}

uint32_t jobs_core_start(jobs_t *j, int printer, const char *pname, const char *name, const char *from)
{
    memset(&j->now, 0, sizeof j->now);
    if (!++j->last_id) j->last_id = 1;
    j->now.id = j->last_id;
    j->now.printer = printer;
    put(j->now.pname, sizeof j->now.pname, pname);
    put(j->now.name, sizeof j->now.name, name);
    put(j->now.from, sizeof j->now.from, from);
    return j->now.id;
}

void jobs_core_pages(jobs_t *j, int pages)
{
    if (j->now.id && pages > j->now.pages) j->now.pages = pages;
}

void jobs_core_end(jobs_t *j, jobs_state_t state, int pages, const char *why, uint32_t now_s)
{
    if (!j->now.id) return;
    jobs_core_pages(j, pages);
    j->now.state = (uint8_t)state;
    j->now.canceling = 0;
    j->now.why = state == JOBS_FAILED ? why : NULL;
    j->now.ended_s = now_s;
    if (j->n < JOBS_KEEP) j->n++;
    memmove(&j->past[1], &j->past[0], (size_t)(j->n - 1) * sizeof j->past[0]);
    j->past[0] = j->now;
    j->now.id = 0;
}

void jobs_core_drop(jobs_t *j) { j->now.id = 0; }

int jobs_core_cancel(jobs_t *j, uint32_t id)
{
    if (!id || j->now.id != id || j->now.canceling) return 0;
    j->now.canceling = 1;
    return 1;
}

void jobs_core_clear(jobs_t *j)
{
    memset(j->past, 0, sizeof j->past);
    j->n = 0;
}

typedef struct { char *p; size_t left; int bad; } out_t;

static void raw(out_t *o, const char *s)
{
    size_t n = strlen(s);
    if (o->bad || n >= o->left) { o->bad = 1; return; }
    memcpy(o->p, s, n + 1);
    o->p += n;
    o->left -= n;
}

static void str(out_t *o, const char *key, const char *s)
{
    char b[3] = { 0 };
    raw(o, key);
    raw(o, "\"");
    for (; *s; s++) {
        int esc = *s == '"' || *s == '\\';
        b[0] = esc ? '\\' : (unsigned char)*s < 0x20 || *s == 0x7f ? ' ' : *s;
        b[1] = esc ? *s : '\0';
        raw(o, b);
    }
    raw(o, "\"");
}

static void rec(out_t *o, const jobs_rec_t *r, uint32_t now_s)
{
    static const char *const st[] = { "printing", "done", "canceled", "failed" };
    char b[64];
    snprintf(b, sizeof b, "{\"id\":%lu,\"printer\":%d,\"pages\":%d", (unsigned long)r->id,
             r->printer, r->pages);
    raw(o, b);
    str(o, ",\"printer_name\":", r->pname);
    str(o, ",\"name\":", r->name);
    str(o, ",\"from\":", r->from);
    str(o, ",\"state\":", r->canceling ? "canceling" : st[r->state]);
    if (r->why) str(o, ",\"why\":", r->why);
    if (r->state != JOBS_PRINTING) {
        snprintf(b, sizeof b, ",\"ago\":%lu", (unsigned long)(now_s - r->ended_s));
        raw(o, b);
    }
    raw(o, "}");
}

int jobs_json(const jobs_t *j, uint32_t now_s, char *out, size_t cap)
{
    if (!cap) return -1;
    out_t o = { out, cap, 0 };
    out[0] = '\0';
    raw(&o, "{\"now\":");
    if (j->now.id) rec(&o, &j->now, now_s);
    else raw(&o, "null");
    raw(&o, ",\"recent\":[");
    for (int i = 0; i < j->n; i++) {
        if (i) raw(&o, ",");
        rec(&o, &j->past[i], now_s);
    }
    raw(&o, "]}");
    if (o.bad) { out[0] = '\0'; return -1; }
    return (int)(o.p - out);
}

void jobs_from_client(const char *agent, const char *user, char *out, size_t cap)
{
    // macOS 27 sends "CUPS/2.3.4 (macOS 27.3; arm64) IPP/2.0". The phones come first: iOS's
    // own words have had "like Mac OS X" in them.
    static const struct { const char *has, *is; int computer; } k[] = {
        { "iPad", "iPad", 0 }, { "iPhone", "iPhone", 0 }, { "iOS", "iOS device", 0 },
        { "Android", "Android", 0 }, { "macOS", "Mac", 1 }, { "Mac OS", "Mac", 1 },
        { "Windows", "Windows PC", 1 }, { "Linux", "Linux computer", 1 },
    };
    // What clients send for nobody in particular.
    static const char *const nobody[] = { "", "anonymous", "mobile", "guest", "unknown", "root" };
    if (!agent) agent = "";
    if (!user) user = "";
    for (size_t i = 0; i < sizeof nobody / sizeof nobody[0]; i++)
        if (!strcmp(user, nobody[i])) { user = ""; break; }
    // Apple's PrintKit names itself the same on an iPhone, an iPad and a Mac ("com.apple.PrintKit
    // .PrinterTool/327.1 CFNetwork/... Darwin/27.3.0"). A Mac's job has a person's account; a
    // phone's has none.
    if (strstr(agent, "PrintKit")) agent = *user ? "macOS" : "iOS";
    char b[JOBS_FROM_MAX + 32];
    snprintf(b, sizeof b, "%s", *user ? user : "AirPrint");
    for (size_t i = 0; i < sizeof k / sizeof k[0]; i++) {
        if (!strstr(agent, k[i].has)) continue;
        if (k[i].computer && *user) snprintf(b, sizeof b, "%s (%s)", k[i].is, user);
        else snprintf(b, sizeof b, "%s", k[i].is);
        break;
    }
    put(out, cap, b);
}

const char *jobs_doc_name(const char *agent, const char *name)
{
    if (!name) return "";
    if (!agent || strncmp(agent, "CUPS/", 5)) return name;
    const char *p = name;
    while (*p >= '0' && *p <= '9') p++;
    return p > name && !strncmp(p, " - ", 3) ? p + 3 : name;
}

int jobs_parse(const char *body, uint32_t *id)
{
    const char *p = strstr(body, "\"cancel\":");
    if (p) {
        unsigned long v = strtoul(p + 9, NULL, 10);
        *id = (uint32_t)v;
        return v ? 1 : 0;
    }
    p = strstr(body, "\"clear\":");
    if (!p) return 0;
    p += 8;
    while (*p == ' ') p++;
    return strncmp(p, "true", 4) ? 0 : 2;
}
