// SPDX-License-Identifier: GPL-3.0-or-later
//
// What the idle printer port is asked, and when (W-1103, design "The port"; W-1116, design
// "What the port is asked"). Pure: no clock, no I/O, no state of its own. The board's port
// task keeps a port_in_t, and each 500 ms calls port_tick, then port_policy, does what that
// says, and gives the answer to port_after; it calls port_line_down when the line drops. So the
// rules and the bookkeeping between calls are the host tests' (test_port_policy.c, which runs
// the whole loop against scripted printers), and the port's wire is the board's.
//
// The port holds a record per model, ImageWriters and StyleWriters, and at most one of them
// is answering: the one whose model answered last is the current record (printers_core.h,
// pr_port_current), and `kind` is its kind. What the list holds decides the order of the
// questions, not the current record alone. The two families speak at different speeds, so
// what reaches the wrong one has to be harmless; the questions are:
//
//   PA_ESCQ    ESC ? at 9600 with CTS, the ImageWriter's self-ID (printers.c, ribbon_check).
//   PA_PLAIN   the StyleWriter's plain question: the single byte ? at 57600, no flow control.
//   PA_STATUS  the StyleWriter's 1 and 2 queries at 57600, for a StyleWriter that answers.
//   PA_KICK    CTRL-X to an ImageWriter left busy while idle.
//   PA_FULL    the StyleWriter's full sequence (reset, settle, ?), only with an original
//              StyleWriter record listed: once at start-up, and after the person's look that
//              got nothing. The original ignores the plain question until a reset (InkTalk's
//              notes), so nothing else finds it.
//   PA_QDID    W-1102: a QuickDraw LaserWriter's identity (81 00, 83 40, 83 3E, 82 00), sent
//              at the clock it puts on HSKi while it is switched on.
//   PA_QDSTATUS  W-1102: its status (83 01, 83 02, 83 2A, 82 00) and its lights, for a
//              QuickDraw LaserWriter record that answers.
//
// While HSKi carries a clock (`clocked`) the printer on the port is a QuickDraw LaserWriter
// switched on, whatever the list says: only those two questions go to it, never ESC ?, the
// plain question, the StyleWriter's 1 and 2, or CTRL-X.
//
// A StyleWriter that has just been sent ESC ? may hear it as a command it does not know and
// stop listening until it is reset (swfake.py models it so), so a port that is StyleWriter-
// first (any StyleWriter record listed, a port that last answered as a StyleWriter, or an
// original ImageWriter record listed, which gives no self-ID) is asked the plain question
// first at a line-up or a look, and ESC ? only once that got nothing. A port whose printer is
// not answering is asked the plain question every 5 s, whatever the list holds and whatever
// answered last, so a StyleWriter plugged in is found within seconds by someone who never
// added it; a different printer answering is that printer's record online and the last one
// offline (printers_core.h), never a notice.
//
// The caller:
//  - calls only when it holds the job lock, and not while a job runs on the port. The policy
//    has no job input; it never has to say "wait".
//  - sets `look` and `line_up_edge` as events, and `look_person` with `look` when the person
//    asked (Look for Printers); port_after clears them once a question answers them (for a
//    StyleWriter-first port, a line-up or a look with the line up takes the plain question and
//    then, if that got nothing, ESC ?), and sets `look` itself when a StyleWriter record that
//    was answering stops (its status got nothing): one look, the plain question and then
//    ESC ?, so an ImageWriter put in its place is found within one status interval. The caller
//    does the same when a job's question gets nothing from a record that was answering.
//  - does one thing per call, then calls again (every 500 ms, or at once after PA_ESCQ).
//  - fills `kind` from the current record and the `_listed` flags from the list before each
//    call, `heard` from pr_port_heard, and passes each answer to port_after: the family that
//    answered (PR_HEARD_NONE for nothing) and whether it names a record (`mine`: the seen
//    call gave a record id). An answer that would change the list (PR_SEEN_AGAIN: a model
//    with no record, or one that would replace a Something else record or drop an Unknown
//    one; the first of the two in a row that make the change, R16) is not a record's yet:
//    the caller then sets `confirm` to the act, after port_after, and the next call repeats
//    it at once. It fills `iw_unnamed` (R20) when ESC ? has not named the line since it came
//    up, on a clean link, whatever the current record (not a Something else port, not an
//    original ImageWriter record): after a restart the current record is the oldest, which
//    need not be the printer plugged in (W-1175). The policy then re-asks only while the
//    current record is not an Unknown printer and does not answer, and a StyleWriter did not
//    answer last, and PORT_SILENT_MAX asks at most.
//  - fills `line_named` (ESC ? named the line since it came up, or the link is dirty and is sent
//    none) and `line_gone` (HSKo down a second or more, the board's line-up rule), and shows
//    the port's device as unrecognized while port_unrecognized says so.
//  - may set `answering` itself from other answers (a job's, a status read elsewhere), and
//    `last_status_ms` when something else asked `1` and `2`.
#pragma once
#include <stdint.h>

