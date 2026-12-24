// SPDX-License-Identifier: GPL-3.0-or-later
// Host test for the settings page's Computers (computers_core).
#include <stdio.h>
#include <string.h>
#include "computers_core.h"
#include "test_util.h"

static cp_list_t L;
static char B[CP_JSON_MAX], E[96];

static cp_item_t item(uint8_t key, const char *name, uint32_t ago)
{
    cp_item_t it = { .key = { key }, .ago_s = ago };
    snprintf(it.name, sizeof it.name, "%s", name);
    snprintf(it.addr, sizeof it.addr, "Node %u", key);
    return it;
}
static void hear1(cp_where_t w, int port, cp_item_t it, uint32_t now) { cp_hear(&L, w, port, &it, 1, now); }
static int post(const char *body, uint32_t now) { E[0] = 0; return cp_post(&L, body, now, E, sizeof E); }
static void fresh(void) { memset(&L, 0, sizeof L); }

static void test_json(void)
{
    fresh();
    CHECK(cp_json(&L, 0, B, sizeof B) > 0);
    CHECK(!strcmp(B, "{\"computers\":[]}"));
    hear1(CP_CABLE, 2, item(83, "A \"b\"\\", 5), 100);
    cp_json(&L, 110, B, sizeof B);
    CHECK(!strcmp(B, "{\"computers\":[{\"id\":1,\"name\":\"A \\\"b\\\"\\\\\",\"kind\":\"\",\"where\":\"cable\","
                     "\"port\":2,\"addr\":\"Node 83\",\"ago\":15,\"named\":true,\"known\":false}]}"));
    CHECK_EQ_INT(cp_json(&L, 110, B, 40), -1);
    // The longest list there can be fits.
    fresh();
    char big[CP_NAME_MAX];
    memset(big, '"', sizeof big - 1);
    big[sizeof big - 1] = 0;
    for (int i = 0; i < CP_MAX; i++) {
        big[0] = (char)('A' + i);
        hear1(CP_CABLE, 2, item((uint8_t)(i + 1), big, 0), 4000000000u);
    }
    CHECK_EQ_INT(L.n, CP_MAX);
    CHECK(cp_json(&L, 4000000000u, B, sizeof B) > 0);
    static uint8_t blob[CP_BLOB_MAX];
    CHECK_EQ_INT(cp_save(&L, blob, sizeof blob), sizeof blob);
}

// A Mac restarted at another node is heard before it gives its name: one row in the end.
static void test_cable(void)
{
    fresh();
    hear1(CP_CABLE, 0, item(83, "SE/30", 0), 100);
    CHECK_EQ_INT(L.dirty, CP_DIRTY_HEARD);
    L.dirty = 0;
    for (uint32_t t = 101; t < 200; t++) hear1(CP_CABLE, 0, item(83, "SE/30", t - 100), t);
    CHECK_EQ_INT(L.dirty, 0);                           // heard again writes nothing
    CHECK_EQ_INT(L.r[0].heard_s, 100);
    cp_item_t two[2] = { item(12, "", 0), item(83, "SE/30", 200) };
    cp_hear(&L, CP_CABLE, 0, two, 2, 300);
    CHECK_EQ_INT(L.n, 2);
    CHECK(!post("{\"id\":2,\"kind\":\"mac-compact\"}", 300));
    two[0] = item(12, "SE/30", 0);
    two[1].ago_s = 260;                                 // its old node, still listed by the link
    cp_hear(&L, CP_CABLE, 0, two, 2, 360);
    CHECK_EQ_INT(L.r[0].id, 1);
    CHECK_EQ_INT(L.r[0].kind, CP_MAC_COMPACT);
    CHECK_EQ_INT(L.n, 1);
    CHECK_EQ_INT(L.r[0].key[0], 12);

    // Its name lapses while it is still heard: the same row. Another name at its node: another.
    hear1(CP_CABLE, 0, item(12, "", 0), 500);
    CHECK_EQ_INT(L.n, 1);
    hear1(CP_CABLE, 0, item(12, "LC", 0), 600);
    CHECK_EQ_INT(L.n, 2);
    // Long quiet, then someone nameless there: not the SE/30.
    fresh();
    hear1(CP_CABLE, 0, item(83, "SE/30", 0), 100);
    hear1(CP_CABLE, 0, item(83, "", 0), 5000);
    CHECK_EQ_INT(L.n, 2);
}

