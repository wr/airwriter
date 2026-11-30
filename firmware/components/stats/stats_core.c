// SPDX-License-Identifier: GPL-3.0-or-later
// Anonymous statistics (W-1161): the counters and the report. See stats_core.h.
#include "stats_core.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static const char *const WHY[STATS_WHY_N] = {
    "paper", "jam", "cartridge", "cover", "offline", "cut_short", "error",
};

void stats_reset(stats_t *t)
{
    memset(t, 0, sizeof *t);
    t->v = STATS_V;
}

void stats_seen_reset(stats_seen_t *seen)
{
    memset(seen, 0, sizeof *seen);
    seen->v = STATS_V;
}

static int ended(const char *s)
{
    return memchr(s, '\0', STATS_MODEL_MAX) != NULL;
}

int stats_valid(const stats_t *t)
{
    if (t->v != STATS_V) return 0;
    for (int i = 0; i < STATS_SLOTS; i++)
        if (!ended(t->s[i].model)) return 0;
    return 1;
}

int stats_seen_valid(const stats_seen_t *seen)
{
    if (seen->v != STATS_V || seen->n > STATS_SEEN) return 0;
    for (int i = 0; i < seen->n; i++)
        if (!ended(seen->e[i].model)) return 0;
    return 1;
}

// The model as the report carries it: nothing that needs escaping in JSON.
static void clean_model(char out[STATS_MODEL_MAX], const char *model)
{
    size_t n = 0;
    for (; model[n] && n < STATS_MODEL_MAX - 1; n++) {
        unsigned char c = (unsigned char)model[n];
        out[n] = c < 0x20 || c > 0x7E || c == '"' || c == '\\' ? '?' : (char)c;
    }
    out[n] = '\0';
}

static int seen_has(const stats_seen_t *seen, const char *model, int appletalk)
{
    for (int i = 0; i < seen->n; i++)
        if (seen->e[i].appletalk == appletalk && !strcmp(seen->e[i].model, model)) return 1;
    return 0;
}

static stats_slot_t *slot_of(stats_t *t, const char *model, int appletalk, int take)
{
    stats_slot_t *spare = NULL;
    for (int i = 0; i < STATS_SLOTS; i++) {
        stats_slot_t *s = &t->s[i];
        if (!s->model[0]) { if (!spare) spare = s; continue; }
        if (s->appletalk == appletalk && !strcmp(s->model, model)) return s;
    }
    if (!take || !spare) return NULL;
    memset(spare, 0, sizeof *spare);
    memcpy(spare->model, model, STATS_MODEL_MAX);
    spare->appletalk = (uint8_t)appletalk;
    return spare;
}

static void add(uint16_t *c, int n)
{
    if (n <= 0) return;
    *c = n >= STATS_SAT - *c ? STATS_SAT : (uint16_t)(*c + n);
}

void stats_job(stats_t *t, const stats_seen_t *seen, const char *model, int appletalk,
               int pages, stats_end_t end, stats_why_t why)
{
    if (!model || !model[0]) return;
    char m[STATS_MODEL_MAX];
    clean_model(m, model);
    appletalk = appletalk ? 1 : 0;
    stats_slot_t *s = slot_of(t, m, appletalk, 1);
    if (!s) return;
    add(&s->pages, pages);
    if (end == STATS_DONE) add(&s->done, 1);
    else if (end == STATS_CANCELED) add(&s->canceled, 1);
    else add(&s->failed[why >= 0 && why < STATS_WHY_N ? why : STATS_WHY_ERROR], 1);
    // A job that finished printed, whether or not its pages were counted (a
    // vintage Mac's are not). With the seen list full it could not be remembered as sent, and
    // would go as first with every report: it is not first at all.
    if ((pages > 0 || end == STATS_DONE) && seen->n < STATS_SEEN && !seen_has(seen, m, appletalk))
        s->first = 1;
}

static int slot_empty(const stats_slot_t *s)
{
    if (s->first || s->pages || s->done || s->canceled) return 0;
    for (int w = 0; w < STATS_WHY_N; w++)
        if (s->failed[w]) return 0;
    return 1;
}

// Appends at *n; 0 once the buffer is full, and every later call stays 0.
static int put(char *out, size_t cap, size_t *n, const char *fmt, ...)
    __attribute__((format(printf, 4, 5)));
