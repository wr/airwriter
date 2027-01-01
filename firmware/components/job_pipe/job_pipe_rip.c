// SPDX-License-Identifier: GPL-3.0-or-later
#include "job_pipe_rip.h"

ripjob_cfg_t job_pipe_rip_cfg(ripjob_cfg_t base, int (*colour_ok)(void *ctx), void *colour_ctx,
                              const job_pipe_target_t *t)
{
    if (!t) {
        base.colour = colour_ok ? colour_ok(colour_ctx) : 0;
        return base;
    }
    if (t->iw) {                                   // W-1090: the ImageWriter's rip, elsewhere
        base.dither = t->dither;
        base.gain   = t->gain;
        base.dark   = t->dark;
        base.colour = t->colour_ok ? t->colour_ok(t->colour_ctx) : t->colour;
        return base;
    }
    base.caps       = t->caps;
    base.stage      = t->stage;
    base.dither     = t->dither;
    base.gain       = t->gain;
    base.dark       = 0;                           // the ImageWriter's
    base.colour     = t->colour_ok ? t->colour_ok(t->colour_ctx) : t->colour;
    base.tone       = t->tone;
    base.lineart    = t->lineart;
    base.lineart_light = 0;
    base.inkjet     = t->inkjet;
    base.top_margin = 0;
    base.again      = t->again;
    base.again_ctx  = t->read_ctx;
    return base;
}

int job_pipe_buffered(const job_pipe_target_t *t, int have_ring)
{
    return have_ring && (!t || t->iw || (t->buffered && !t->keep));
}

int job_pipe_continuous(const job_pipe_target_t *t, int continuous)
{
    return !t ? continuous : t->iw ? t->continuous : 0;
}

int job_pipe_keeps(const job_pipe_target_t *t, int have_pool)
{
    return have_pool && t && t->keep;
}

job_pipe_prn_t job_pipe_prn_for(const job_pipe_target_t *t,
                                void (*out)(void *ctx, const uint8_t *buf, size_t n),
                                void *out_ctx)
{
    if (t && t->prn) return (job_pipe_prn_t){ t->prn, t->prn_ctx };
    return (job_pipe_prn_t){ out, out_ctx };
}

void jp_pages_reset(jp_pages_t *l)
{
    *l = (jp_pages_t){ 0 };
}

void jp_pages_end(jp_pages_t *l, size_t at, int pages)
{
    int i;
    if (l->n == JP_PAGE_MARKS) {
        i = (l->head + l->n - 1) % JP_PAGE_MARKS;
    } else {
        i = (l->head + l->n) % JP_PAGE_MARKS;
        l->n++;
    }
    l->at[i] = at;
    l->pages[i] = pages;
}

int jp_pages_out(jp_pages_t *l, size_t out)
{
    int was = l->done;
    while (l->n && l->at[l->head] <= out) {
        if (l->pages[l->head] > l->done) l->done = l->pages[l->head];
        l->head = (l->head + 1) % JP_PAGE_MARKS;
        l->n--;
    }
    return l->done > was ? l->done : 0;
}
