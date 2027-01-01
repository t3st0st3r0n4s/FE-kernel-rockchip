/* SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0 */
/*
 * Shared AFR media identity and versioned rate evidence. Kernel and HWC
 * consume this same header. These tags are internal identifiers, not
 * ordinary integer VRR property values or millihertz.
 *
 * V1 stays byte-for-byte unchanged. V2 has explicit property names:
 * low 2 status/flags, next 4 rate ID, next 12 generation, high 46 us.
 * A 46-bit microsecond clock wraps after ~814 days; observation is bounded
 * by the existing request deadline and CRTC/connector lifetime.
 */
#ifndef AFR_MEDIA_WIRE_H
#define AFR_MEDIA_WIRE_H
/* Exact normalized rational identity, independent of any legacy tag.
 * Both actual physical mode and requested nominal cadence use this format.
 * Zero is invalid. The two 32-bit fields describe a reduced N/D in Hz.
 */
static inline unsigned long long afr_rate_gcd64(unsigned long long a,
                                               unsigned long long b)
{
    while (b) {
        unsigned long long t = a % b;
        a = b;
        b = t;
    }
    return a;
}
static inline unsigned long long afr_rate_key(unsigned long long n,
                                              unsigned long long d)
{
    unsigned long long gcd;
    if (!n || !d) return 0;
    gcd = afr_rate_gcd64(n, d);
    n /= gcd;
    d /= gcd;
    if (n > 0xffffffffULL || d > 0xffffffffULL) return 0;
    return (n << 32) | d;
}
static inline unsigned int afr_key_numerator(unsigned long long key)
{
    return key >> 32;
}
static inline unsigned int afr_key_denominator(unsigned long long key)
{
    return key & 0xffffffffULL;
}
static inline int afr_key_valid(unsigned long long key)
{
    return key && key == afr_rate_key(afr_key_numerator(key),
                                    afr_key_denominator(key));
}
static inline unsigned long long afr_timing_rate_key(unsigned int clock_khz,
        unsigned int htotal, unsigned int vtotal)
{
    return afr_rate_key((unsigned long long)clock_khz * 1000,
                        (unsigned long long)htotal * vtotal);
}
static inline unsigned long long afr_key_period_ns(unsigned long long key)
{
    if (!afr_key_valid(key)) return 0;
    return 1000000000ULL * afr_key_denominator(key) / afr_key_numerator(key);
}
/* A nominal rational timing may be stored in a DRM mode at the nearest kHz
 * (e.g. 60000/1001). An integer exact-rate match keeps the old strict
 * semantics. Physical restoration uses afr_timing_rate_key, never a rounded
 * nominal label.
 */
static inline int afr_timing_matches_rate_key(unsigned int clock_khz,
        unsigned int htotal, unsigned int vtotal, unsigned long long key)
{
    unsigned long long pixels = (unsigned long long)htotal * vtotal;
    unsigned long long expected, scale;
    unsigned int n = afr_key_numerator(key), d = afr_key_denominator(key);
    if (!clock_khz || !pixels || !afr_key_valid(key) || pixels > ~0ULL / n)
        return 0;
    expected = pixels * n;
    if (d == 1) return (unsigned long long)clock_khz * 1000 == expected;
    scale = (unsigned long long)d * 1000;
    return expected <= ~0ULL - scale / 2 &&
        (expected + scale / 2) / scale == clock_khz;
}

/* V3 replaces the finite rate ID with the exact rational request. Evidence
 * intentionally carries no rate ID: read committed rate and evidence from the
 * same CRTC, bracket the evidence read with identical generation/key snapshots.
 * The timestamp remains microseconds, with a 12-bit commit generation.
 */
#define AFR_V3_RATE_PROPERTY "MEDIA_VRR_RATE_KEY_V3"
#define AFR_V3_WITNESS_PROPERTY "MEDIA_VRR_CADENCE_WITNESS_V3"
#define AFR_V3_BOUNDARY_PROPERTY "MEDIA_VRR_DRM_BOUNDARY_V3"
#define AFR_V3_ESTIMATE_PROPERTY "MEDIA_VRR_APPLIED_ESTIMATE_V3"
#define AFR_V3_GEN_MASK 0xfffU
#define AFR_V3_TIME_MASK 0x3ffffffffffffULL
static inline unsigned long long afr_v3_pack(unsigned int flags,
        unsigned int generation, unsigned long long ns)
{
    return ((ns / 1000ULL & AFR_V3_TIME_MASK) << 14) |
           ((unsigned long long)(generation & AFR_V3_GEN_MASK) << 2) |
           (flags & 3U);
}
static inline unsigned int afr_v3_generation(unsigned long long raw)
{
    return (raw >> 2) & AFR_V3_GEN_MASK;
}
static inline unsigned long long afr_v3_time_us(unsigned long long raw)
{
    return raw >> 14;
}
static inline unsigned long long afr_rate_budget_ns(unsigned long long key)
{
    unsigned long long period = afr_key_period_ns(key);
    /* Allow eight measured intervals plus arrival/phase setup. Do not make
     * an arbitrary lower refresh rate impossible with a fixed 250ms limit. */
    if (!period || period > ~0ULL / 12) return 0;
    return period * 12 > 250000000ULL ? period * 12 : 250000000ULL;
}