static int put(char *out, size_t cap, size_t *n, const char *fmt, ...)
{
    if (*n >= cap) return 0;
    va_list ap;
    va_start(ap, fmt);
    int w = vsnprintf(out + *n, cap - *n, fmt, ap);
    va_end(ap);
    if (w < 0 || (size_t)w >= cap - *n) { *n = cap; return 0; }
    *n += (size_t)w;
    return 1;
}

int stats_body(const stats_t *t, const char *fw, const char *board, char *out, size_t cap)
{
    char f[STATS_MODEL_MAX], b[STATS_MODEL_MAX];
    clean_model(f, fw ? fw : "");
    clean_model(b, board ? board : "");
    size_t n = 0;
    put(out, cap, &n, "{\"v\":%d,\"fw\":\"%s\",\"board\":\"%s\",\"last\":%lu,\"printers\":[",
        STATS_V, f, b, (unsigned long)t->last_day);
    int any = 0;
    for (int i = 0; i < STATS_SLOTS; i++) {
        const stats_slot_t *s = &t->s[i];
        if (!s->model[0] || slot_empty(s)) continue;
        put(out, cap, &n, "%s{\"model\":\"%s\",\"conn\":\"%s\",\"first\":%s,\"pages\":%u,"
            "\"done\":%u,\"canceled\":%u,\"failed\":{", any ? "," : "", s->model,
            s->appletalk ? "appletalk" : "port", s->first ? "true" : "false",
            (unsigned)s->pages, (unsigned)s->done, (unsigned)s->canceled);
        int anyw = 0;
        for (int w = 0; w < STATS_WHY_N; w++) {
            if (!s->failed[w]) continue;
            put(out, cap, &n, "%s\"%s\":%u", anyw ? "," : "", WHY[w], (unsigned)s->failed[w]);
            anyw = 1;
        }
        put(out, cap, &n, "}}");
        any = 1;
    }
    return put(out, cap, &n, "]}") ? (int)n : -1;
}

static void sub(uint16_t *c, uint16_t n)
{
    *c = *c > n ? (uint16_t)(*c - n) : 0;
}

int stats_sent(stats_t *t, stats_seen_t *seen, const stats_t *sent, uint32_t day)
{
    int changed = 0;
    t->last_day = day;
    for (int i = 0; i < STATS_SLOTS; i++) {
        const stats_slot_t *o = &sent->s[i];
        if (!o->model[0]) continue;
        if (o->first && !seen_has(seen, o->model, o->appletalk) && seen->n < STATS_SEEN) {
            memcpy(seen->e[seen->n].model, o->model, STATS_MODEL_MAX);
            seen->e[seen->n].appletalk = o->appletalk;
            seen->n++;
            changed = 1;
        }
        stats_slot_t *s = slot_of(t, o->model, o->appletalk, 0);
        if (!s) continue;
        sub(&s->pages, o->pages);
        sub(&s->done, o->done);
        sub(&s->canceled, o->canceled);
        for (int w = 0; w < STATS_WHY_N; w++) sub(&s->failed[w], o->failed[w]);
        if (o->first) s->first = 0;
        if (slot_empty(s)) memset(s, 0, sizeof *s);
    }
    return changed;
}

int stats_parse_day(const char *json, uint32_t *day)
{
    const char *p = json ? strstr(json, "\"day\"") : NULL;
    if (!p) return 0;
    p += 5;
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
    if (*p++ != ':') return 0;
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
    uint32_t v = 0;
    int digits = 0;
    for (; *p >= '0' && *p <= '9' && digits < 9; p++, digits++) v = v * 10 + (uint32_t)(*p - '0');
    if (!digits || (*p >= '0' && *p <= '9') || v == 0) return 0;
    *day = v;
    return 1;
}

stats_why_t stats_why_of(int fault, int offline, int sender_gone)
{
    // pr_fault_t: none, paper, jam, cartridge, cartridge jam, ink, cover, waste, other.
    switch (fault) {
        case 1: return STATS_WHY_PAPER;
        case 2: case 4: return STATS_WHY_JAM;
        case 3: case 5: return STATS_WHY_CARTRIDGE;
        case 6: return STATS_WHY_COVER;
        case 7: case 8: return STATS_WHY_ERROR;
        default: break;
    }
    if (offline) return STATS_WHY_OFFLINE;
    return sender_gone ? STATS_WHY_CUT_SHORT : STATS_WHY_ERROR;
}
