/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef AFR_CADENCE_H
#define AFR_CADENCE_H
#include "afr_vrr_contract.h"
#include "afr_media_rate.h"
#include "afr_media_wire.h"
#define AFR_RATE_5994 5994U
/* IRQ arrival time is a VOP frame-start witness, not sink acknowledgement.
 * Skip the first interval after programming; require three consecutive
 * complete intervals. All accesses serialized by the caller.
 */
#define AFR_CADENCE_TIMEOUT_NS 250000000ULL
#define AFR_CADENCE_TOL_NS 1000000ULL
enum afr_cadence_status { AFR_CADENCE_OFF, AFR_CADENCE_PENDING,
	AFR_CADENCE_CONFIRMED, AFR_CADENCE_FAILED };
struct afr_cadence {
	unsigned long long deadline, last, submitted_ns, rate_key;
	unsigned int staged;
	unsigned int hz, good;
	unsigned long long fractional_start;
	unsigned int fractional_previous, fractional_ceil;
	enum afr_cadence_status status;
    struct afr_media_plan extended_plan;
    unsigned long long extended_period_ns;
    unsigned int extended_ceil;
    long long phase_low, phase_high;
    /* V3-only rolling history of eight actual interval starts/line choices. */
    unsigned long long window_start[8];
    unsigned int window_ceil;
};
static inline void afr_cadence_reset(struct afr_cadence *s)
{
	*s = (struct afr_cadence){0};
}
/* One per-target capability check, using the actual physical timing.
 * Keep existing transport support distinct from generic arithmetic.
 * Fractional floor policy remains limited to the qualified cinema tags.
 */
static inline int afr_transport_plan(unsigned int tag, unsigned int clock,
        unsigned int htotal, unsigned int base_vtotal, unsigned int max_vtotal,
        unsigned int min_hz, unsigned int max_hz, struct afr_media_plan *p)
{
    unsigned long long key = afr_rate_key(afr_rate_numerator(tag), afr_rate_denominator(tag));
    struct afr_media_plan next;
    unsigned long long pixels=(unsigned long long)htotal*base_vtotal;
    unsigned long long pixel_clock=(unsigned long long)clock*1000;
    if (!pixels || !pixel_clock || pixel_clock % pixels ||
        pixel_clock / pixels != 60 ||
        (tag != 50 && tag != 60 && !afr_staged_rate(tag)))
        return -EINVAL;
    if (!p || afr_media_plan_key_quantum(key,clock,htotal,base_vtotal,max_vtotal,
            min_hz,max_hz,afr_staged_rate(tag) ? 2 : 1,
            afr_extended_rate(tag) ? AFR_MEDIA_FRACTIONAL_FLOOR_CANDIDATE :
                                     AFR_MEDIA_STRICT_FRAME_RANGE,&next))
        return -EINVAL;
    if (!afr_staged_rate(tag) && next.remainder)
        return -EINVAL; /* fixed integer stage requires an exact total */
    next.rate_id=afr_rate_code(tag);
    *p=next;
    return 0;
}
/* Prospective HDMI range, deliberately independent of an EDID timing.
 * Per-mode line quantization and actual VOP limit are separate predicates. */
static inline unsigned int afr_sink_range_rate_mask(unsigned int min_hz,
        unsigned int max_hz)
{
    unsigned int mask=0,id;
    if (!min_hz || min_hz>60 || max_hz<60 || min_hz>max_hz)
        return 0;
    for (id=1;id<=5;++id) {
        unsigned int tag=afr_rate_tag(id);
        unsigned int n=afr_rate_numerator(tag),d=afr_rate_denominator(tag);
        if ((unsigned long long)n > (unsigned long long)max_hz*d)
            continue;
        if (afr_extended_rate(tag)) {
            if ((unsigned long long)n*1001 < (unsigned long long)min_hz*d*1000)
                continue;
        } else if ((unsigned long long)n < (unsigned long long)min_hz*d)
            continue;
        mask |= afr_rate_cap_bit(tag);
    }
    return mask;
}

