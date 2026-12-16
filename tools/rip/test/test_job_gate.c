// SPDX-License-Identifier: GPL-3.0-or-later
// Host test for the job lock as anything but a print job takes it (job_gate): an update, the
// settings page's actions, and a tap of the test button, which is remembered instead of waited
// for.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "job_gate.h"

// The job lock on a made-up clock: who holds it from when to when, and whether that is a job.
// A job that asks while the lock is taken is turned away and raises `waiting`, as doc_claim
// does.
static struct {
    uint32_t now, from, until;          // held [from, until)
    uint32_t job_from;                  // the holder is a job from here on (its flags go up)
    uint32_t asks_at;                   // a job asks here, 0 never
    int waiting, mine, gives;
} L;

static int l_held(void) { return L.now >= L.from && L.now < L.until; }
static int l_try(void) { assert(!L.mine); return L.mine = !l_held(); }
static void l_unlock(void) { assert(L.mine); L.mine = 0; L.gives++; }
static int l_job_on(void) { return l_held() && L.now >= L.job_from; }
static int l_waiting(void) { return L.waiting; }
static void l_clear(void) { L.waiting = 0; }
static void l_rest(uint32_t ms)
{
    assert(ms == JOB_GATE_REST_MS && !L.mine);      // it never rests with the lock
    for (; ms; ms--) {
        L.now++;
        if (L.asks_at && L.now == L.asks_at && l_held()) L.waiting = 1;
    }
}

static const job_gate_t UPDATE = { l_try, l_unlock, l_job_on, l_waiting, l_clear, l_rest };
static const job_gate_t ASK = { .try_lock = l_try, .unlock = l_unlock, .job_on = l_job_on,
                                .rest = l_rest };
#define NO_JOB UINT32_MAX

// The lock held for `until` ms, by a job from `job_from`; a job asks at `asks_at`.
static void hold(uint32_t until, uint32_t job_from, uint32_t asks_at)
{
    memset(&L, 0, sizeof L);
    L.until = until;
    L.job_from = job_from;
    L.asks_at = asks_at;
    L.waiting = 1;                      // left from an old refusal: not this one's
}

static job_gate_res_t take(const job_gate_t *g, uint32_t until, uint32_t job_from,
                           uint32_t asks_at, uint32_t wait_ms)
{
    hold(until, job_from, asks_at);
    return job_gate_take(g, wait_ms);
}

// What is true of an update and of a person's ask alike.
static void both(const job_gate_t *g)
{
    // Free: taken at once, whatever job was turned away before.
    assert(take(g, 0, NO_JOB, 0, 3000) == JOB_GATE_TAKEN && L.mine && L.now == 0);
    assert(take(g, 0, NO_JOB, 0, 0) == JOB_GATE_TAKEN && L.mine);

    // A job, test page or cleaning: refused at once, the lock left alone.
    assert(take(g, 60000, 0, 0, 3000) == JOB_GATE_JOB && !L.mine && L.now == 0 && !L.gives);

    // The port task's 0.25 s question, and a StyleWriter's status that gets nothing: waited out.
    assert(take(g, 250, NO_JOB, 0, 3000) == JOB_GATE_TAKEN && L.mine && L.now == 250);
    assert(take(g, 2300, NO_JOB, 0, 3000) == JOB_GATE_TAKEN && L.mine && L.now == 2300);
    assert(take(g, 3000, NO_JOB, 0, 3000) == JOB_GATE_TAKEN && L.mine && L.now == 3000);

    // Its 18.5 s reset: too long for the web server's task, never called a job, and the wait is
    // bounded.
    assert(take(g, 18500, NO_JOB, 0, 3000) == JOB_GATE_HELD && !L.mine && L.now == 3000);
    assert(take(g, 18500, NO_JOB, 0, 25000) == JOB_GATE_TAKEN && L.mine && L.now == 18500);
    assert(take(g, 100, NO_JOB, 0, 0) == JOB_GATE_HELD && !L.mine && L.now == 0);

    // A job that has the lock with its flags not up yet is a job by the next look.
    assert(take(g, 60000, 10, 0, 3000) == JOB_GATE_JOB && !L.mine && L.now == JOB_GATE_REST_MS);

    // A job that takes the lock as the question ends.
    assert(take(g, 60000, 250, 0, 3000) == JOB_GATE_JOB && !L.mine && L.now == 250);
}