typedef enum { PA_NONE, PA_ESCQ, PA_PLAIN, PA_STATUS, PA_KICK, PA_FULL, PA_QDID,
               PA_QDSTATUS } port_act_t;

// How often the port's printer is asked, while it answers (the StyleWriter's status) and
// while it does not (the plain question).
enum { PORT_STATUS_EVERY_MS = 10000, PORT_PLAIN_EVERY_MS = 5000 };
// W-1102: a clocked port's identity while nothing of ours answers it, and a QuickDraw
// LaserWriter record's status while it does.
enum { PORT_QD_ID_EVERY_MS = 2000, PORT_QD_STATUS_EVERY_MS = 3000 };
// How many times a line that is up is asked and says nothing before its device is taken for a
// printer AirWriter doesn't know: ESC ? is then sent no more on the board's own account (a
// printer at 9600 that is not an ImageWriter may print it), and port_unrecognized is true.
enum { PORT_SILENT_MAX = 3 };

typedef struct {
    // What is true now, each call.
    int      kind;            // pr_kind_t of the current port record, -1 none
    int      iw1_listed;      // an original ImageWriter record is listed: it never answers ESC ?
    int      sw_listed;       // a StyleWriter record is listed
    int      sw1_listed;      // an original StyleWriter record is listed: it ignores ? until reset
    int      said_other;      // "Something else": the person said what is there is not a printer we ask
    int      iw_unnamed;      // R20: ESC ? has not named the line since it came up (a lost answer),
                              // whatever the current record, the link clean and the line-up's own
                              // question run (the board holds it off in the settle)
    int      line_ready;      // HSKo
    int      line_gone;       // HSKo has been down a second or more: the device is off or unplugged
    int      line_named;      // ESC ? has named the line since it came up, or the link is dirty
    int      want_kick;       // printer_state_want_kick()
    int      heard;           // pr_heard_t: the family that last answered on the port
    uint32_t now_ms;          // any 32-bit millisecond clock; the policy only subtracts
    int      clocked;         // W-1102: HSKi carries a clock now: a QuickDraw LaserWriter is switched on
    // Events: the caller sets them, port_after clears them.
    int      line_up_edge;    // HSKo came up after a second or more down
    int      look;            // boot, setup, the Printers section, a family flip, a stop
    int      look_person;     // ...and it is the person's Look for Printers
    int      qd_break;        // W-1102: the printer sent a BREAK since the last call
    // Kept between calls by port_tick, port_after and port_line_down.
    int      answering;       // the current record's printer answered its last question
    uint32_t last_plain_ms;   // when the plain question was last asked
    uint32_t last_status_ms;  // when the StyleWriter's status was last asked
    int      plain_asked;     // a plain question has been asked since the line went down
    int      plain_unanswered;  // the last plain question got nothing
    int      event_plain;     // the plain question asked for the pending line-up or look got nothing
    int      full_due;        // owed a StyleWriter record: start-up, or the person's look got nothing
    int      silent;          // rounds of questions the line got since it came up, none answered
    uint32_t last_qd_ms;      // W-1102: when PA_QDID or PA_QDSTATUS was last asked
    int      qd_asked;        // ...and whether one has been since the clock came
    port_act_t confirm;       // an act to repeat at once: the caller sets it after port_after, which clears it
} port_in_t;

// A last_plain_ms that makes the plain question due at now_ms (and not a moment before the
// caller's next stamp), without a sentinel: the clock may wrap.
static inline uint32_t port_plain_due(uint32_t now_ms)
{
    return now_ms - PORT_PLAIN_EVERY_MS;
}

// Before each port_policy call: an ImageWriter record whose line has been down for the kick
// delay (`want_kick`) is not answering any more, whatever it said before; nor is a QuickDraw
// LaserWriter record with no clock (W-1102), so rules 4 to 7 look for another printer as for
// any silent record. `silent` starts over once the line is gone, comes up again or is named,
// the port's printer answers, or a clock comes.
void port_tick(port_in_t *in);