/* Same planner as atomic_check; representation is not capability. */
static inline unsigned int afr_transport_rate_mask(unsigned int clock,
        unsigned int htotal, unsigned int base_vtotal, unsigned int max_vtotal,
        unsigned int min_hz, unsigned int max_hz)
{
    unsigned int id, mask = 0;
    struct afr_media_plan plan;
    for (id = 1; id <= 5; ++id) {
        unsigned int tag = afr_rate_tag(id);
        if (!afr_transport_plan(tag, clock, htotal, base_vtotal, max_vtotal,
                                min_hz, max_hz, &plan))
            mask |= afr_rate_cap_bit(tag);
    }
    /* Base restoration must remain possible. */
    return mask & afr_rate_cap_bit(60) ? mask : 0;
}
static inline void afr_cadence_clear_window(struct afr_cadence *s)
{
    s->last=0;
    s->good=0;
    s->fractional_start=0;
    s->fractional_previous=0;
    s->fractional_ceil=0;
    s->extended_ceil=0;
    s->window_ceil=0;
    s->phase_low=0;
    s->phase_high=s->extended_plan.divisor ? s->extended_plan.divisor-1 : 0;
}
static inline int afr_cadence_total_valid(const struct afr_cadence *s,unsigned int total)
{
    return s->rate_key && s->extended_plan.floor_lines &&
        (!s->hz || s->extended_plan.rate_id==afr_rate_code(s->hz)) &&
        (total==s->extended_plan.floor_lines ||
         total==s->extended_plan.ceil_lines);
}
static inline int afr_cadence_start_key(struct afr_cadence *s,
                   unsigned long long key, unsigned int legacy_tag,
                   unsigned long long now, const struct afr_media_plan *plan)
{
    unsigned long long budget = legacy_tag ? AFR_CADENCE_TIMEOUT_NS : afr_rate_budget_ns(key);
    unsigned long long period = afr_key_period_ns(key);
    *s = (struct afr_cadence){ .submitted_ns=now, .rate_key=key,
        .hz=legacy_tag, .status=AFR_CADENCE_PENDING };
    if ((legacy_tag && legacy_tag!=50 && legacy_tag!=60 &&
         legacy_tag!=AFR_RATE_5994 && !afr_extended_rate(legacy_tag)) ||
        !budget || now > ~0ULL-budget || !period ||
        !plan || (legacy_tag && plan->rate_id!=afr_rate_code(legacy_tag)) ||
        (!legacy_tag && plan->rate_id) ||
        !plan->floor_lines || plan->ceil_lines<plan->floor_lines ||
        !plan->divisor || plan->remainder>=plan->divisor ||
        (legacy_tag && !afr_staged_rate(legacy_tag) && plan->remainder)) {
        s->status=AFR_CADENCE_FAILED;
        return -EINVAL;
    }
    s->deadline=now+budget;
    s->staged=legacy_tag ? afr_staged_rate(legacy_tag) : !!plan->remainder;
    s->extended_plan=*plan;
    s->extended_period_ns=period;
    /* Retain the old rounding convention for the legacy 60Hz witness. */
    if (legacy_tag==60) s->extended_period_ns=16666667ULL;
    afr_cadence_clear_window(s);
    return 0;
}
static inline int afr_cadence_start(struct afr_cadence *s, unsigned int hz,
                   unsigned long long now, const struct afr_media_plan *plan)
{
    if (hz != 50 && hz != 60 && hz != AFR_RATE_5994 && !afr_extended_rate(hz))
        return -EINVAL;
    return afr_cadence_start_key(s,
        afr_rate_key(afr_rate_numerator(hz),afr_rate_denominator(hz)),hz,now,plan);
}
static inline enum afr_cadence_status afr_cadence_read(const struct afr_cadence *s,
						       unsigned long long now)
{
	if (s->status == AFR_CADENCE_PENDING && now >= s->deadline)
		return AFR_CADENCE_FAILED;
	return s->status;
}
/* Phase bounds describe one possible initial accumulator value for
 * every prefix of the observed interval window. */