// Board 1, 2026-12-23: a Mac heard at 83, then at 69, where it gave its name. One row.
static void test_restart_node(void)
{
    fresh();
    hear1(CP_CABLE, 0, item(83, "", 0), 1000);
    cp_item_t two[2] = { item(69, "", 0), item(83, "", 36) };
    cp_hear(&L, CP_CABLE, 0, two, 2, 1036);
    CHECK_EQ_INT(L.n, 2);
    for (uint32_t t = 1040; t < 1600; t++) {            // the link lists 83 for 10 minutes
        two[0] = item(69, "SE/30", t % 30);
        two[1].ago_s = t - 1000;
        two[1].mute = t >= 1070;                        // its checks go unanswered: only then
        cp_hear(&L, CP_CABLE, 0, two, 2, t);
        CHECK_EQ_INT(L.n, t < 1070 ? 2 : 1);
    }
    CHECK_EQ_INT(L.r[0].key[0], 69);
    two[1].ago_s = two[1].mute = 0;                     // 83 speaks after all: another computer
    cp_hear(&L, CP_CABLE, 0, two, 2, 1600);
    cp_hear(&L, CP_CABLE, 0, two, 2, 1601);
    CHECK_EQ_INT(L.n, 2);
    // A nameless one that answers its checks is a computer of its own.
    fresh();
    hear1(CP_CABLE, 0, item(83, "", 0), 1000);
    two[0] = item(69, "SE/30", 0);
    two[1] = item(83, "", 0);
    two[1].answers = two[1].asked = 1;
    cp_hear(&L, CP_CABLE, 0, two, 2, 1036);
    two[1].mute = 1;                                    // switched off since
    two[1].ago_s = two[0].ago_s = 75;
    cp_hear(&L, CP_CABLE, 0, two, 2, 1111);
    CHECK_EQ_INT(L.n, 2);
    // One a person has set something on stays, and so does one that was quiet long before.
    fresh();
    hear1(CP_CABLE, 0, item(83, "", 0), 1000);
    CHECK(!post("{\"id\":1,\"kind\":\"lisa\"}", 1000));
    hear1(CP_CABLE, 0, item(69, "SE/30", 0), 1036);
    hear1(CP_CABLE, 0, item(40, "", 0), 1100);
    hear1(CP_CABLE, 0, item(41, "LC", 0), 1400);
    CHECK_EQ_INT(L.n, 4);
}

// The kind a Mac's Responder gives, which a person may change and it then leaves alone.
static void test_model(void)
{
    CHECK_EQ_INT(cp_mac_kind(0x78, 9), CP_MAC_COMPACT);      // SE/30
    CHECK_EQ_INT(cp_mac_kind(0x78, 6), CP_MAC_MODULAR);      // II
    CHECK_EQ_INT(cp_mac_kind(0x7C, 22), CP_MAC_TOWER);       // Quadra 700
    CHECK_EQ_INT(cp_mac_kind(0x7C, 49), CP_MAC_AIO);         // Color Classic
    CHECK_EQ_INT(cp_mac_kind(0x7D, 67), CP_MAC_TOWER);       // Power Mac 9500
    CHECK_EQ_INT(cp_mac_kind(0x7D, 56), CP_KIND_NONE);       // a PowerBook G3's 312, not an LC 520
    CHECK_EQ_INT(cp_mac_kind(0x7D, 150), CP_KIND_NONE);      // any New World Mac
    CHECK_EQ_INT(cp_mac_kind(0, 0), CP_KIND_NONE);
    fresh();
    cp_item_t it = item(69, "SE/30", 0);
    hear1(CP_CABLE, 0, it, 100);                             // its name first, as on board 1
    CHECK_EQ_INT(L.r[0].kind, CP_KIND_NONE);
    L.dirty = 0;
    it.rom = 0x78, it.model = 9;
    hear1(CP_CABLE, 0, it, 102);
    CHECK_EQ_INT(L.r[0].kind, CP_MAC_COMPACT);
    CHECK_EQ_INT(L.dirty, CP_DIRTY_HEARD);
    cp_json(&L, 102, B, sizeof B);
    CHECK(strstr(B, "\"kind\":\"mac-compact\"") && strstr(B, "\"known\":false"));
    static uint8_t b[CP_BLOB_MAX];
    size_t n = cp_save(&L, b, sizeof b);
    CHECK(!cp_load(&L, b, n));
    it.model = 6;                                            // another Mac took the name
    hear1(CP_CABLE, 0, it, 5);
    CHECK_EQ_INT(L.r[0].kind, CP_MAC_MODULAR);
    CHECK(!post("{\"id\":1,\"kind\":\"mac-tower\"}", 6));
    hear1(CP_CABLE, 0, it, 7);
    CHECK_EQ_INT(L.r[0].kind, CP_MAC_TOWER);
    CHECK_EQ_INT(L.r[0].flags & (CP_KEPT | CP_READ), CP_KEPT);
}

