// SPDX-License-Identifier: GPL-3.0-or-later
// Host test for the statistics core (stats_core, W-1161): what a job counts,
// the report, what an accepted report takes away, and that no name a person
// typed can reach a report.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "stats_core.h"
#include "printers_core.h"

static stats_t T;
static stats_seen_t SEEN;
static char B[STATS_BODY_MAX];

static void fresh(void)
{
    stats_reset(&T);
    stats_seen_reset(&SEEN);
}

static const char *body(void)
{
    int n = stats_body(&T, "v0.6.0", "rev-a", B, sizeof B);
    assert(n > 0 && (size_t)n == strlen(B));
    return B;
}

static void counting(void)
{
    fresh();
    assert(stats_valid(&T) && stats_seen_valid(&SEEN));
    assert(!strcmp(body(), "{\"v\":1,\"fw\":\"v0.6.0\",\"board\":\"rev-a\",\"last\":0,"
                           "\"printers\":[]}"));

    stats_job(&T, &SEEN, "ImageWriter II", 0, 3, STATS_DONE, 0);
    stats_job(&T, &SEEN, "ImageWriter II", 0, 2, STATS_DONE, 0);
    stats_job(&T, &SEEN, "ImageWriter II", 0, 1, STATS_CANCELED, 0);
    stats_job(&T, &SEEN, "ImageWriter II", 0, 0, STATS_FAILED, STATS_WHY_PAPER);
    assert(!strcmp(body(), "{\"v\":1,\"fw\":\"v0.6.0\",\"board\":\"rev-a\",\"last\":0,"
        "\"printers\":[{\"model\":\"ImageWriter II\",\"conn\":\"port\",\"first\":true,"
        "\"pages\":6,\"done\":2,\"canceled\":1,\"failed\":{\"paper\":1}}]}"));

    // The same model on AppleTalk is an entry of its own.
    stats_job(&T, &SEEN, "ImageWriter II", 1, 0, STATS_FAILED, STATS_WHY_OFFLINE);
    assert(strstr(body(), "{\"model\":\"ImageWriter II\",\"conn\":\"appletalk\",\"first\":false,"
                          "\"pages\":0,\"done\":0,\"canceled\":0,\"failed\":{\"offline\":1}}"));
    // A job that failed before a page is not a first print; one that finished is, pages
    // counted or not (a vintage Mac's are not).
    stats_job(&T, &SEEN, "ImageWriter II", 1, 0, STATS_DONE, 0);
    assert(strstr(body(), "\"conn\":\"appletalk\",\"first\":true"));

    // Nothing counts under no model, and a reason out of range is an error.
    fresh();
    stats_job(&T, &SEEN, NULL, 0, 1, STATS_DONE, 0);
    stats_job(&T, &SEEN, "", 0, 1, STATS_DONE, 0);
    assert(strstr(body(), "\"printers\":[]"));
    stats_job(&T, &SEEN, "StyleWriter II", 0, 0, STATS_FAILED, (stats_why_t)99);
    assert(strstr(body(), "\"failed\":{\"error\":1}"));
}

static void saturation(void)
{
    fresh();
    stats_job(&T, &SEEN, "ImageWriter II", 0, 65000, STATS_DONE, 0);
    stats_job(&T, &SEEN, "ImageWriter II", 0, 65000, STATS_DONE, 0);
    stats_job(&T, &SEEN, "ImageWriter II", 0, -5, STATS_DONE, 0);
    assert(T.s[0].pages == STATS_SAT && T.s[0].done == 3);
    T.s[0].done = STATS_SAT;
    stats_job(&T, &SEEN, "ImageWriter II", 0, 1, STATS_DONE, 0);
    assert(T.s[0].done == STATS_SAT);
}