static inline int afr_cinema_add_phase(struct afr_cadence *s, unsigned int ceil)
{
    const struct afr_media_plan *p=&s->extended_plan;
    long long lower,upper;
    s->extended_ceil += ceil;
    ++s->good;
    lower=(long long)s->extended_ceil*p->divisor-(long long)s->good*p->remainder;
    upper=lower+p->divisor-1;
    if (lower>s->phase_low) s->phase_low=lower;
    if (upper<s->phase_high) s->phase_high=upper;
    return s->phase_low<=s->phase_high;
}

/* Eight complete delivered intervals, not an entire phase cycle.
 * All prefixes must fit one initial accumulator phase and actual elapsed
 * time must agree within 50us. V3 evaluates overlapping windows when
 * endpoint timestamp noise invalidates an otherwise coherent window;
 * do not discard seven valid intervals, extend the deadline or relax
 * either test. Legacy transports retain their original window semantics. */
static inline void afr_cinema_slide(struct afr_cadence *s)
{
    unsigned int i;
    s->window_ceil >>= 1;
    for (i=0;i<7;++i) s->window_start[i]=s->window_start[i+1];
    s->fractional_start=s->window_start[0];
    s->good=0;
    s->extended_ceil=0;
    s->phase_low=0;
    s->phase_high=s->extended_plan.divisor-1;
    for (i=0;i<7;++i)
        if (!afr_cinema_add_phase(s,(s->window_ceil>>i)&1U)) {
            /* An already coherent suffix cannot fail; fail closed if it does. */
            unsigned long long last=s->last;
            afr_cadence_clear_window(s);
            s->last=last;
            return;
        }
}
static inline void afr_cinema_frame(struct afr_cadence *s,
                                    unsigned long long now,unsigned int total)
{
    const struct afr_media_plan *p=&s->extended_plan;
    unsigned long long elapsed,expected;
    unsigned int ceil;
    if (!afr_cadence_total_valid(s,total) || !s->last || now<=s->last ||
        now-s->last + AFR_CADENCE_TOL_NS < s->extended_period_ns ||
        now-s->last > s->extended_period_ns+AFR_CADENCE_TOL_NS) {
        afr_cadence_clear_window(s);
        s->last=now;
        return;
    }
    if (!s->good) s->fractional_start=s->last;
    ceil=total==p->ceil_lines && p->remainder;
    if (!s->hz) {
        s->window_start[s->good]=s->last;
        s->window_ceil |= ceil << s->good;
    }
    s->last=now;
    if (!afr_cinema_add_phase(s,ceil)) {
        afr_cadence_clear_window(s);
        s->last=now;
        return;
    }
    if (s->good==8) {
        elapsed=now-s->fractional_start;
        expected=8*s->extended_period_ns;
        if (elapsed+50000ULL>=expected && elapsed<=expected+50000ULL)
            s->status=AFR_CADENCE_CONFIRMED;
        else if (!s->hz)
            afr_cinema_slide(s);
        else {
            afr_cadence_clear_window(s);
            s->last=now;
        }
    }
}
static inline void afr_cadence_frame(struct afr_cadence *s, unsigned long long now,
				     unsigned int vtotal)
{
	unsigned long long period, delta;
	if (s->status != AFR_CADENCE_PENDING)
		return;
	if (afr_cadence_read(s, now) == AFR_CADENCE_FAILED) {
		s->status = AFR_CADENCE_FAILED;
		return;
	}
    if (s->staged) {
        afr_cinema_frame(s,now,vtotal);
        return;
    }
	period = s->extended_period_ns;
	if (!s->last || now <= s->last) {
		s->last = now;
		s->good = 0;
		return;
	}
	delta = now - s->last;
	s->last = now;
	if (!afr_cadence_total_valid(s,vtotal) ||
	    delta + AFR_CADENCE_TOL_NS < period ||
	    delta > period + AFR_CADENCE_TOL_NS) {
		s->good = 0;
		return;
	}
	if (++s->good >= 3)
		s->status = AFR_CADENCE_CONFIRMED;
}
#endif