static const char *json(uint32_t now) { cp_json(&L, now, B, sizeof B); return B; }

// The light: only for one that has answered a check, and never a word on one that hasn't.
static void test_here(void)
{
    fresh();
    cp_item_t it = item(69, "SE/30", 0), gs = item(12, "", 0);
    gs.iigs = 1;
    hear1(CP_CABLE, 0, it, 1000);
    CHECK(!strstr(json(1000), "\"here\""));
    it.answers = 1;
    hear1(CP_CABLE, 0, it, 1060);
    CHECK(strstr(json(1060), "\"here\":true") != NULL);
    CHECK_EQ_INT(L.dirty, CP_DIRTY_HEARD);
    it.ago_s = CP_HERE_S - 1;
    hear1(CP_CABLE, 0, it, 1060 + CP_HERE_S - 1);
    CHECK(strstr(json(1060 + CP_HERE_S - 1), "\"here\":true") != NULL);
    CHECK(strstr(json(1060 + CP_HERE_S), "\"here\":false") != NULL);
    static uint8_t b[CP_BLOB_MAX];                      // a restart: known to answer, then not there
    size_t n = cp_save(&L, b, sizeof b);
    CHECK(!cp_load(&L, b, n));
    CHECK(!strstr(json(CP_START_S - 1), "\"here\""));
    CHECK(strstr(json(CP_START_S), "\"here\":false") != NULL);
    L.r[0].flags &= (uint8_t)~CP_NAMED;                 // nor is one with no name
    CHECK(!strstr(json(CP_START_S), "\"here\""));
    L.r[0].flags |= CP_NAMED;
    L.r[0].where = CP_TUNNEL;                           // an emulator isn't called for
    CHECK(!strstr(json(CP_START_S), "\"here\""));
    L.r[0].where = CP_CABLE;
    it.ago_s = 0;
    it.called = 1;                                      // it answers the board's call: its own row
    hear1(CP_CABLE, 0, it, 70);
    CHECK_EQ_INT(L.n, 1);
    CHECK(strstr(json(70), "\"here\":true") != NULL);
    // One that never answers a check has no light, however long it is quiet.
    fresh();
    gs.mute = 1;
    gs.ago_s = 300;
    hear1(CP_CABLE, 0, gs, 1000);
    CHECK(!strstr(json(5000), "\"here\""));
    L.r[0].flags |= CP_ANSWERS;                         // the last one at its node did
    hear1(CP_CABLE, 0, gs, 1001);
    CHECK(!strstr(json(1001), "\"here\""));
}

// Heard only because the board called: a server, say, that never looked for a printer. And one
// a person removed stays so while it only answers.
static void test_asked(void)
{
    fresh();
    cp_item_t it = item(40, "netatalk", 0);
    it.called = 1;
    hear1(CP_CABLE, 0, it, 100);
    CHECK_EQ_INT(L.n, 0);
    it.called = 0;
    hear1(CP_CABLE, 0, it, 200);
    CHECK_EQ_INT(L.n, 1);
    CHECK(!post("{\"id\":1,\"remove\":true}", 210));
    it.answers = it.asked = 1;
    for (uint32_t t = 211; t < 2000; t += 30) {
        it.said_s = t - 200;
        hear1(CP_CABLE, 0, it, t);
        CHECK_EQ_INT(L.n, 0);
    }
    it.asked = 0;
    hear1(CP_CABLE, 0, it, 2000);
    CHECK_EQ_INT(L.n, 1);
}

