// SPDX-License-Identifier: GPL-3.0-or-later
//
// The AppleTalk printers' policy (W-1082, W-1088 printers design), pure:
// answers and the clock in, what to do next and what the phone is told out.
// laser.c acts on it; the host tests drive it with a fake clock.
//
// It keeps the printers heard (NBP answers to =:LaserWriter@* and
// =:ImageWriter@*, by name, kind and link) and tells the printer list about
// each once, a second after it is first heard, unless it answered from
// another AirWriter's node (=:AirWriter@*): that one is a relay. It looks at
// start and every 30 s for 5 minutes, then every 5 minutes; "Look for
// printers" starts the 30 s run again. Between those it looks on the cables
// alone every 5 s, unless a printer is printing: a printer whose LocalTalk
// cable is plugged in while it is on says nothing until it is asked, and
// LocalTalk is the board's own short network, where a lookup is cheap.
// The printer list says which printers
// are its (targets, by record id): each heard on two links rides the cable's
// (then the network's, the tunnel's, the zone's), is asked its status in turn
// every 5 s (2 s while printing), and, a LaserWriter, gets the query job at
// its first answer after boot or after it went quiet, tried again after 60 s
// twice, then every 5 minutes. No answer for 30 s is offline.
//
// W-1098: a printer switched on checks that no one has its name before it
// takes it, looking that name up a few times about 2 s apart (NBP's
// registration, Inside AppleTalk 7-9). Each such check of a LaserWriter or
// ImageWriter name not heard lately on its link puts off one look until
// LW_CHECK_SETTLE_MS after it, when the name answers: a printer comes back,
// new or renamed, in seconds, and nothing is sent while it is off. A check
// from the address another name was heard at is that printer renamed: the
// old name is gone there at once, since its status (which names nothing)
// would come from the printer under its new name.
//
// A check of a printer's own name from the address it answers at is that printer
// switched on (lwc_powered_up): a Mac about to print looks the name up from its
// own address, and a printer whose cable was pulled and put back checks nothing.
//
// An ImageWriter that comes back (an NBP answer after it went quiet, or a new
// target already heard) is asked its status at the next tick, not a round
// later: its word says its ribbon.
//
// Every printer on a cable, of either kind, is missed within seconds when it
// is unplugged or switched off (Wells, 2026-12-14: no printer type works
// differently): idle, an ask with no answer is sent again every second, and
// the third in a row is offline. While anything prints or it is busy, and on
// the other links, 30 s stands.
#pragma once
#include <stdint.h>
#include "lt_node.h"
#include "lw_status.h"

#define LW_HEARD_MAX       40     // every printer the list may hold, and some AirWriters
#define LWC_TARGETS        34     // PR_MAX
#define LWC_AW_MAX         8
#define LW_LOOK_MS         30000
#define LW_LOOK_SLOW_MS    300000
#define LW_LOOK_BURST_MS   300000     // looks every 30 s this long after start or a look-now
#define LW_CABLE_LOOK_MS   5000       // the cables alone are looked on this often besides
#define LW_TELL_MS         1000       // heard this long before it is told: AirWriters answer too
#define LW_STATUS_MS       5000
#define LW_STATUS_JOB_MS   2000
#define LW_GONE_MS         30000
#define LW_MISS_MS         1000       // an idle cable printer's unanswered ask, sent again
#define LW_MISSES          3          // and gone after this many in a row
#define LW_ANSWER_MS       500        // an ask's time to be answered before another printer's
#define LW_FORGET_MS       600000     // a printer unheard this long leaves the heard list
#define LW_QUERY_RETRY_MS  60000
#define LW_QUERY_TRIES     3          // then every LW_LOOK_SLOW_MS
#define LW_CHECK_SETTLE_MS 3000       // a name check's look, this long after the last check

// The same numbers as at_printer.h's at_link_t. W-1186: two cables, J4's and J2's.
enum { LW_LINK_CABLE = 0, LW_LINK_TUNNEL, LW_LINK_ZONE, LW_LINK_RADIO, LW_LINK_CABLE_P1 };
#define LW_TWIN_MS         12000      // a name on the other cable heard this lately still answers
enum { LWC_KIND_LW = 1, LWC_KIND_IW = 2 };

#define LWC_NONE 0xFF
// IPP printer-state values.
enum { LWC_IDLE = 3, LWC_PROCESSING = 4, LWC_STOPPED = 5 };

typedef struct {
    uint8_t    used, link, kind, told, aw;        // aw: answered from an AirWriter's node
    uint8_t    name[NBP_NAME_MAX + 1];            // Pascal, MacRoman
    lt_route_t route;                             // its listening socket
    uint64_t   first, heard;                      // first and last answer (NBP or status)
} lw_heard_t;

// A printer of the list's, as it gives it. W-1186: cable is the one cable it is on
// (LW_LINK_CABLE or LW_LINK_CABLE_P1), which it is never reached by the other of, or LWC_ANY
// (0, so a target that names none is as before): two LaserWriters with one name, one on each
// cable, are two targets.
enum { LWC_ANY = 0, LWC_ON_CABLE, LWC_ON_CABLE_P1 };
typedef struct {
    uint8_t id, kind;
    uint8_t name[NBP_NAME_MAX + 1];
    uint8_t cable;
} lwc_target_in_t;

