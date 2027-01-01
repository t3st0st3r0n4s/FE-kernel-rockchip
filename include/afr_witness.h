/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef AFR_WITNESS_H
#define AFR_WITNESS_H
/*
 * Private CRTC property, not a standard DRM capability.
 * Getter returns one coherent 64-bit snapshot; setter always rejects.
 * bits 1:0 status, 3:2 rate code, 15:4 generation (mod 4096),
 * 63:16 CLOCK_MONOTONIC confirmation timestamp in us (mod 2^48).
 * Timestamp is zero unless CONFIRMED. It is the confirmation frame,
 * not the first frame of the transition and not sink acknowledgement.
 * Use only on the same CRTC/connection lifetime; a generation is not
 * a globally unique session identifier.
 */
#define AFR_WITNESS_PROPERTY "MEDIA_VRR_CADENCE_WITNESS_V1"
#define AFR_WITNESS_OFF 0U
#define AFR_WITNESS_PENDING 1U
#define AFR_WITNESS_CONFIRMED 2U
#define AFR_WITNESS_FAILED 3U
#define AFR_WITNESS_GEN_MASK 0xfffU
#define AFR_WITNESS_TIME_MASK 0xffffffffffffULL

static inline unsigned long long afr_witness_pack(unsigned int status,
	unsigned int hz, unsigned int generation, unsigned long long confirm_ns)
{
	unsigned int rate = hz == 50 ? 1U : hz == 60 ? 2U : hz == 5994U ? 3U : 0U;
	if (status > AFR_WITNESS_FAILED || (status == AFR_WITNESS_CONFIRMED && !rate))
		status = AFR_WITNESS_FAILED;
	if (status == AFR_WITNESS_OFF)
		rate = 0;
	if (status != AFR_WITNESS_CONFIRMED)
		confirm_ns = 0;
	return ((confirm_ns / 1000ULL & AFR_WITNESS_TIME_MASK) << 16) |
		((unsigned long long)(generation & AFR_WITNESS_GEN_MASK) << 4) |
		(rate << 2) | status;
}
static inline unsigned int afr_witness_status(unsigned long long v)
{
	return v & 3U;
}
static inline unsigned int afr_witness_hz(unsigned long long v)
{
	unsigned int rate = (v >> 2) & 3U;
	return rate == 1 ? 50 : rate == 2 ? 60 : rate == 3 ? 5994U : 0;
}
static inline unsigned int afr_witness_generation(unsigned long long v)
{
	return (v >> 4) & AFR_WITNESS_GEN_MASK;
}
static inline unsigned long long afr_witness_confirm_us(unsigned long long v)
{
	return v >> 16;
}

#endif