// Removing a full list in one go: none is back while its link still lists it.
static void test_remove_all(void)
{
    static cp_item_t all[CP_MAX];
    char b[48];
    fresh();
    for (int i = 0; i < 16; i++) all[i] = item((uint8_t)(i + 1), "", 5);
    for (int p = 1; p <= 2; p++) cp_hear(&L, CP_CABLE, p, all, p == 1 ? 16 : 8, 100);
    CHECK_EQ_INT(L.n, CP_MAX);
    for (int k = 1; k <= CP_MAX; k++) {
        snprintf(b, sizeof b, "{\"id\":%d,\"remove\":true}", k);
        CHECK(!post(b, 110));
    }
    for (int i = 0; i < 16; i++) all[i].ago_s = 20;
    for (int p = 1; p <= 2; p++) cp_hear(&L, CP_CABLE, p, all, p == 1 ? 16 : 8, 115);
    CHECK_EQ_INT(L.n, 0);
    for (uint32_t t = 200; t < 200 + 3 * CP_GONE_MAX; t++) {   // one entry to an address
        hear1(CP_CABLE, 1, item(1, "", 0), t);
        snprintf(b, sizeof b, "{\"id\":%lu,\"remove\":true}", (unsigned long)L.last_id);
        CHECK(!post(b, t));
    }
    CHECK_EQ_INT(L.n_gone, CP_MAX);
}

// A printer starting up is heard before its link knows it for one.
static void test_printer(void)
{
    fresh();
    cp_item_t it = item(140, "", 0), pr = { .key = { 140 }, .printer = 1 };
    it.fresh = 1;
    hear1(CP_CABLE, 0, it, 100);
    CHECK_EQ_INT(L.n, 0);
    it.fresh = 0;                                       // known for one late, all the same
    hear1(CP_CABLE, 0, it, 130);
    CHECK_EQ_INT(L.n, 1);
    L.dirty = 0;
    hear1(CP_CABLE, 0, pr, 131);
    CHECK_EQ_INT(L.n, 0);
    CHECK_EQ_INT(L.dirty, CP_DIRTY_HEARD);
    it = item(12, "", 0);                               // a name, or a IIGS, needn't wait
    it.fresh = it.iigs = 1;
    hear1(CP_CABLE, 0, it, 140);
    it = item(69, "SE/30", 0);
    it.fresh = 1;
    hear1(CP_CABLE, 0, it, 141);
    CHECK_EQ_INT(L.n, 2);
    pr.key[0] = 69;                                     // a computer that shares one stays
    hear1(CP_CABLE, 0, pr, 142);
    CHECK_EQ_INT(L.n, 2);
}

// A Mac moved to the other port is stored there, and removed, isn't back from the port it left.
static void test_moved(void)
{
    fresh();
    hear1(CP_CABLE, 1, item(9, "SE/30", 0), 100);
    L.dirty = 0;
    hear1(CP_CABLE, 2, item(9, "SE/30", 0), 200);
    CHECK_EQ_INT(L.n, 1);
    CHECK_EQ_INT(L.dirty, CP_DIRTY_HEARD);
    CHECK(!post("{\"id\":1,\"remove\":true}", 210));
    for (uint32_t t = 211; t < 700; t += 20) {
        hear1(CP_CABLE, 1, item(9, "SE/30", t - 100), t);
        hear1(CP_CABLE, 2, item(9, "SE/30", t - 200), t);
        CHECK_EQ_INT(L.n, 0);
    }
    hear1(CP_CABLE, 1, item(9, "SE/30", 0), 700);
    CHECK_EQ_INT(L.n, 1);
}

