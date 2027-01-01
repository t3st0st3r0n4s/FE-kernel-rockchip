/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef AFR_READBACK_BOUNDARY_H
#define AFR_READBACK_BOUNDARY_H
/*
 * Readback verification for the DRM boundary transport.
 * Reuse the qualified cadence verifier; do not implement a second timing
 * classifier. A contiguous first post-stage DRM run corroborated by VTotal
 * readback is evidence of a scanout boundary, not proof of the first
 * physical latch or sink continuity. No callback or wire changes here.
 * Caller owns the generation and must invalidate on skipped delivery,
 * teardown, connector change or a new staging operation.
 */
#include "afr_cadence.h"
enum afr_rb_state { AFR_RB_OFF, AFR_RB_WAIT, AFR_RB_VERIFIED, AFR_RB_AMBIGUOUS };
struct afr_readback_boundary {
    struct afr_cadence cadence;
    unsigned long long stage_end, previous_seq, first_ns, first_seq, last_ns, last_seq;
    unsigned int generation, hz;
    enum afr_rb_state state;
};
static inline void afr_rb_reset(struct afr_readback_boundary *s)
{
    *s = (struct afr_readback_boundary){0};
}
static inline void afr_rb_gap(struct afr_readback_boundary *s)
{
    if (s->state != AFR_RB_OFF) {
        s->state = AFR_RB_AMBIGUOUS;
        s->first_ns = s->first_seq = 0;
    }
}
static inline int afr_rb_start_key(struct afr_readback_boundary *s,
                               unsigned int generation, unsigned long long key, unsigned int hz,
                               unsigned long long stage_end,
                               unsigned long long previous_seq,
                               const struct afr_media_plan *plan)
{
    afr_rb_reset(s);
    if (!stage_end || previous_seq == ~0ULL ||
        afr_cadence_start_key(&s->cadence,key,hz,stage_end,plan))
        return -1;
    s->generation = generation;
    s->hz = hz;
    s->stage_end = stage_end;
    s->previous_seq = previous_seq;
    s->state = AFR_RB_WAIT;
    return 0;
}
static inline int afr_rb_start(struct afr_readback_boundary *s,
                               unsigned int generation, unsigned int hz,
                               unsigned long long stage_end,
                               unsigned long long previous_seq,
                               const struct afr_media_plan *plan)
{
    return afr_rb_start_key(s,generation,
        afr_rate_key(afr_rate_numerator(hz),afr_rate_denominator(hz)),hz,stage_end,previous_seq,plan);
}
static inline void afr_rb_sample(struct afr_readback_boundary *s,
                                 unsigned int generation,
                                 unsigned long long seq, unsigned long long ns,
                                 unsigned int total)
{
    unsigned int previous;
    if (s->state != AFR_RB_WAIT) return;
    if (generation != s->generation || ns < s->stage_end ||
        ns >= s->cadence.deadline ||
        (!s->first_ns && seq != s->previous_seq + 1) ||
        (s->first_ns && (seq != s->last_seq + 1 || ns <= s->last_ns)) ||
        !afr_cadence_total_valid(&s->cadence,total)) {
        afr_rb_gap(s);
        return;
    }
    previous = s->cadence.good;
    afr_cadence_frame(&s->cadence, ns, total);
    if (!s->first_ns) {
        s->first_ns = ns;
        s->first_seq = seq;
    } else if (!s->hz && s->cadence.staged && previous==7 &&
               s->cadence.good==7 &&
               s->cadence.fractional_start>s->first_ns) {
        /* V3 reports the start of the actual verified rolling window,
         * not a rejected earlier endpoint. Sequence continuity above
         * remains mandatory; this is not a retry after a delivery gap. */
        s->first_ns=s->cadence.fractional_start;
        s->first_seq=seq-s->cadence.good;
    } else if (s->cadence.good != previous + 1) {
        /* A gap or broken phase is not an overlapping valid window. */
        afr_rb_gap(s);
        return;
    }
    s->last_ns = ns;
    s->last_seq = seq;
    if (s->cadence.status == AFR_CADENCE_CONFIRMED)
        s->state = AFR_RB_VERIFIED;
    else if (s->cadence.status != AFR_CADENCE_PENDING)
        afr_rb_gap(s);
}
/* Early applied-time estimate. Reuse the first
 * post-stage DRM sample already accepted by the existing readback tracker.
 * Neither this estimate nor matching register readback attests actual
 * cadence, an exact latch or the sink. Do not use it as V1 confirmation.
 * Caller must also verify live connection, ownership and nonfailed cadence.
 * Expire at the original request deadline; never extend the observation.
 */
static inline unsigned long long afr_rb_first_estimate_key_ns(
        const struct afr_readback_boundary *s, unsigned int generation,
        unsigned long long key, unsigned long long now)
{
    if ((s->state != AFR_RB_WAIT && s->state != AFR_RB_VERIFIED) ||
        s->generation != generation || s->cadence.rate_key != key ||
        !s->first_ns || s->first_ns < s->stage_end ||
        s->last_ns < s->first_ns || now < s->last_ns ||
        now >= s->cadence.deadline ||
        s->first_seq != s->previous_seq + 1)
        return 0;
    return s->first_ns;
}
/* Use only with the same live confirmed hardware generation/rate.
 * A retired or stale run cannot escape as a timing estimate. */
static inline unsigned long long afr_rb_verified_key_ns(
        const struct afr_readback_boundary *s, unsigned int generation,
        unsigned long long key, unsigned long long confirm_ns)
{
    return s->state == AFR_RB_VERIFIED && generation == s->generation &&
           key == s->cadence.rate_key && confirm_ns >= s->last_ns &&
           confirm_ns < s->cadence.deadline ?
           s->first_ns : 0;
}
static inline unsigned long long afr_rb_first_estimate_ns(
        const struct afr_readback_boundary *s,unsigned int generation,
        unsigned int hz,unsigned long long now)
{
    return afr_rb_first_estimate_key_ns(s,generation,
        afr_rate_key(afr_rate_numerator(hz),afr_rate_denominator(hz)),now);
}
static inline unsigned long long afr_rb_verified_ns(
        const struct afr_readback_boundary *s,unsigned int generation,
        unsigned int hz,unsigned long long confirm_ns)
{
    return afr_rb_verified_key_ns(s,generation,
        afr_rate_key(afr_rate_numerator(hz),afr_rate_denominator(hz)),confirm_ns);
}
#endif