#define AFR_V2_WITNESS_PROPERTY "MEDIA_VRR_CADENCE_WITNESS_V2"
#define AFR_V2_BOUNDARY_PROPERTY "MEDIA_VRR_DRM_BOUNDARY_V2"
#define AFR_V2_ESTIMATE_PROPERTY "MEDIA_VRR_APPLIED_ESTIMATE_V2"
#define AFR_V2_REQUEST_PROPERTY "MEDIA_VRR_RATE_ID_V2"
/* Live, read-only target mask, bits indexed by stable rate code. */
#define AFR_RATE_CAPS_PROPERTY "MEDIA_VRR_RATE_CAPS_V1"
/* Prospective sink candidates for the qualified base; not live ownership. */
#define AFR_SINK_CAPS_PROPERTY "MEDIA_VRR_SINK_RATE_CAPS_V1"
/* Exact connector timing records (u32, native endian), not DRM mode IDs.
 * Prospective per-base admission only; live CRTC capability is mandatory. */
#define AFR_MODE_CAPS_PROPERTY "MEDIA_VRR_SINK_MODE_CAPS_V2"
struct afr_mode_cap {
    unsigned int clock_khz, width, hsync_start, hsync_end, htotal, hskew;
    unsigned int height, vsync_start, vsync_end, vtotal, vscan, flags;
    unsigned int mask;
};
/* Prospective V3 records describe the exact carrier and real directional
 * limits, not a finite target mask. Live atomic TEST_ONLY is authoritative. */
#define AFR_V3_MODE_CAPS_PROPERTY "MEDIA_VRR_SINK_MODE_CAPS_V3"
struct afr_mode_cap_v3 {
    struct afr_mode_cap timing;
    unsigned int min_hz, max_hz, max_vtotal;
};
#define AFR_RATE_CAPS_KNOWN_MASK 0x3eU
#define AFR_V2_GEN_MASK 0xfffU
#define AFR_V2_TIME_MASK 0x3fffffffffffULL
#define AFR_TAG_5994 5994U
#define AFR_TAG_48 48000U
#define AFR_TAG_47952 47952U
#define AFR_TAG_23976 23976U
#define AFR_TAG_2997 2997U

/* Stable code assignment, independent of an Android config ID. The
 * extended executor initially accepts only the two new cinema targets;
 * representability of the remaining media families is NOT capability. */
static inline unsigned int afr_rate_tag(unsigned int id)
{
    switch (id) {
    case 1: return 50;
    case 2: return 60;
    case 3: return AFR_TAG_5994;
    case 4: return AFR_TAG_48;
    case 5: return AFR_TAG_47952;
    case 6: return 24;
    case 7: return AFR_TAG_23976;
    case 8: return 25;
    case 9: return 30;
    case 10: return AFR_TAG_2997;
    default: return 0;
    }
}
static inline unsigned int afr_rate_code(unsigned int tag)
{
    switch (tag) {
    case 50: return 1;
    case 60: return 2;
    case AFR_TAG_5994: return 3;
    case AFR_TAG_48: return 4;
    case AFR_TAG_47952: return 5;
    case 24: return 6;
    case AFR_TAG_23976: return 7;
    case 25: return 8;
    case 30: return 9;
    case AFR_TAG_2997: return 10;
    default: return 0;
    }
}
static inline unsigned int afr_rate_cap_bit(unsigned int tag)
{
    unsigned int code = afr_rate_code(tag);
    return code && code < 32 ? 1U << code : 0;
}
static inline unsigned int afr_rate_numerator(unsigned int tag)
{
    switch (tag) {
    case AFR_TAG_5994: return 60000;
    case AFR_TAG_48: return 48;
    case AFR_TAG_47952: return 48000;
    case AFR_TAG_23976: return 24000;
    case AFR_TAG_2997: return 30000;
    default: return afr_rate_code(tag) ? tag : 0;
    }
}
static inline unsigned int afr_rate_denominator(unsigned int tag)
{
    if (!afr_rate_code(tag)) return 0;
    return tag==AFR_TAG_5994 || tag==AFR_TAG_47952 ||
           tag==AFR_TAG_23976 || tag==AFR_TAG_2997 ? 1001 : 1;
}
static inline int afr_extended_rate(unsigned int tag)
{
    return tag==AFR_TAG_48 || tag==AFR_TAG_47952;
}
static inline int afr_staged_rate(unsigned int tag)
{
    return tag==AFR_TAG_5994 || afr_extended_rate(tag);
}
static inline unsigned int afr_v2_flags(unsigned long long raw) { return raw & 3U; }
static inline unsigned int afr_v2_code(unsigned long long raw) { return (raw >> 2) & 15U; }
static inline unsigned int afr_v2_tag(unsigned long long raw) { return afr_rate_tag(afr_v2_code(raw)); }
static inline unsigned int afr_v2_generation(unsigned long long raw) { return (raw >> 6) & AFR_V2_GEN_MASK; }
static inline unsigned long long afr_v2_time_us(unsigned long long raw) { return raw >> 18; }

static inline unsigned long long afr_v2_pack(unsigned int flags,
        unsigned int code,unsigned int generation,unsigned long long ns)
{
    return ((ns/1000ULL & AFR_V2_TIME_MASK) << 18) |
           ((unsigned long long)(generation & AFR_V2_GEN_MASK) << 6) |
           ((code & 15U) << 2) | (flags & 3U);
}
static inline unsigned long long afr_v2_witness_pack(unsigned int status,
        unsigned int tag,unsigned int gen,unsigned long long ns)
{
    unsigned int code=afr_rate_code(tag);
    if (status>3 || (status && !code)) status=3;
    if (!status) code=0;
    return afr_v2_pack(status,code,gen,status==2 ? ns : 0);
}
static inline unsigned long long afr_v2_boundary_pack(unsigned int valid,
        unsigned int ambiguous,unsigned int tag,unsigned int gen,unsigned long long ns)
{
    unsigned int code=afr_rate_code(tag);
    valid=!!valid && !!code;
    return afr_v2_pack(valid | (!!ambiguous << 1),code,gen,valid?ns:0);
}
#endif