static void test_ports(void)
{
    fresh();
    hear1(CP_CABLE, 1, item(83, "SE/30", 0), 100);
    hear1(CP_CABLE, 2, item(83, "", 0), 150);           // the same node on the other cable
    CHECK_EQ_INT(L.n, 2);
    hear1(CP_CABLE, 2, item(83, "SE/30", 0), 200);      // the Mac, moved
    CHECK_EQ_INT(L.n, 1);
    CHECK_EQ_INT(L.r[0].port, 2);
    hear1(CP_CABLE, 1, item(83, "SE/30", 110), 210);    // port 1 still lists it: it stays moved
    for (int i = 0; i < L.n; i++) if (L.r[i].id == 1) CHECK_EQ_INT(L.r[i].port, 2);
    CHECK_EQ_INT(L.n, 1);
}

static void test_ethertalk(void)
{
    fresh();
    hear1(CP_NETWORK, 0, item(7, "Quadra", 0), 100);
    hear1(CP_NETWORK, 0, item(7, "Quadra 650", 0), 200);        // renamed: its address is its own
    CHECK_EQ_INT(L.n, 1);
    CHECK(!strcmp(L.r[0].name, "Quadra 650"));
    hear1(CP_NETWORK, 0, item(7, "", 0), 9000);
    CHECK_EQ_INT(L.n, 1);
    hear1(CP_TUNNEL, 0, item(7, "", 0), 9000);
    CHECK_EQ_INT(L.n, 2);
    CHECK_EQ_INT(L.r[1].kind, CP_BASILISK);
    CHECK(L.r[1].flags & CP_KNOWN);
    // Infinite Mac: a new address each time, and one row for all with no name.
    for (uint8_t k = 20; k < 30; k++) hear1(CP_ZONE, 0, item(k, "", 0), 9000u + k);
    CHECK_EQ_INT(L.n, 3);
    cp_item_t two[2] = { item(29, "", 0), item(40, "", 0) };
    cp_hear(&L, CP_ZONE, 0, two, 2, 9100);
    CHECK_EQ_INT(L.n, 4);
    CHECK_EQ_INT(L.r[2].kind, CP_INFINITE_MAC);
}

static void test_post(void)
{
    fresh();
    hear1(CP_CABLE, 0, item(12, "", 0), 100);
    L.dirty = 0;
    CHECK(!post("{\"id\":1,\"name\":\"The \\\"id\\\":9 \\u00e9\",\"kind\":\"apple-iie\"}", 100));
    CHECK(!strcmp(L.r[0].name, "The \"id\":9 \xC3\xA9"));
    CHECK_EQ_INT(L.r[0].kind, CP_IIE);
    CHECK_EQ_INT(L.dirty, CP_DIRTY_PERSON);
    CHECK_EQ_INT(L.r[0].flags, CP_KEPT);
    CHECK(post("{\"id\":1,\"kind\":\"basilisk\"}", 100) && post("{\"id\":1,\"kind\":\"\"}", 100));
    CHECK(post("{\"id\":1,\"kind\":7}", 100) && post("{\"id\":1}", 100) && post("{\"id\":2,\"name\":\"x\"}", 100));
    CHECK(post("{\"id\":1,\"name\":\"x", 100) && post("{\"id\":1,\"name\":\"\\u00", 100) && post("", 100) && post("{\"id", 100));
    CHECK_EQ_INT(L.r[0].kind, CP_IIE);
    // A IIGS says so: the board's word stands from then on.
    cp_item_t gs = item(12, "", 0);
    gs.iigs = 1;
    hear1(CP_CABLE, 0, gs, 200);
    CHECK_EQ_INT(L.n, 1);
    CHECK_EQ_INT(L.r[0].kind, CP_IIGS);
    CHECK(post("{\"id\":1,\"kind\":\"apple-iie\"}", 200) && E[0]);
    hear1(CP_CABLE, 0, item(12, "Mine", 0), 210);
    CHECK(post("{\"id\":1,\"name\":\"x\"}", 210) && !strcmp(L.r[0].name, "Mine"));
}

