/* SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0 */
/* Shared private rational media-rate contract. Pure C/C++ arithmetic only.
 * The rate ID is NOT the legacy integer VRR property value. A candidate
 * kernel/HWC pair must explicitly agree on transport before enabling code 3.
 * Keep the accepted integer kernel and its V1 ABI unchanged.
 * Generic rate arithmetic does not imply wire or sink capability.
 */
#ifndef AFR_MEDIA_RATE_H
#define AFR_MEDIA_RATE_H
#include "afr_media_wire.h"
enum afr_media_rate_id {
    AFR_MEDIA_OFF = 0, AFR_MEDIA_50 = 1, AFR_MEDIA_60 = 2,
    AFR_MEDIA_5994 = 3
};
struct afr_media_rate {
    unsigned int numerator, denominator;
};
static inline struct afr_media_rate afr_media_rate_value(unsigned int id)
{
    struct afr_media_rate r = {0, 0};
    switch (id) {
    case AFR_MEDIA_50: r.numerator = 50; r.denominator = 1; break;
    case AFR_MEDIA_60: r.numerator = 60; r.denominator = 1; break;
    case AFR_MEDIA_5994: r.numerator = 60000; r.denominator = 1001; break;
    }
    return r;
}
static inline unsigned int afr_media_period_ns(unsigned int id)
{
    struct afr_media_rate r = afr_media_rate_value(id);
    if (!r.numerator) return 0;
    /* Truncated nanoseconds, like the existing integer HWC policy. */
    return (unsigned int)(1000000000ULL * r.denominator / r.numerator);
}
struct afr_media_plan {
    unsigned int rate_id, floor_lines, ceil_lines;
    unsigned int remainder, divisor;
};
static inline unsigned int afr_media_gcd(unsigned int a, unsigned int b)
{
    while (b) { unsigned int t = a % b; a = b; b = t; }
    return a;
}
/* The existing accepted V1 transport is deliberately limited to the
 * IDs above. The calculation, however, works for any exact positive
 * rational rate and any caller-validated progressive physical base.
 * max_vtotal is the caller's actual register/porch limit, not an EDID mode.
 */
enum afr_media_floor_policy {
    AFR_MEDIA_STRICT_FRAME_RANGE = 0,
    /* Collabora v2 fixed-rate lower-bound rule: target >= min / 1.001.
     * Floor/ceil quantization can extend an individual interval by < quantum.
     * Candidate only; never silently use this in an accepted V1 session. */
    AFR_MEDIA_FRACTIONAL_FLOOR_CANDIDATE = 1
};

static inline int afr_media_mul64(unsigned long long a, unsigned long long b,
                                  unsigned long long *out)
{
    if (b && a > ~0ULL / b) return -1;
    *out = a * b;
    return 0;
}

static inline unsigned long long afr_media_gcd64(unsigned long long a,
                                                 unsigned long long b)
{
    while (b) { unsigned long long t = a % b; a = b; b = t; }
    return a;
}

/* Return the exact positive presentation multiplier, not a choice of
 * Android mode. AOSP owns policy and selects among actual admitted configs.
 * E.g. 24000/1001 -> 48000/1001 is x2, 24000/1001 -> 48 is not exact.
 */
static inline unsigned int afr_media_exact_multiple(struct afr_media_rate content,
                                                     struct afr_media_rate output)
{
    unsigned long long n, d, q;
    if (!content.numerator || !content.denominator ||
        !output.numerator || !output.denominator) return 0;
    n = (unsigned long long)output.numerator * content.denominator;
    d = (unsigned long long)output.denominator * content.numerator;
    q = n / d;
    return n % d || !q || q > ~0U ? 0 : (unsigned int)q;
}

/* Process-context calculation. No I/O, frame scheduling, registration,
 * mode inventory mutation, or clock/link changes. All products checked.
 * Output remains unchanged on failure. The plan contains no generic wire
 * ID; callers must separately prove actual kernel/HWC transport support.
 */
static inline int afr_media_plan_fixed(struct afr_media_rate rate,
        unsigned int clock_khz, unsigned int htotal, unsigned int base_vtotal,
        unsigned int max_vtotal, unsigned int min_hz, unsigned int max_hz,
        unsigned int quantum, enum afr_media_floor_policy policy,
        struct afr_media_plan *out)
{
    struct afr_media_plan p;
    unsigned long long clock, total, divisor, floor, ceil, rem, gcd;
    unsigned long long base_pixels, limit, min_scaled, target_scaled;
    if (!out || !rate.numerator || !rate.denominator || !clock_khz ||
        !htotal || !base_vtotal || max_vtotal < base_vtotal ||
        !min_hz || min_hz > max_hz || (quantum != 1 && quantum != 2) ||
        (policy != AFR_MEDIA_STRICT_FRAME_RANGE &&
         policy != AFR_MEDIA_FRACTIONAL_FLOOR_CANDIDATE))
        return -1;
    clock = (unsigned long long)clock_khz * 1000;
    if (afr_media_mul64(htotal, base_vtotal, &base_pixels) ||
        afr_media_mul64(base_pixels, max_hz, &limit) || clock > limit ||
        afr_media_mul64(base_pixels, min_hz, &limit) || clock < limit)
        return -1;
    if (policy == AFR_MEDIA_FRACTIONAL_FLOOR_CANDIDATE) {
        /* Mean rate >= advertised min * 1000 / 1001. Keep the
         * source's nominal max and actual physical base ceiling. */
        target_scaled = (unsigned long long)rate.numerator * 1001;
        if (afr_media_mul64((unsigned long long)min_hz * 1000,
                            rate.denominator, &min_scaled) ||
            target_scaled < min_scaled)
            return -1;
    }
    if (afr_media_mul64(clock, rate.denominator, &total) ||
        afr_media_mul64(rate.numerator, htotal, &divisor) ||
        afr_media_mul64(divisor, quantum, &divisor) || !divisor)
        return -1;
    floor = (total / divisor) * quantum;
    rem = total % divisor;
    if (floor < base_vtotal || floor > max_vtotal) return -1;
    ceil = floor + (rem ? quantum : 0);
    if (ceil > max_vtotal) return -1;
    /* Highest instantaneous rate may never exceed the negotiated max. */
    if (afr_media_mul64(htotal, floor, &limit) ||
        afr_media_mul64(limit, max_hz, &limit) || clock > limit)
        return -1;
    if (policy == AFR_MEDIA_STRICT_FRAME_RANGE &&
        (afr_media_mul64(htotal, ceil, &limit) ||
         afr_media_mul64(limit, min_hz, &limit) || clock < limit))
        return -1;
    gcd = afr_media_gcd64(rem, divisor);
    rem /= gcd;
    divisor /= gcd;
    if (divisor > ~0U || rem > ~0U) return -1;
    p.rate_id = AFR_MEDIA_OFF; /* arithmetic-only, not a transported ID */
    p.floor_lines = (unsigned int)floor;
    p.ceil_lines = (unsigned int)ceil;
    p.remainder = (unsigned int)rem;
    p.divisor = (unsigned int)divisor;
    *out = p;
    return 0;
}

