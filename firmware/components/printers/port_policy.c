// SPDX-License-Identifier: GPL-3.0-or-later
#include "port_policy.h"
#include "printers_core.h"

// Wrap-safe: the difference of two 32-bit millisecond times, as unsigned, whichever side of
// the wrap each is on. A stamp is the caller's own now_ms, never later than the next one.
static int due(uint32_t now_ms, uint32_t last_ms, uint32_t every_ms)
{
    return (uint32_t)(now_ms - last_ms) >= every_ms;
}

// R20: a port whose ESC ? answer was lost (its line up, not named since it came up, its
// record not answering) is asked for it again every 5 s, whatever printer its record is:
// after a restart that is the oldest port record, not the printer plugged in (board 1,
// 2026-11-20, W-1175). Not on an Unknown printer or Something else record: the line there
// is a device that never answered, which would hear ESC ? and a CR every 5 s, the job lock
// held for each, for as long as it stays. Not while a StyleWriter answered last: one that
// raised its line and was sighted once (no record yet, so another record is current by
// fallback) must not hear ESC ?, which could leave it deaf; an ImageWriter put in its place
// raises its line, and that line-up asks it. And not once it has had PORT_SILENT_MAX: beside
// other printers' records a device AirWriter doesn't know has no Unknown printer record to
// stop this, and would hear it for as long as it stayed.
static int reask(const port_in_t *in)
{
    return in->line_ready && in->iw_unnamed && !in->answering && in->kind != PR_KIND_UNKNOWN &&
           in->heard != PR_HEARD_STYLEWRITER && in->silent < PORT_SILENT_MAX;
}

static void silent_round(port_in_t *in)
{
    if (in->line_ready && !in->line_named && in->silent < PORT_SILENT_MAX) in->silent++;
}

int port_unrecognized(const port_in_t *in)
{
    return in->silent >= PORT_SILENT_MAX;
}

void port_tick(port_in_t *in)
{
    if (in->want_kick && in->kind == PR_KIND_IMAGEWRITER) in->answering = 0;
    // W-1102: a QuickDraw LaserWriter switched off takes its clock with it.
    if (!in->clocked) {
        if (in->kind == PR_KIND_QDLASER) in->answering = 0;
        in->qd_asked = 0;
    }
    if (in->line_gone || in->line_up_edge || in->line_named || in->answering || in->clocked)
        in->silent = 0;
    // A re-ask's plain question got nothing, and the record was named another way since (a
    // job's ESC ?): its ESC ? is no longer owed. With no look or edge pending, event_plain can
    // only be a re-ask's.
    if (in->event_plain && !in->look && !in->line_up_edge && !reask(in)) in->event_plain = 0;
}

port_act_t port_policy(const port_in_t *in)
{
    // An answer the caller wants confirmed (one sighting of an answer that would change the
    // list, R16): the same question again, before anything else.
    if (in->confirm != PA_NONE) return in->confirm;

    int sw = in->kind == PR_KIND_STYLEWRITER;
    int answers = in->kind >= 0 && in->answering;
    int person_look = in->look && in->look_person;

    // "Something else": nothing of AirWriter's own. The person's own look asks as any look
    // does, below, and nothing follows it.
    if (in->said_other && !person_look) return PA_NONE;

    // W-1102: a clock on HSKi is a QuickDraw LaserWriter switched on. It hears its own two
    // questions and nothing else.
    if (in->clocked) {
        if (in->said_other) return PA_QDID;                  // the person's look, once
        if (in->kind == PR_KIND_QDLASER && answers)
            return in->qd_break || in->look ||
                   due(in->now_ms, in->last_qd_ms, PORT_QD_STATUS_EVERY_MS) ? PA_QDSTATUS : PA_NONE;
        return !in->qd_asked || in->look || due(in->now_ms, in->last_qd_ms, PORT_QD_ID_EVERY_MS)
               ? PA_QDID : PA_NONE;
    }

    // A line-up edge while a StyleWriter answers may be another printer's line: the status at
    // once, so one that is gone turns into the stop's look now, not a status interval later.
    if (sw && answers)
        return in->look || in->line_up_edge ||
               due(in->now_ms, in->last_status_ms, PORT_STATUS_EVERY_MS)
               ? PA_STATUS : PA_NONE;

    // A StyleWriter may stop listening once it has heard ESC ?, so a port with a StyleWriter
    // record, or that last answered as a StyleWriter, takes the plain question first; so does
    // one with an original ImageWriter record, which gives no self-ID and is found by its
    // line alone.
    int sw_first = in->sw_listed || in->heard == PR_HEARD_STYLEWRITER || in->iw1_listed;
    // R20: a re-ask's plain question (rule 7's, every 5 s) got nothing: ESC ? follows at once,
    // so a lost self-ID is asked for again while the line stays up.
    if (in->line_up_edge || (in->look && in->line_ready) || (reask(in) && in->event_plain))
        return sw_first && !in->event_plain ? PA_PLAIN : PA_ESCQ;
    if (in->look && !answers) return PA_PLAIN;
    if (in->said_other) return PA_NONE;

    // A StyleWriter record at start-up, or the person's look that found nothing on the port:
    // the full sequence, once. The original answers nothing until it is reset, so it gets it
    // at once; another model only once a plain question got nothing, as a 2500 left with a
    // page cut short answers nothing until it is reset either (board 1, 2026-11-02), while
    // one that answers is never reset idle. Not while another printer answers.
    if (in->full_due && !answers &&
        (in->sw1_listed || (in->sw_listed && in->plain_asked && in->plain_unanswered)))
        return PA_FULL;

    // CTRL-X follows only a plain question since the line went down that got nothing, and
    // never while the current record is a StyleWriter.
    int kick = in->want_kick && in->plain_asked && in->plain_unanswered && !sw;

    // A wanted kick with no plain question since the line went down asks one at once, so a
    // busy ImageWriter is kicked about as soon as it always was; the kick follows.
    int kick_asks = in->want_kick && !in->plain_asked && !sw;
    if (!answers && (kick_asks || due(in->now_ms, in->last_plain_ms, PORT_PLAIN_EVERY_MS)))
        return PA_PLAIN;
    return kick ? PA_KICK : PA_NONE;
}