// Two Macs with one name, both talking: a row each, and steady. By their addresses on EtherTalk.
static void test_same_name(void)
{
    for (int w = CP_CABLE; w <= CP_ZONE; w++) {
        fresh();
        for (uint32_t t = 0; t < 600; t++) {
            uint32_t a = t % 20, b = (t + 10) % 20;     // each speaks every 20 s
            cp_item_t x = item(5, "Macintosh", a), y = item(6, "Macintosh", b);
            cp_item_t two[2] = { a < b ? x : y, a < b ? y : x };
            cp_hear(&L, (cp_where_t)w, 0, two, 2, 1000 + t);
        }
        CHECK_EQ_INT(L.n, 2);
        CHECK_EQ_INT(L.last_id, 2);
    }
}

// The link lists a removed computer for minutes yet: it is back only once it speaks again.
static void test_remove(void)
{
    fresh();
    hear1(CP_CABLE, 0, item(12, "LC", 0), 100);
    CHECK(!post("{\"id\":1,\"remove\":true}", 130));
    for (uint32_t t = 130; t < 200; t++) hear1(CP_CABLE, 0, item(12, "LC", t - 100), t);
    CHECK_EQ_INT(L.n, 0);
    hear1(CP_CABLE, 0, item(12, "LC", 1), 202);
    CHECK_EQ_INT(L.n, 1);
    CHECK_EQ_INT(L.r[0].id, 2);                         // never the old number
    for (uint32_t i = 0; i < 3 * CP_GONE_MAX; i++) {
        char b[48];
        hear1(CP_CABLE, 0, item((uint8_t)(20 + i), "", 0), 300 + i);
        snprintf(b, sizeof b, "{\"id\":%lu,\"remove\":true}", (unsigned long)L.last_id);
        CHECK(!post(b, 300 + i));
    }
    CHECK_EQ_INT(L.n_gone, CP_GONE_MAX);
}

// W-1241: a job on a serial cable. One row to a port, whoever sent it.
static void test_serial(void)
{
    fresh();
    cp_serial(&L, 0, 100);
    cp_json(&L, 130, B, sizeof B);
    CHECK(!strcmp(B, "{\"computers\":[{\"id\":1,\"name\":\"\",\"kind\":\"\",\"where\":\"port\","
                     "\"addr\":\"\",\"ago\":30,\"named\":false,\"known\":false}]}"));
    CHECK(!post("{\"id\":1,\"name\":\"Kitchen IIc\",\"kind\":\"apple-iic\"}", 130));
    L.dirty = 0;
    cp_serial(&L, 0, 9000);
    hear1(CP_CABLE, 0, item(0, "", 0), 9000);
    CHECK_EQ_INT(L.n, 2);
    CHECK_EQ_INT(L.r[0].kind, CP_IIC);
    CHECK_EQ_INT(L.r[0].heard_s, 9000);
    static uint8_t b[CP_BLOB_MAX];
    size_t n = cp_save(&L, b, sizeof b);
    CHECK(!cp_load(&L, b, n));
    cp_serial(&L, 0, 5);                                // after a restart, still its row
    CHECK_EQ_INT(L.n, 2);
    CHECK(!strcmp(L.r[0].name, "Kitchen IIc"));
    CHECK(!post("{\"id\":1,\"remove\":true}", 10));
    cp_serial(&L, 0, 60);
    CHECK_EQ_INT(L.last_id, 3);
    L.serial = 1;
    CHECK(cp_json(&L, 60, B, sizeof B) > 0 && strstr(B, "],\"serial\":true}"));
}

static void test_full(void)
{
    fresh();
    char nm[8];
    for (int i = 0; i < CP_MAX; i++) {
        snprintf(nm, sizeof nm, "m%d", i);
        hear1(CP_CABLE, 0, item((uint8_t)(i + 1), nm, 0), 1000u + (uint32_t)i);
    }
    hear1(CP_CABLE, 0, item(99, "late", 0), 1100);      // everyone is here: no room
    CHECK_EQ_INT(L.n, CP_MAX);
    CHECK_EQ_INT(L.last_id, CP_MAX);
    CHECK(!post("{\"id\":1,\"kind\":\"lisa\"}", 1100) );
    hear1(CP_CABLE, 0, item(99, "late", 0), 5000);      // the quietest nobody set anything on goes
    CHECK_EQ_INT(L.n, CP_MAX);
    CHECK_EQ_INT(L.r[0].id, 1);
    CHECK_EQ_INT(L.r[1].id, 3);
    CHECK(!strcmp(L.r[CP_MAX - 1].name, "late"));
}

