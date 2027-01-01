/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Class 0 VTEM / Synopsys QP word packing.
 * Adapted from Derek Foreman and Nicolas Frattaroli (Collabora),
 * [PATCH v2 03/27] and [PATCH v2 07/27], 2026-11-05:
 * https://lists.openwall.net/linux-kernel/2026/11/05/2882
 * https://lists.openwall.net/linux-kernel/2026/11/05/3370
 *
 * Known CTA AVI VIC, gaming VRR, no FVA or QMS. A non-CTA timing
 * requires explicit Base_Vfront/Base_Refresh_Rate signalling, not supported here.
 * No packet enable/disable, I/O, register access or implicit lifecycle.
 * Termination packet semantics are deliberately not implemented here.
 */
#ifndef AFR_VTEM_H
#define AFR_VTEM_H
#include "afr_vrr_contract.h"

struct afr_qp_vtem {
	unsigned int words[8];
};

static inline int afr_qp_vtem_prepare_base(const struct afr_vrr_input *in,
				    unsigned int avi_vic, bool stable,
				    struct afr_qp_vtem *out)
{
	struct afr_qp_vtem packet = { { 0 } };
	int ret;

	if (!out)
		return -EINVAL;
	ret = afr_vrr_base_check(in);
	if (ret)
		return ret;
	if (!avi_vic || avi_vic > 255)
		return -EOPNOTSUPP;

	/* QP register mapping: first/last, new/VFR, length and MD0.
	 * Known CTA AVI VIC means zero Base_Vfront and Base_Refresh_Rate.
	 * Game_VRR_EN = 1; QMS_EN, FVA and Next_TFR = 0.
	 * M_CONST follows fixed/stable versus transitioning cadence (v2 05/27).
	 */
	packet.words[0] = 0xc000;
	packet.words[1] = 0x84;
	packet.words[2] = 0x01040000 | (stable ? 0x02000000 : 0);
	*out = packet;
	return 0;
}

/* Keep the V1/V2 request interface unchanged for legacy callers. */
static inline int afr_qp_vtem_prepare(const struct afr_vrr_input *in,
        unsigned int avi_vic,bool stable,struct afr_qp_vtem *out)
{
    struct afr_vrr_timing timing;
    int ret=afr_vrr_plan(in,&timing);
    return ret ? ret : afr_qp_vtem_prepare_base(in,avi_vic,stable,out);
}

/* Immediate VTotal field identified by the RK3588 upstream reference:
 * preserve every unrelated bit, including VS_END. Pure register image only.
 * Not permission to enable IMD in a live kernel.
 */
static inline int afr_vtotal_image(unsigned int previous,
				   unsigned int target,
				   bool immediate,
				   unsigned int *out)
{
	const unsigned int vtotal_mask = 0x1fff0000U;
	const unsigned int immediate_mask = 0x00008000U;

	if (!out)
		return -EINVAL;
	if (target != 2250 && target != 2700)
		return -ERANGE;
	if (!immediate && target != 2250)
		return -EINVAL;
	*out = (previous & ~(vtotal_mask | immediate_mask)) |
	       (target << 16) | (immediate ? immediate_mask : 0);
	return 0;
}
#endif
