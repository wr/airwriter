// SPDX-License-Identifier: GPL-3.0-or-later
//
// Which printer a request is for (W-1082): the LaserWriter answers at its own
// resource, the ImageWriter everywhere else, as it always has.
#include "test_util.h"
#include "ipp_req.h"

static const char *const NONE[IPP_PRINTERS] = { NULL };

// W-1088: a slot per shared printer, the port printer's at every path it has
// always answered at, the others at their own; a path of the ipp/p<n> or
// ipp/laser shape that no printer holds is not found, never the port's.
static void test_route_slots(void)
{
    const char *res[IPP_PRINTERS] = { "ipp/print", "ipp/p3", NULL, "ipp/p5" };
    const char *legacy[IPP_PRINTERS] = { NULL, "ipp/laser", NULL, NULL };
    CHECK_EQ_INT(ipp_route("/ipp/p3", res, legacy), 1);
    CHECK_EQ_INT(ipp_route("/ipp/laser", res, legacy), 1);
    CHECK_EQ_INT(ipp_route("/ipp/p5", res, legacy), 3);
    CHECK_EQ_INT(ipp_route("/ipp/p5/2", res, legacy), 3);
    CHECK_EQ_INT(ipp_route("/ipp/p4", res, legacy), -1);
    CHECK_EQ_INT(ipp_route("/ipp/print", res, legacy), 0);
    CHECK_EQ_INT(ipp_route("/ipp/printer", res, legacy), 0);
    CHECK_EQ_INT(ipp_route("/", res, legacy), 0);
    const char *no_port[IPP_PRINTERS] = { NULL, "ipp/p3", NULL, NULL };
    CHECK_EQ_INT(ipp_route("/", no_port, NONE), -1);
    CHECK_EQ_INT(ipp_route("/ipp/print", no_port, NONE), -1);
    CHECK_EQ_INT(ipp_route("/ipp/p3", no_port, NONE), 1);
}

// W-1116: 33 slots for 32 shared printers, any mix of the port's records and AppleTalk
// printers (R14: slot 0 is the oldest port record's alone, so 32 others fit beside an empty
// slot 0); the last answers at its own path like the rest.
static void test_route_all(void)
{
    CHECK_EQ_INT(IPP_PRINTERS, 33);
    const char *res[IPP_PRINTERS] = { "ipp/print", "ipp/p3", "ipp/p4", "ipp/p5", "ipp/p6",
                                      "ipp/p7", "ipp/p8" };
    CHECK_EQ_INT(ipp_route("/ipp/p8", res, NONE), 6);
    CHECK_EQ_INT(ipp_route("/ipp/p8/1", res, NONE), 6);
    CHECK_EQ_INT(ipp_route("/ipp/p7", res, NONE), 5);
    CHECK_EQ_INT(ipp_route("/ipp/p6", res, NONE), 4);
    CHECK_EQ_INT(ipp_route("/ipp/p9", res, NONE), -1);
    CHECK_EQ_INT(ipp_route("/ipp/print", res, NONE), 0);
    // Six shared with no port record: slot 0 empty, slots 1-6 full.
    const char *six[IPP_PRINTERS] = { NULL, "ipp/p3", "ipp/p4", "ipp/p5", "ipp/p6", "ipp/p7",
                                      "ipp/p8" };
    CHECK_EQ_INT(ipp_route("/ipp/p8", six, NONE), 6);
    CHECK_EQ_INT(ipp_route("/ipp/p3", six, NONE), 1);
    CHECK_EQ_INT(ipp_route("/ipp/print", six, NONE), -1);
    CHECK_EQ_INT(ipp_route("/", six, NONE), -1);
    // All 32, in slots 1-32.
    static char path[IPP_PRINTERS][12];
    const char *all[IPP_PRINTERS] = { NULL };
    for (int i = 1; i < IPP_PRINTERS; i++) {
        snprintf(path[i], sizeof path[i], "ipp/p%d", i + 2);
        all[i] = path[i];
    }
    CHECK_EQ_INT(ipp_route("/ipp/p34", all, NONE), 32);
    CHECK_EQ_INT(ipp_route("/ipp/p3", all, NONE), 1);
    CHECK_EQ_INT(ipp_route("/ipp/p35", all, NONE), -1);
}

// W-1116 (R9): the oldest port record's slot answers at ipp/print and at its own ipp/p<id>,
// its legacy path, so a path a phone cached before the record became the oldest keeps
// routing; a slot-shaped path no slot holds is still not found, never slot 0's.
static void test_route_port_legacy(void)
{
    const char *res[IPP_PRINTERS] = { "ipp/print", "ipp/p4", NULL, NULL, NULL, NULL };
    const char *legacy[IPP_PRINTERS] = { "ipp/p2", NULL, NULL, NULL, NULL, NULL };
    CHECK_EQ_INT(ipp_route("/ipp/p2", res, legacy), 0);
    CHECK_EQ_INT(ipp_route("/ipp/p2/1", res, legacy), 0);
    CHECK_EQ_INT(ipp_route("/ipp/p2?x", res, legacy), 0);
    CHECK_EQ_INT(ipp_route("http://h.local:631/ipp/p2", res, legacy), 0);
    CHECK_EQ_INT(ipp_route("/ipp/p20", res, legacy), -1);
    CHECK_EQ_INT(ipp_route("/ipp/p4", res, legacy), 1);
    CHECK_EQ_INT(ipp_route("/ipp/p3", res, legacy), -1);
    CHECK_EQ_INT(ipp_route("/ipp/print", res, legacy), 0);
    CHECK_EQ_INT(ipp_route("/", res, legacy), 0);
    CHECK_EQ_INT(ipp_route("/ipp/p2", res, NONE), -1);            // no legacy path: not found
    const char *no_port[IPP_PRINTERS] = { NULL, "ipp/p4", NULL, NULL, NULL, NULL };
    CHECK_EQ_INT(ipp_route("/ipp/p2", no_port, legacy), -1);      // slot 0 empty: its legacy is nobody's
}

int main(void)
{
    const char *both[IPP_PRINTERS] = { "ipp/print", "ipp/laser" };
    const char *iw_only[IPP_PRINTERS] = { "ipp/print", NULL };

    test_route_slots();
    test_route_all();
    test_route_port_legacy();

    CHECK_EQ_INT(ipp_route("/ipp/print", both, NONE), 0);
    CHECK_EQ_INT(ipp_route("/", both, NONE), 0);
    CHECK_EQ_INT(ipp_route("/anything", both, NONE), 0);
    CHECK_EQ_INT(ipp_route("/ipp/printer", both, NONE), 0);
    CHECK_EQ_INT(ipp_route("/ipp/laser", both, NONE), 1);
    CHECK_EQ_INT(ipp_route("/ipp/laser/", both, NONE), 1);
    CHECK_EQ_INT(ipp_route("/ipp/laser/7", both, NONE), 1);
    CHECK_EQ_INT(ipp_route("/ipp/laser?x", both, NONE), 1);
    CHECK_EQ_INT(ipp_route("/ipp/laserwriter", both, NONE), 0);
    CHECK_EQ_INT(ipp_route("http://h.local:631/ipp/laser", both, NONE), 1);
    CHECK_EQ_INT(ipp_route("/ipp/laser", iw_only, NONE), -1);     // not shared: not found
    CHECK_EQ_INT(ipp_route("/ipp/print", iw_only, NONE), 0);

    TEST_END;
}
