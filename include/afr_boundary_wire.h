/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef AFR_BOUNDARY_WIRE_H
#define AFR_BOUNDARY_WIRE_H
/* Separate from V1 cadence witness. Timestamp is the beginning of a
 * verified run of DRM-visible intervals, not an exact hardware latch.
 * bit0 valid, bit1 ambiguous, bits3:2 rate, bits15:4 generation,
 * bits63:16 CLOCK_MONOTONIC us mod 2^48. Invalid always has zero time.
 */
#define AFR_BOUNDARY_PROPERTY "MEDIA_VRR_DRM_BOUNDARY_V1"
static inline unsigned long long afr_boundary_pack(unsigned int valid,
    unsigned int ambiguous, unsigned int hz, unsigned int gen,
    unsigned long long ns)
{
    unsigned int rate = hz == 50 ? 1U : hz == 60 ? 2U : hz == 5994 ? 3U : 0U;
    valid = !!valid && !!rate;
    return ((valid ? (ns/1000ULL & 0xffffffffffffULL) : 0ULL) << 16) |
           ((unsigned long long)(gen & 0xfffU) << 4) |
           (rate << 2) | (!!ambiguous << 1) | valid;
}
#endif
