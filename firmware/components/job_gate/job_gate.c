// SPDX-License-Identifier: GPL-3.0-or-later
// How anything but a print job takes the job lock, pure C (job_gate.h).
#include "job_gate.h"

job_gate_res_t job_gate_take(const job_gate_t *g, uint32_t wait_ms)
{
    if (g->job_waiting_clear) g->job_waiting_clear();
    for (uint32_t waited = 0;; waited += JOB_GATE_REST_MS) {
        if (g->try_lock()) {
            if (!g->job_waiting || !g->job_waiting()) return JOB_GATE_TAKEN;
            g->unlock();
            return JOB_GATE_JOB_CAME;
        }
        if (g->job_on()) return JOB_GATE_JOB;
        if (g->job_waiting && g->job_waiting()) return JOB_GATE_JOB_CAME;
        if (waited >= wait_ms) return JOB_GATE_HELD;
        g->rest(JOB_GATE_REST_MS);
    }
}

void job_tap(job_tap_t *t, uint32_t now_ms)
{
    if (t->on) return;
    t->on = 1;
    t->t0 = now_ms;
}

job_gate_res_t job_tap_look(job_tap_t *t, const job_gate_t *g, uint32_t now_ms, uint32_t wait_ms)
{
    job_gate_res_t r = job_gate_take(g, 0);
    t->on = r == JOB_GATE_HELD && now_ms - t->t0 < wait_ms;
    return r;
}