static void slots(void)
{
    fresh();
    char m[16];
    for (int i = 0; i < STATS_SLOTS + 1; i++) {
        snprintf(m, sizeof m, "Printer %d", i);
        stats_job(&T, &SEEN, m, 1, 1, STATS_DONE, 0);
    }
    assert(strstr(body(), "Printer 5") && !strstr(B, "Printer 6"));

    // Six slots as full as they get still fit the buffer and the server's 2 KB.
    fresh();
    for (int i = 0; i < STATS_SLOTS; i++) {
        char big[40];
        memset(big, 'A' + i, sizeof big);
        big[sizeof big - 1] = '\0';
        stats_job(&T, &SEEN, big, 1, STATS_SAT, STATS_DONE, 0);
        stats_slot_t *s = &T.s[i];
        assert(strlen(s->model) == STATS_MODEL_MAX - 1);
        s->done = s->canceled = STATS_SAT;
        for (int w = 0; w < STATS_WHY_N; w++) s->failed[w] = STATS_SAT;
    }
    T.last_day = 4000000000u;
    int n = stats_body(&T, "v99.99.99-123-g0123456789ab-dirty", "2026.11-lc", B, sizeof B);
    assert(n > 0 && n < 2000);
    char small[200];
    assert(stats_body(&T, "v0.6.0", "rev-a", small, sizeof small) == -1);
}

// Review focus 1: what a person typed never reaches a report. The core takes only a model, so
// the record's other strings have no way in; a product name a printer made up is cut and
// cleaned.
static void names(void)
{
    fresh();
    pr_rec_t r;
    memset(&r, 0, sizeof r);
    strcpy(r.name, "Dad's ImageWriter");
    memcpy(r.nbp, "\x0bRiley House", 12);
    strcpy(r.lw.product, "LaserWriter \"II\" NT\\x\x01\xC3\xA9 and a name far too long to send");
    stats_job(&T, &SEEN, pr_model_name(PR_MODEL_IW2), 0, 1, STATS_DONE, 0);
    stats_job(&T, &SEEN, r.lw.product, 1, 1, STATS_DONE, 0);
    const char *b = body();
    assert(!strstr(b, "Dad") && !strstr(b, "Riley"));
    assert(strstr(b, "\"model\":\"LaserWriter ?II? NT?x??? and a n\""));
    for (const char *p = b; *p; p++) assert((unsigned char)*p >= 0x20 && (unsigned char)*p < 0x7F);
    // Every model the board names is one the report can carry whole.
    for (int m = PR_MODEL_IW2; m <= PR_MODEL_SEL300; m++) {
        const char *n = pr_model_name(m);
        assert(n && n[0] && strlen(n) < STATS_MODEL_MAX);
        fresh();
        stats_job(&T, &SEEN, n, 0, 1, STATS_DONE, 0);
        assert(!strcmp(T.s[0].model, n));
    }
}

static void sent(void)
{
    fresh();
    stats_job(&T, &SEEN, "ImageWriter II", 0, 4, STATS_DONE, 0);
    stats_job(&T, &SEEN, "Color StyleWriter 2500", 0, 1, STATS_FAILED, STATS_WHY_JAM);
    stats_t snap = T;
    // Review focus 2: a job ends while the report is on its way.
    stats_job(&T, &SEEN, "ImageWriter II", 0, 2, STATS_DONE, 0);
    stats_job(&T, &SEEN, "LaserWriter II NT", 1, 5, STATS_DONE, 0);
    assert(stats_sent(&T, &SEEN, &snap, 20421) == 1);
    assert(T.last_day == 20421 && SEEN.n == 2);
    const char *b = body();
    assert(strstr(b, "\"last\":20421"));
    assert(strstr(b, "{\"model\":\"ImageWriter II\",\"conn\":\"port\",\"first\":false,\"pages\":2,"
                     "\"done\":1,\"canceled\":0,\"failed\":{}}"));
    assert(!strstr(b, "StyleWriter"));
    assert(strstr(b, "{\"model\":\"LaserWriter II NT\",\"conn\":\"appletalk\",\"first\":true,"
                     "\"pages\":5,"));

    // Review focus 3: a report that failed changes nothing, so it all goes again, first too.
    snap = T;
    char before[STATS_BODY_MAX];
    strcpy(before, body());
    assert(!strcmp(before, body()));
    assert(stats_sent(&T, &SEEN, &snap, 20422) == 1);
    assert(strstr(body(), "\"last\":20422,\"printers\":[]"));
    assert(SEEN.n == 3);

    // A model already seen is never first again, and a slot freed is taken again.
    stats_job(&T, &SEEN, "ImageWriter II", 0, 1, STATS_DONE, 0);
    assert(strstr(body(), "\"first\":false"));
    snap = T;
    assert(stats_sent(&T, &SEEN, &snap, 20423) == 0);
    for (int i = 0; i < STATS_SLOTS; i++) assert(!T.s[i].model[0]);

    // An empty report still moves the day.
    snap = T;
    assert(stats_sent(&T, &SEEN, &snap, 20424) == 0 && T.last_day == 20424);

    // A full seen list: a new model is never first, or it would be with every report.
    fresh();
    SEEN.n = STATS_SEEN;
    for (int i = 0; i < STATS_SEEN; i++) snprintf(SEEN.e[i].model, STATS_MODEL_MAX, "M%d", i);
    stats_job(&T, &SEEN, "ImageWriter LQ", 0, 1, STATS_DONE, 0);
    stats_job(&T, &SEEN, "M3", 0, 1, STATS_DONE, 0);
    assert(T.s[0].first == 0 && T.s[1].first == 0);
    snap = T;
    stats_job(&T, &SEEN, "ImageWriter LQ", 0, 1, STATS_DONE, 0);
    assert(stats_sent(&T, &SEEN, &snap, 5) == 0 && SEEN.n == STATS_SEEN);
    assert(T.s[0].first == 0 && T.s[0].pages == 1);
}