// A look is over and nothing answered it: the person's look owes the full sequence where a
// StyleWriter record is listed (one owed since start-up stays owed).
static void look_found_nothing(port_in_t *in)
{
    if (in->look_person && (in->sw_listed || in->sw1_listed)) in->full_due = 1;
}

static void events_over(port_in_t *in)
{
    in->look = in->look_person = in->line_up_edge = in->event_plain = 0;
}

void port_after(port_in_t *in, port_act_t act, int heard, int mine)
{
    in->confirm = PA_NONE;
    // Any answer: the port has a printer that speaks, so the full sequence is not wanted.
    if (heard != PR_HEARD_NONE) in->full_due = in->silent = 0;
    switch (act) {
    case PA_ESCQ: {
        int asked_plain = in->event_plain, was_look = in->look;
        // The original ImageWriter has no self-ID: with its record listed, the line up and
        // silence are its answer (the board makes its record current).
        if (heard == PR_HEARD_NONE && in->iw1_listed && in->line_ready) {
            heard = PR_HEARD_IMAGEWRITER;
            mine = 1;
            in->full_due = in->silent = 0;
        }
        if (heard != PR_HEARD_NONE) {
            in->heard = heard;
            in->answering = mine ? 1 : 0;
        } else {
            in->answering = 0;
            if (!in->silent || !(in->look || in->line_up_edge)) silent_round(in);
            // Nothing said: the plain question follows at once, if this line-up or look
            // has not had it already.
            if (!asked_plain) in->last_plain_ms = port_plain_due(in->now_ms);
            else if (was_look) look_found_nothing(in);
        }
        events_over(in);
        break;
    }
    case PA_PLAIN:
        in->last_plain_ms = in->now_ms;
        in->plain_asked = 1;
        in->plain_unanswered = heard == PR_HEARD_NONE;
        if (heard != PR_HEARD_NONE) {
            in->heard = heard;
            in->answering = mine ? 1 : 0;
            events_over(in);                                      // answered: no ESC ?
        } else if (in->line_up_edge || (in->look && in->line_ready) || reask(in)) {
            in->event_plain = 1;                                  // ESC ? next (a re-ask's too, R20)
        } else {
            if (in->look) look_found_nothing(in);                 // a look with the line down
            else if (in->silent) silent_round(in);                // the cadence, where no ESC ? follows
            events_over(in);
        }
        break;
    case PA_STATUS: {
        // A StyleWriter record that was answering and now says nothing: one look, at once, still
        // the person's if theirs asked the status.
        int stopped = heard == PR_HEARD_NONE && in->answering;
        int person = in->look && in->look_person;
        in->last_status_ms = in->now_ms;
        events_over(in);
        in->look = stopped;
        in->look_person = stopped && person;
        in->answering = heard != PR_HEARD_NONE;
        if (heard != PR_HEARD_NONE) in->heard = heard;
        break;
    }
    case PA_FULL:
        in->full_due = 0;
        events_over(in);
        if (heard != PR_HEARD_NONE) {
            in->heard = heard;
            in->answering = mine ? 1 : 0;
        }
        break;
    case PA_QDID:
    case PA_QDSTATUS:
        in->last_qd_ms = in->now_ms;
        in->qd_asked = 1;
        in->qd_break = 0;
        events_over(in);
        in->answering = mine ? 1 : 0;
        if (heard != PR_HEARD_NONE) in->heard = heard;
        // A status that got nothing: the printer there is asked who it is, now.
        if (act == PA_QDSTATUS && heard == PR_HEARD_NONE)
            in->last_qd_ms = in->now_ms - PORT_QD_ID_EVERY_MS;
        break;
    case PA_KICK:
    case PA_NONE:
        break;
    }
}

void port_line_down(port_in_t *in)
{
    in->plain_asked = 0;
    in->plain_unanswered = 0;
}
