// SPDX-License-Identifier: GPL-3.0-or-later
// Host test for the settings page's Print Jobs (jobs_core).
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "jobs_core.h"

static jobs_t J;
static char B[JOBS_JSON_MAX];

static const char *from(const char *agent, const char *user)
{
    static char b[JOBS_FROM_MAX];
    jobs_from_client(agent, user, b, sizeof b);
    return b;
}

int main(void)
{
    assert(jobs_json(&J, 0, B, sizeof B) > 0);
    assert(!strcmp(B, "{\"now\":null,\"recent\":[]}"));

    // One job through: its pages only rise, and its end counts once.
    uint32_t id = jobs_core_start(&J, 3, "ImageWriter II", "a \"b\"\\\n", "Mac (anna)");
    assert(id == 1);
    jobs_core_pages(&J, 2);
    jobs_core_pages(&J, 1);
    jobs_json(&J, 5, B, sizeof B);
    assert(!strcmp(B, "{\"now\":{\"id\":1,\"printer\":3,\"pages\":2,\"printer_name\":\"ImageWriter II\","
                      "\"name\":\"a \\\"b\\\"\\\\ \",\"from\":\"Mac (anna)\",\"state\":\"printing\"},\"recent\":[]}"));
    assert(!jobs_core_cancel(&J, 0) && !jobs_core_cancel(&J, 2));
    assert(jobs_core_cancel(&J, 1) && !jobs_core_cancel(&J, 1));
    jobs_json(&J, 5, B, sizeof B);
    assert(strstr(B, "\"canceling\""));
    jobs_core_end(&J, JOBS_CANCELED, 0, "paper", 10);
    jobs_core_end(&J, JOBS_FAILED, 9, "paper", 11);
    jobs_core_pages(&J, 9);
    assert(J.n == 1 && !J.now.id && J.past[0].pages == 2);
    jobs_json(&J, 70, B, sizeof B);
    assert(strstr(B, "\"state\":\"canceled\",\"ago\":60}") && !strstr(B, "why"));
    assert(!jobs_core_cancel(&J, 1));

    // PrintKit's name is the same on a phone and a Mac; only a Mac's job has an account.
    const char *pk = "com.apple.PrintKit.PrinterTool/327.1 CFNetwork/3896.300.71.2.4 Darwin/27.3.0";
    assert(!strcmp(from(pk, ""), "iOS device") && !strcmp(from(pk, "mobile"), "iOS device"));
    assert(!strcmp(from(pk, "anna"), "Mac (anna)"));

    const char *cups = "CUPS/2.3.4 (macOS 27.3; arm64) IPP/2.0";
    assert(!strcmp(jobs_doc_name(cups, "332 - Letter"), "Letter"));
    assert(!strcmp(jobs_doc_name(cups, "2026 plan"), "2026 plan") && !strcmp(jobs_doc_name(cups, " - x"), " - x"));
    assert(!strcmp(jobs_doc_name(pk, "332 - Letter"), "332 - Letter") && !*jobs_doc_name(NULL, NULL));

    // One that was no job is not kept.
    jobs_core_start(&J, 0, NULL, NULL, NULL);
    jobs_core_drop(&J);
    jobs_core_end(&J, JOBS_DONE, 1, NULL, 12);
    assert(J.n == 1);

    // The newest JOBS_KEEP, newest first, and the longest answer fits.
    char big[300];
    memset(big, '"', sizeof big - 1);
    big[sizeof big - 1] = '\0';
    for (int i = 0; i < JOBS_KEEP + 5; i++) {
        jobs_core_start(&J, 2147483647, big, big, big);
        jobs_core_end(&J, JOBS_FAILED, 2147483647, "cartridge", 0);
    }
    uint32_t last = jobs_core_start(&J, 2147483647, big, big, big);
    J.now.id = J.last_id = 4294967295u;
    assert(J.n == JOBS_KEEP && J.past[0].id == last - 1 && J.past[JOBS_KEEP - 1].id == last - JOBS_KEEP);
    assert(jobs_json(&J, 4294967295u, B, sizeof B) > 0);
    char small[40];
    assert(jobs_json(&J, 0, small, sizeof small) == -1 && !small[0]);
    jobs_core_clear(&J);
    assert(!J.n && J.now.id);
    assert(jobs_core_start(&J, 1, "", "", "") == 1);        // an id is never 0

    // A name is cut at a whole character, and one that came cut loses the piece.
    char e[JOBS_NAME_MAX + 2];
    memset(e, 'x', sizeof e);
    memcpy(e + JOBS_NAME_MAX - 2, "\xC3\xA9", 3);            // é across the end
    jobs_core_start(&J, 1, "caf\xC3", e, "\xF0\x9F\x96\xA8");
    assert(!strcmp(J.now.pname, "caf") && strlen(J.now.name) == JOBS_NAME_MAX - 2);
    assert(!strcmp(J.now.from, "\xF0\x9F\x96\xA8"));

    assert(!strcmp(from("CUPS/2.3.4 (macOS 27.3; arm64) IPP/2.0", "anna"), "Mac (anna)"));
    assert(!strcmp(from("CUPS/2.3.4 (macOS 27.3; arm64) IPP/2.0", ""), "Mac"));
    assert(!strcmp(from("x (iPhone; like Mac OS X)", "mobile"), "iPhone"));
    assert(!strcmp(from("CUPS/2.3.4 (iOS 26.1; arm64) IPP/2.0", "mobile"), "iOS device"));
    assert(!strcmp(from("CUPS/2.4 (Linux 6.1; x86_64)", "root"), "Linux computer"));
    assert(!strcmp(from("", "anna"), "anna"));
    assert(!strcmp(from(NULL, NULL), "AirPrint"));
    assert(!strcmp(from("something", "anonymous"), "AirPrint"));

    assert(jobs_parse("{\"cancel\":12}", &id) == 1 && id == 12);
    assert(jobs_parse("{\"cancel\":\"x\"}", &id) == 0);
    assert(jobs_parse("{\"clear\": true}", &id) == 2);
    assert(jobs_parse("{\"clear\":false}", &id) == 0 && jobs_parse("{}", &id) == 0);
    puts("jobs: ok");
    return 0;
}