/* Legacy and generic transports share this exact rational line planner. */
static inline int afr_media_plan_key_quantum(unsigned long long key,
        unsigned int clock_khz, unsigned int htotal, unsigned int base_vtotal,
        unsigned int max_vtotal, unsigned int min_hz, unsigned int max_hz,
        unsigned int quantum, enum afr_media_floor_policy policy,
        struct afr_media_plan *out)
{
    struct afr_media_rate rate;
    if (!afr_key_valid(key)) return -1;
    rate.numerator = afr_key_numerator(key);
    rate.denominator = afr_key_denominator(key);
    return afr_media_plan_fixed(rate, clock_khz, htotal, base_vtotal, max_vtotal,
                                min_hz, max_hz, quantum, policy, out);
}

/* Generic capability-driven execution plan. Base and target are rational
 * identities, not tags. The existing line planner performs sink and register
 * checks. Exact restoration is derived from the actual physical clock.
 * No public mode or link is enabled by this arithmetic alone.
 */
static inline int afr_media_plan_key(unsigned long long key,
        unsigned int clock_khz, unsigned int htotal, unsigned int base_vtotal,
        unsigned int max_vtotal, unsigned int min_hz, unsigned int max_hz,
        enum afr_media_floor_policy policy, struct afr_media_plan *out)
{
    struct afr_media_plan plan;
    if (!out || !afr_key_valid(key)) return -1;
    /* Fixed exact-line targets need no per-frame write. A rational target
     * that cannot be expressed by a single line total uses the existing
     * two-line quantum executor, with its limits checked independently. */
    if (!afr_media_plan_key_quantum(key, clock_khz, htotal, base_vtotal, max_vtotal,
                              min_hz, max_hz, 1, policy, &plan) && !plan.remainder) {
        *out = plan;
        return 0;
    }
    return afr_media_plan_key_quantum(key, clock_khz, htotal, base_vtotal, max_vtotal,
                                min_hz, max_hz, 2, policy, out);
}

/* Accepted V1 entry: preserve the exact old scope and per-frame guard.
 * The existing prepare_fractional_media.py kernel overlay calls this
 * wrapper. Other modes/rates do not become qualified by using the math.
 */
static inline int afr_media_plan_uhd60_quantum(unsigned int id,
        unsigned int clock_khz, unsigned int htotal, unsigned int base_vtotal,
        unsigned int min_hz, unsigned int max_hz, unsigned int quantum,
        struct afr_media_plan *out)
{
    struct afr_media_rate r = afr_media_rate_value(id);
    struct afr_media_plan p;
    if (!out || !r.numerator || clock_khz != 594000 || htotal != 4400 ||
        base_vtotal != 2250 || !min_hz || min_hz > 50 || max_hz < 60)
        return -1;
    if (afr_media_plan_fixed(r, clock_khz, htotal, base_vtotal, ~0U,
                            min_hz, max_hz, quantum,
                            AFR_MEDIA_STRICT_FRAME_RANGE, &p))
        return -1;
    p.rate_id = id;
    *out = p;
    return 0;
}
static inline int afr_media_plan_uhd60(unsigned int id,
        unsigned int clock_khz, unsigned int htotal, unsigned int base_vtotal,
        unsigned int min_hz, unsigned int max_hz, struct afr_media_plan *out)
{
    return afr_media_plan_uhd60_quantum(id,clock_khz,htotal,base_vtotal,
                                        min_hz,max_hz,1,out);
}
/* Caller owns the existing VOP frame-start/commit serialization and
 * resets phase at every accepted change or retirement. No division in
 * the IRQ path. Exactly one advance per staged frame, never per read.
 */
static inline unsigned int afr_media_next_total(const struct afr_media_plan *p,
                                                  unsigned int *phase)
{
    unsigned int next;
    if (!p || !phase || !p->divisor || p->remainder >= p->divisor ||
        *phase >= p->divisor) return 0;
    // Avoid overflow even when the reduced divisor spans all 32 bits.
    next = p->divisor - p->remainder;
    if (*phase >= next) {
        *phase -= next;
        return p->ceil_lines;
    }
    *phase += p->remainder;
    return p->floor_lines;
}
#endif