static void update(void)
{
    // A job turned away during the question goes first: the update stops waiting, or gives
    // back the lock it got as the job asked.
    assert(take(&UPDATE, 2300, NO_JOB, 120, 3000) == JOB_GATE_JOB_CAME && !L.mine && L.now == 150);
    assert(take(&UPDATE, 240, NO_JOB, 230, 3000) == JOB_GATE_JOB_CAME && !L.mine && L.now == 250 &&
           L.gives == 1);
}

static void ask(void)
{
    // A person's ask came before the job that was turned away, and is not given up for it. Nor
    // does it clear the flag, which is an update's to read.
    assert(take(&ASK, 2300, NO_JOB, 120, 3000) == JOB_GATE_TAKEN && L.mine && L.now == 2300);
    assert(L.waiting);
}

// The button's poll task from a tap at `tap_at`, a look every 10 ms: the answer, with L.now at
// the look that gave it. `again_at` is one more tap, 0 none.
#define POLL_MS 10
#define TAP_WAIT 3000
static job_gate_res_t tap_at(job_tap_t *t, uint32_t tap, uint32_t again_at)
{
    for (L.now = tap;; L.now += POLL_MS) {
        uint32_t look_at = L.now;
        if (look_at == tap || (again_at && look_at == again_at)) job_tap(t, look_at);
        assert(t->on);
        job_gate_res_t r = job_tap_look(t, &ASK, look_at, TAP_WAIT);
        assert(L.now == look_at);               // a look never waits: the poll task times the button
        if (!t->on) return r;
        assert(r == JOB_GATE_HELD && !L.mine);
    }
}

static void tap(void)
{
    job_tap_t t = { 0 };

    // Nothing holds the lock: the page starts at the tap.
    hold(0, NO_JOB, 0);
    assert(tap_at(&t, 1000, 0) == JOB_GATE_TAKEN && L.mine && L.now == 1000);

    // The port task's question: the page starts at the first poll after it.
    hold(1250, NO_JOB, 0);
    assert(tap_at(&t, 1000, 0) == JOB_GATE_TAKEN && L.mine && L.now == 1250);
    hold(3300, NO_JOB, 0);
    assert(tap_at(&t, 1000, 0) == JOB_GATE_TAKEN && L.mine && L.now == 3300);

    // A job on at the tap: busy at once.
    hold(60000, 0, 0);
    assert(tap_at(&t, 1000, 0) == JOB_GATE_JOB && !L.mine && L.now == 1000);

    // A job that takes the lock while the tap waits: busy then, and the tap is gone, so no page
    // comes out after the job.
    hold(60000, 1500, 0);
    assert(tap_at(&t, 1000, 0) == JOB_GATE_JOB && !L.mine && L.now == 1500 && !t.on);

    // The 18.5 s reset: busy once the wait is up.
    hold(19500, NO_JOB, 0);
    assert(tap_at(&t, 1000, 0) == JOB_GATE_HELD && !L.mine && L.now == 1000 + TAP_WAIT && !t.on);

    // A second tap while the first waits is the same wish: one page, and the wait is the first's.
    hold(1500, NO_JOB, 0);
    assert(tap_at(&t, 1000, 1300) == JOB_GATE_TAKEN && L.mine && L.now == 1500 && !t.on);
    hold(19500, NO_JOB, 0);
    assert(tap_at(&t, 1000, 3900) == JOB_GATE_HELD && L.now == 1000 + TAP_WAIT);

    // Across the 32-bit millisecond clock's wrap. The lock's own clock here doesn't wrap: held
    // from before the tap to the end of time, then free.
    memset(&t, 0, sizeof t);
    hold(UINT32_MAX, NO_JOB, 0);
    uint32_t t0 = 0xFFFFFFFFu - 1000;
    job_tap(&t, t0);
    L.now = 5;
    assert(job_tap_look(&t, &ASK, t0 + TAP_WAIT - 1, TAP_WAIT) == JOB_GATE_HELD && t.on);
    assert(job_tap_look(&t, &ASK, t0 + TAP_WAIT, TAP_WAIT) == JOB_GATE_HELD && !t.on);
}

int main(void)
{
    both(&UPDATE);
    both(&ASK);
    update();
    ask();
    tap();
    printf("job_gate: ok\n");
    return 0;
}
