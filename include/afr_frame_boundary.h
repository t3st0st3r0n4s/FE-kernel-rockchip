/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef AFR_FRAME_BOUNDARY_H
#define AFR_FRAME_BOUNDARY_H
#include "afr_media_wire.h"
/*
 * Independent observation of the DRM-visible frame sequence.
 * V1 hardware cadence confirmation remains authoritative for its original
 * purpose. This records the start of the first verified uninterrupted
 * target-period run, not an unconditionally exact hardware latch instant.
 * Caller supplies actual DRM vblank sequence/timestamp for a delivered
 * event, NEVER an IRQ arrival or reused last-vblank sample.
 * Caller serializes access and resets on every arm/teardown/fault.
 */
struct afr_frame_boundary {
    unsigned long long submitted_ns, last_ns, last_seq, rate_key, period_ns, budget_ns;
    unsigned long long candidate_ns, candidate_seq;
    unsigned long long verified_ns, verified_seq;
    unsigned int target_hz, good;
    unsigned int have_last, ambiguous, valid;
};

static inline void afr_boundary_reset(struct afr_frame_boundary *s)
{
    *s = (struct afr_frame_boundary){0};
}

static inline int afr_boundary_start_key(struct afr_frame_boundary *s,
                    unsigned long long key, unsigned int legacy_tag,
                    unsigned long long submitted_ns)
{
    afr_boundary_reset(s);
    s->period_ns=afr_key_period_ns(key);
    s->budget_ns=legacy_tag ? 250000000ULL : afr_rate_budget_ns(key);
    if (!s->period_ns || !s->budget_ns || !submitted_ns) return -1;
    s->rate_key=key;
    s->target_hz=legacy_tag;
    s->submitted_ns=submitted_ns;
    if (legacy_tag==60) s->period_ns=16666667ULL;
    return 0;
}
static inline int afr_boundary_start(struct afr_frame_boundary *s,
                    unsigned int hz, unsigned long long submitted_ns)
{
    if (hz!=50 && hz!=60) {
        afr_boundary_reset(s);
        return -1;
    }
    return afr_boundary_start_key(s,afr_rate_key(hz,1),hz,submitted_ns);
}

static inline void afr_boundary_gap(struct afr_frame_boundary *s)
{
    if (!s->rate_key) return;
    s->ambiguous = 1;
    s->have_last = 0;
    s->good = 0;
    s->candidate_ns = s->candidate_seq = 0;
    s->verified_ns = s->verified_seq = 0;
    s->valid = 0;
}

static inline void afr_boundary_sample(struct afr_frame_boundary *s,
                    unsigned long long seq, unsigned long long ns)
{
    unsigned long long period, delta;
    if (!s->rate_key || s->valid) return;
    /* The first observed boundary must not precede submission. */
    if (ns < s->submitted_ns) return;
    if (ns - s->submitted_ns >= s->budget_ns) {
        afr_boundary_gap(s);
        s->target_hz = 0;
        s->rate_key=0;
        return;
    }
    if (!s->have_last) {
        s->have_last = 1;
        s->last_ns = ns;
        s->last_seq = seq;
        return;
    }
    if (seq != s->last_seq + 1 || ns <= s->last_ns) {
        afr_boundary_gap(s);
        s->have_last = 1;
        s->last_ns = ns;
        s->last_seq = seq;
        return;
    }
    period = s->period_ns;
    delta = ns - s->last_ns;
    if (delta + 1000000ULL >= period && delta <= period + 1000000ULL) {
        if (!s->good) {
            s->candidate_ns = s->last_ns;
            s->candidate_seq = s->last_seq;
        }
        if (++s->good == 3) {
            s->verified_ns = s->candidate_ns;
            s->verified_seq = s->candidate_seq;
            s->valid = 1;
        }
    } else {
        /* A broken candidate run is evidence of ambiguity, not a
         * reason to fabricate an earlier boundary by subtraction. */
        if (s->good) s->ambiguous = 1;
        s->good = 0;
        s->candidate_ns = s->candidate_seq = 0;
    }
    s->last_ns = ns;
    s->last_seq = seq;
}
#endif