// The one thing to ask now, or PA_NONE. When several apply the order is:
//
//   1. `confirm`     the act the caller wants repeated, whatever else is true.
//   2. PA_NONE      the person said "Something else": nothing of AirWriter's own. The
//                   person's own look (`look` with `look_person`) runs as any look does, rules
//                   3 to 5 (on a clocked port, PA_QDID once), and nothing follows it: not the
//                   plain question that follows an unanswered ESC ? elsewhere, not the cadence,
//                   not the full sequence (one owed waits until the Something else record goes).
//   2a. While `clocked` (W-1102), and nothing else, ever:
//       PA_QDSTATUS for a QuickDraw LaserWriter record that answers, when the printer sent a
//                   BREAK (`qd_break`), on a look, or when the last one is 3 s old;
//       PA_QDID     for every other port (no record, a record of another family, a QuickDraw
//                   LaserWriter record not answering): at once when none has been asked since
//                   the clock came or on a look, then every 2 s.
//       Rules 3 to 8 apply only while the port is not clocked.
//   3. PA_STATUS    a StyleWriter record that answers (and only then), when its status
//                   is 10 s old, on a look, or on a line-up edge: the line may be another
//                   printer's, so a StyleWriter that is gone turns into the stop's look at
//                   once (an ImageWriter in its place is found in about 1.5 s; the status
//                   bytes at 57600 are harmless to it, bench 2026-10-27). Nothing else is
//                   ever sent to it: no ESC ?, no plain question, no kick.
//   4. On a line-up edge, or a look with the line ready, for every other port: PA_PLAIN
//                   first where the port is StyleWriter-first (a StyleWriter record listed, a
//                   port that last answered as a StyleWriter, or an original ImageWriter
//                   record listed, which gives no self-ID), then PA_ESCQ once that got
//                   nothing (`event_plain`); PA_ESCQ alone everywhere else (an empty port,
//                   ImageWriter II or LQ records only), so an ImageWriter swapped in is noticed.
//                   R20: the same question, every 5 s on rule 7's clock, for a line that ESC ?
//                   has not named since it came up (`iw_unnamed`, a lost answer) while it is
//                   up and the current record does not answer, whatever printer that record is
//                   (W-1175: after a restart it is the oldest, a QuickDraw LaserWriter switched
//                   off say; not an Unknown printer, whose device would be asked for good),
//                   unless a StyleWriter answered last (a once-sighted one must not hear ESC ?),
//                   and only until `silent` is PORT_SILENT_MAX (after that a line-up, a look or
//                   a job asks it);
//                   PA_ESCQ follows that re-ask's plain question when it got nothing.
//   5. PA_PLAIN     on a look with the line down, while the port's printer is not answering.
//   6. PA_FULL      `full_due` with a StyleWriter record listed, while nothing answers: set
//                   by the board at start-up, or by the person's look that got nothing from
//                   the plain question or ESC ?. Once. An original StyleWriter record gets it
//                   at once (it ignores the plain question until reset); any other only once
//                   a plain question got nothing (`plain_asked`, `plain_unanswered`), so a
//                   StyleWriter that answers is never reset idle, and one left silent by a
//                   page cut short (a 2500, board 1 2026-11-02) is.
//   7. PA_PLAIN     while the port's printer is not answering (any record that does not
//                   answer, and no record): when the last one is 5 s old, or at once when
//                   a kick is wanted and none has been asked since the line went down
//                   (`want_kick`, `plain_asked` clear; not while the current record is a
//                   StyleWriter).
//   8. PA_KICK      last: only with want_kick and a plain question since the line went down
//                   that got nothing, and never while the current record is a StyleWriter.
//                   A StyleWriter that answers the plain question is never kicked: its answer
//                   is what the kick waits on.
//
// So a busy ImageWriter is kicked about as soon as want_kick says (~5 s): one plain question
// at once, the kick on the next call. The only difference between a record and no record is
// that a record's `answering` counts.
port_act_t port_policy(const port_in_t *in);

// What the question `act` got, at in->now_ms: `heard` the family that answered
// (PR_HEARD_NONE for nothing), `mine` 1 when that named a record. Clears `confirm` first.
// Keeps the bookkeeping: the events it answered are cleared (and with them `event_plain`),
// the stamps set, `answering` follows `mine`, `heard` takes the answer. With an original
// ImageWriter record listed, an ESC ? that got nothing with the line up is that record's
// answer (it gives no self-ID; the board makes it current). An ESC ? that got nothing makes
// the plain question due at once, unless it was asked for this line-up or look already. The
// person's look that got nothing owes the full sequence where a StyleWriter record is listed;
// an answer of any kind, or the sequence itself, clears that. A status that got
// nothing on the person's look keeps the look theirs. W-1102: PA_QDID and PA_QDSTATUS stamp
// last_qd_ms, clear qd_break and the events, set `answering` to `mine`, and `heard` takes the
// answer; a status that got nothing makes the identity due at once. `silent` counts an ESC ?
// that got nothing on a line not yet named: the first whatever asked it, then R20's re-asks, 5 s
// apart, never a look's, so looks close together don't use them up. Where no re-ask may follow
// (a StyleWriter answered last) the 5 s plain questions count in their place. Any answer
// clears it.
void port_after(port_in_t *in, port_act_t act, int heard, int mine);

// The port's line is up and its device has answered none of PORT_SILENT_MAX rounds: a printer
// AirWriter doesn't know, or one that gives no answer and has no record (an original
// ImageWriter).
int port_unrecognized(const port_in_t *in);

// HSKo went down: a new busy spell gets a fresh plain question before its first kick.
void port_line_down(port_in_t *in);