static void test_blob(void)
{
    fresh();
    static uint8_t b[CP_BLOB_MAX];
    hear1(CP_CABLE, 2, item(83, "Wells\xE2\x80\x99s SE/30", 0), 100);
    hear1(CP_TUNNEL, 0, item(9, "", 0), 100);
    size_t n = cp_save(&L, b, sizeof b);
    CHECK(n > 0);
    CHECK_EQ_INT(cp_save(&L, b, n - 1), 0);
    n = cp_save(&L, b, sizeof b);
    cp_list_t was = L;
    CHECK(!cp_load(&L, b, n));
    CHECK_EQ_INT(L.n, 2);
    CHECK_EQ_INT(L.last_id, was.last_id);
    CHECK(!strcmp(L.r[0].name, was.r[0].name) && L.r[0].flags == was.r[0].flags && !L.r[0].heard);
    cp_json(&L, 5, B, sizeof B);
    CHECK(!strstr(B, "ago") && !strstr(B, "addr"));             // not heard since start-up
    hear1(CP_CABLE, 2, item(90, "Wells\xE2\x80\x99s SE/30", 0), 20);
    CHECK_EQ_INT(L.n, 2);                                       // the same Mac after the restart
    CHECK_EQ_INT(L.dirty, CP_DIRTY_HEARD);                      // at another node: stored
    L.dirty = 0;
    hear1(CP_CABLE, 2, item(90, "Wells\xE2\x80\x99s SE/30", 0), 21);
    CHECK_EQ_INT(L.dirty, 0);
    for (size_t k = 0; k < n; k++) {                            // cut anywhere: whole records or none
        int rc = cp_load(&L, b, k);
        CHECK(rc ? L.n == 0 : L.n < 2);
    }
    b[1] = 2;
    CHECK(cp_load(&L, b, n));
}

// A Mac that gives its model on LocalTalk and only its name on EtherTalk (an SE/30, board 1).
static void test_other_link(void)
{
    cp_item_t se = item(69, "SE/30", 0);
    se.rom = 0x7C;
    se.model = 9;
    for (int back = 0; back < 2; back++) {
        cp_where_t a = back ? CP_NETWORK : CP_CABLE, b = back ? CP_CABLE : CP_NETWORK;
        fresh();
        hear1(a, 0, se, 100);
        hear1(b, 0, item(7, "LC", 0), 200);                 // another name
        CHECK_EQ_INT(L.r[1].kind, CP_KIND_NONE);
        hear1(b, 0, item(8, "SE/30", 0), 200);
        CHECK_EQ_INT(L.n, 3);
        CHECK_EQ_INT(L.r[2].kind, CP_MAC_COMPACT);
        CHECK(!(L.r[2].flags & (CP_KNOWN | CP_KEPT)));      // a person may pick another
        CHECK(!post("{\"id\":3,\"kind\":\"lisa\"}", 210));
        hear1(b, 0, item(8, "SE/30", 0), 220);
        CHECK_EQ_INT(L.r[2].kind, CP_LISA);
    }
    fresh();                                                // both talking: two Macs
    hear1(CP_CABLE, 0, se, 300);
    hear1(CP_NETWORK, 0, item(8, "SE/30", 50), 300);
    CHECK_EQ_INT(L.r[1].kind, CP_KIND_NONE);
    fresh();                                                // the name any Mac may have
    snprintf(se.name, sizeof se.name, "Macintosh");
    hear1(CP_CABLE, 0, se, 100);
    hear1(CP_NETWORK, 0, item(8, "Macintosh", 0), 200);
    CHECK_EQ_INT(L.r[1].kind, CP_KIND_NONE);
}

int main(void)
{
    test_other_link();
    test_json();
    test_cable();
    test_restart_node();
    test_model();
    test_here();
    test_asked();
    test_remove_all();
    test_printer();
    test_moved();
    test_ports();
    test_ethertalk();
    test_post();
    test_same_name();
    test_remove();
    test_serial();
    test_full();
    test_blob();
    TEST_END;
}