typedef struct {
    uint8_t    used, id, kind, cable;
    uint8_t    name[NBP_NAME_MAX + 1];
    uint8_t    online, queried, printing, fails;
    uint64_t   answered, asked, query_at;
    char       status[240];                       // its last status, UTF-8; an ImageWriter's words
    lw_state_t st;
    int32_t    iw_word;                           // W-1090: an ImageWriter's last word, or -1
    // W-1090: an ImageWriter's ribbon as offered (lwc_iw_ribbon), and since when its card has
    // said black, ready, with colour offered (0: not saying it).
    int8_t     iw_ribbon;
    uint64_t   iw_ribbon_since;
    uint8_t    ask_now;                           // an ImageWriter back: its status at once
    uint8_t    missed;                            // asks since its last answer of any kind
    // The last check of its name: from where, until it is told apart from a Mac's lookup by
    // the printer answering there; and then that it was switched on (lwc_powered_up).
    uint8_t    checked, check_link, check_node, powered_up;
    uint16_t   check_net;
} lwc_target_t;

typedef struct {
    lw_heard_t   heard[LW_HEARD_MAX];
    lwc_target_t t[LWC_TARGETS];
    lwc_target_t was[LWC_TARGETS];                // lwc_targets' scratch, off the caller's stack
    struct { uint8_t link, node; uint16_t net; uint64_t at; } aw[LWC_AW_MAX];
    uint64_t     looked, burst_from, cable_looked;
    uint32_t     cable_looks;                     // the cables' own looks, for /api/laser
    uint64_t     check_look_at;                   // a name check's look, or 0
    struct {                                      // for /api/laser
        uint32_t n, looks, dropped;               // checks, the looks they made, names ended
        uint8_t  last[NBP_NAME_MAX + 1], link;
    } checks;
    uint32_t     looks;                           // every look, at start and since
    uint8_t      look_due;
    uint8_t      next;                            // whose status is asked next, in turn
} lwc_t;

typedef struct {
    uint8_t look;                         // send the lookups on every running link
    uint8_t look_cable;                   // send them on the cables alone (never with look)
    uint8_t status_ti;                    // SendStatus to t[status_ti], or LWC_NONE
    uint8_t query_ti;                     // run the query job at t[query_ti], or LWC_NONE
    uint8_t tell;                         // tell the list about heard[tell], or LWC_NONE
    uint8_t tell_twin;                    // W-1186: its name answered on the other cable too
                                          // within LW_TWIN_MS: two printers, not one moved
} lwc_want_t;

typedef struct {
    int         online;
    int         idx;                      // the heard[] entry it rides, or -1
    uint8_t     ipp_state;                // LWC_IDLE, LWC_PROCESSING, LWC_STOPPED
    const char *reason;                   // printer-state-reasons
    const char *message;                  // printer-state-message ("" for none)
                                          // (with a warning, busy or a fault: its words)
    uint8_t     busy;
} lwc_view_t;

void       lwc_init(lwc_t *c, uint64_t now);
void       lwc_look_now(lwc_t *c, uint64_t now);
// The list's AppleTalk printers. One with the same id and name as before keeps
// its state; the rest start offline.
void       lwc_targets(lwc_t *c, const lwc_target_in_t *in, int n, uint64_t now);
int        lwc_target(const lwc_t *c, int id);   // t[] index, or -1
void       lwc_found(lwc_t *c, const nbp_tuple_t *t, uint8_t link, const lt_route_t *r, uint64_t now);
// A node on `link` looked up one name (lt_ops_t's name_check).
void       lwc_name_check(lwc_t *c, const nbp_tuple_t *t, uint8_t link, uint64_t now);
// 1 once each time target ti is seen switched on: its own check of its name, before or after
// it answers from there. Asked after lwc_found and lwc_name_check.
int        lwc_powered_up(lwc_t *c, int ti);
// A SendStatus answer (Pascal). A LaserWriter's is a string. W-1090: an ImageWriter's
// LocalTalk Option Card's is a two-byte word, low byte first (lt_node.h LT_IW_*): its faults
// stop it in the StyleWriter's words, deselected reads "press SELECT", busy or active is
// printing. An ImageWriter's answer that is no word keeps the state it had.
void       lwc_status(lwc_t *c, int ti, const uint8_t *pstr, uint64_t now);
// The status lwc_tick wanted of ti was not sent (the PAP client is on another link's job), or
// went out beside an open connection, a query's say: its silence says nothing.
void       lwc_not_asked(lwc_t *c, int ti);
// W-1090: an ImageWriter target's last status word (LT_IW_RIBBON: the colour ribbon), or -1
// for none yet or a LaserWriter.
int32_t    lwc_iw_word(const lwc_t *c, int ti);
// W-1090: an ImageWriter's ribbon, settled: -1 not known, 0 black, 1 colour. Only a word with
// the printer ready counts. The first such word says it, and a colour one says it at once:
// the printer senses only a colour cartridge. Black is no cartridge too, so a colour ribbon
// lifted out, or swapped for another, would turn colour off and on: black counts once the
// card has said it for LWC_RIBBON_MS.
#define    LWC_RIBBON_MS 15000
int        lwc_iw_ribbon(const lwc_t *c, int ti);
// The query job ended: answered (1) or not (0).
void       lwc_queried(lwc_t *c, int ti, int ok, uint64_t now);
void       lwc_job(lwc_t *c, int ti, int printing);
lwc_want_t lwc_tick(lwc_t *c, uint64_t now);
lwc_view_t lwc_view(const lwc_t *c, int ti, uint64_t now);