static void stored(void)
{
    fresh();
    T.v = 2;
    assert(!stats_valid(&T));
    fresh();
    memset(T.s[2].model, 'x', STATS_MODEL_MAX);
    assert(!stats_valid(&T));
    SEEN.n = STATS_SEEN + 1;
    assert(!stats_seen_valid(&SEEN));
    SEEN.n = 1;
    memset(SEEN.e[0].model, 'x', STATS_MODEL_MAX);
    assert(!stats_seen_valid(&SEEN));
}

static void day(void)
{
    uint32_t d = 7;
    assert(stats_parse_day("{\"day\":20421}", &d) == 1 && d == 20421);
    assert(stats_parse_day("{ \"day\" : 3 }", &d) == 1 && d == 3);
    assert(stats_parse_day("{\"day\":0}", &d) == 0 && d == 3);
    assert(stats_parse_day("{\"day\":-4}", &d) == 0);
    assert(stats_parse_day("{\"day\":\"12\"}", &d) == 0);
    assert(stats_parse_day("{\"day\":12345678901}", &d) == 0);
    assert(stats_parse_day("<html>502</html>", &d) == 0);
    assert(stats_parse_day("", &d) == 0 && stats_parse_day(NULL, &d) == 0);
}

static void why(void)
{
    assert(stats_why_of(PR_FAULT_PAPER, 0, 0) == STATS_WHY_PAPER);
    assert(stats_why_of(PR_FAULT_JAM, 0, 0) == STATS_WHY_JAM);
    assert(stats_why_of(PR_FAULT_CART_JAM, 0, 0) == STATS_WHY_JAM);
    assert(stats_why_of(PR_FAULT_CARTRIDGE, 0, 0) == STATS_WHY_CARTRIDGE);
    assert(stats_why_of(PR_FAULT_INK, 0, 0) == STATS_WHY_CARTRIDGE);
    assert(stats_why_of(PR_FAULT_COVER, 0, 0) == STATS_WHY_COVER);
    assert(stats_why_of(PR_FAULT_WASTE, 0, 0) == STATS_WHY_ERROR);
    assert(stats_why_of(PR_FAULT_OTHER, 0, 0) == STATS_WHY_ERROR);
    assert(PR_FAULT_OTHER == 8);        // a new fault needs a line in stats_why_of
    // The printer's own word comes first; then its silence; then the sender going away (a
    // phone gives up on a LaserWriter that isn't there: that is the printer, not the phone).
    assert(stats_why_of(PR_FAULT_PAPER, 1, 1) == STATS_WHY_PAPER);
    assert(stats_why_of(PR_FAULT_NONE, 1, 1) == STATS_WHY_OFFLINE);
    assert(stats_why_of(PR_FAULT_NONE, 1, 0) == STATS_WHY_OFFLINE);
    assert(stats_why_of(PR_FAULT_NONE, 0, 1) == STATS_WHY_CUT_SHORT);
    assert(stats_why_of(PR_FAULT_NONE, 0, 0) == STATS_WHY_ERROR);
}

int main(void)
{
    counting();
    saturation();
    slots();
    names();
    sent();
    stored();
    day();
    why();
    printf("ok  stats: counting, the report, an accepted report, names, the day, reasons\n");
    return 0;
}
