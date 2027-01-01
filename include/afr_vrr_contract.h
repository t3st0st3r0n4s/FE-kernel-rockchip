/* SPDX-License-Identifier: GPL-2.0-only */
/* AFR fixed media cadence contract. All inputs come from validated
 * proposed atomic state and sink EDID. No I/O, register writes, global
 * state, or implicit mode selection. The current transport restores an
 * exact 60 Hz physical base, independently of its resolution.
 */
#ifndef AFR_VRR_CONTRACT_H
#define AFR_VRR_CONTRACT_H
#ifdef __KERNEL__
#include <linux/types.h>
#include <linux/errno.h>
#else
#include <stdbool.h>
#include <errno.h>
#endif
#include "afr_media_wire.h"

struct afr_vrr_input {
	bool opt_in, connected, hdmi_qp, edid_valid, sink_vrr;
	bool qms_active, same_link, same_format, same_mode;
	bool progressive, single_output, dsc, hdr, hdcp;
	unsigned int sink_min_hz, sink_max_hz;
	unsigned int width, height, clock_khz, htotal, vtotal, vfp;
	unsigned int requested_hz;
};

struct afr_vrr_timing {
	unsigned int hz, vtotal, vfp;
};

/* Base identity from validated physical geometry, with no rate whitelist. */
static inline unsigned long long afr_physical_base_key(unsigned int width,
		unsigned int height, unsigned int clock_khz, unsigned int htotal,
		unsigned int vtotal, unsigned int vfp)
{
	if (!width || !height || width >= htotal || height >= vtotal ||
	    !vfp || vfp >= vtotal - height)
		return 0;
	return afr_timing_rate_key(clock_khz, htotal, vtotal);
}

/* V1/V2 compatibility only; their legacy ownership/evidence encodes 60 Hz. */
static inline bool afr_base60_timing(unsigned int width, unsigned int height,
		unsigned int clock_khz, unsigned int htotal, unsigned int vtotal,
		unsigned int vfp)
{
	return afr_physical_base_key(width, height, clock_khz, htotal, vtotal, vfp)
		== afr_rate_key(60, 1);
}

/* Common base validation for both transports: no frequency enumeration. */
static inline int afr_vrr_base_check(const struct afr_vrr_input *in)
{
    unsigned long long key;
    unsigned int n,d;
    if (!in) return -EINVAL;
    if (!in->opt_in || !in->connected || !in->hdmi_qp ||
        !in->edid_valid || !in->sink_vrr || in->qms_active ||
        !in->same_link || !in->same_format || !in->same_mode ||
        !in->progressive || !in->single_output || in->dsc || in->hdr || in->hdcp)
        return -EOPNOTSUPP;
    key=afr_physical_base_key(in->width,in->height,in->clock_khz,in->htotal,in->vtotal,in->vfp);
    if (!key) return -EOPNOTSUPP;
    n=afr_key_numerator(key);
    d=afr_key_denominator(key);
    if (!in->sink_min_hz || in->sink_min_hz>in->sink_max_hz ||
        n<(unsigned long long)in->sink_min_hz*d || n>(unsigned long long)in->sink_max_hz*d)
        return -ERANGE;
    return 0;
}

/* Return negative errno on rejected request. Output unchanged on error. */
static inline int afr_vrr_plan(const struct afr_vrr_input *in,
			       struct afr_vrr_timing *out)
{
	struct afr_vrr_timing next;

	if (!in || !out)
		return -EINVAL;
	if (!in->opt_in || !in->connected || !in->hdmi_qp ||
	    !in->edid_valid || !in->sink_vrr || in->qms_active ||
	    !in->same_link || !in->same_format || !in->same_mode ||
	    !in->progressive || !in->single_output ||
	    in->dsc || in->hdr || in->hdcp)
		return -EOPNOTSUPP;
	if (!afr_base60_timing(in->width, in->height, in->clock_khz,
			       in->htotal, in->vtotal, in->vfp))
		return -EOPNOTSUPP;
	/* Base restoration and the individual target must both be
	 * within the real sink range, not the initial test TV envelope.
	 */
	if (!in->sink_min_hz || in->sink_min_hz > in->sink_max_hz ||
	    in->sink_min_hz > 60 || in->sink_max_hz < 60 ||
	    in->requested_hz < in->sink_min_hz ||
	    in->requested_hz > in->sink_max_hz)
		return -ERANGE;
	/* Existing integer transport only; other tags use the rational plan. */
	if (in->requested_hz != 50 && in->requested_hz != 60)
		return -ERANGE;

	{
		unsigned long long clock = (unsigned long long)in->clock_khz * 1000;
		unsigned long long div = (unsigned long long)in->htotal * in->requested_hz;
		unsigned long long total = clock / div;

		/* Integer executor has no per-frame stage; don't round a target. */
		if (clock % div || total < in->vtotal || total > ~0U ||
		    total - in->vtotal > ~0U - in->vfp)
			return -ERANGE;
		next.hz = in->requested_hz;
		next.vtotal = total;
		next.vfp = in->vfp + (next.vtotal - in->vtotal);
	}
	*out = next;
	return 0;
}

/* Commit sequencing model. A successful ioctl is NOT cadence evidence.
 * Keep signalling enabled until physical base timing has been witnessed.
 * FAILED means recovery required; no subsequent ordinary request allowed.
 */
enum afr_phase {
	AFR_OFF, AFR_WAIT_SIGNAL, AFR_BASE, AFR_WAIT_TARGET, AFR_TARGET,
	AFR_WAIT_RESTORE, AFR_WAIT_STOP, AFR_FAILED
};
enum afr_event {
	AFR_ENABLE, AFR_SIGNAL_CONFIRMED, AFR_REQUEST_50,
	AFR_TARGET_CONFIRMED, AFR_RESTORE_60, AFR_BASE_CONFIRMED,
	AFR_SIGNAL_STOPPED, AFR_FAILURE
};
static inline int afr_vrr_advance(enum afr_phase phase, enum afr_event event,
				  enum afr_phase *next)
{
	if (!next || phase < AFR_OFF || phase > AFR_FAILED ||
	    event < AFR_ENABLE || event > AFR_FAILURE)
		return -EINVAL;
	if (event == AFR_FAILURE) {
		*next = AFR_FAILED;
		return 0;
	}
	switch (phase) {
	case AFR_OFF:
		if (event == AFR_ENABLE) { *next = AFR_WAIT_SIGNAL; return 0; }
		break;
	case AFR_WAIT_SIGNAL:
		if (event == AFR_SIGNAL_CONFIRMED) { *next = AFR_BASE; return 0; }
		break;
	case AFR_BASE:
		if (event == AFR_REQUEST_50) { *next = AFR_WAIT_TARGET; return 0; }
		if (event == AFR_RESTORE_60) { *next = AFR_WAIT_RESTORE; return 0; }
		break;
	case AFR_WAIT_TARGET:
		if (event == AFR_TARGET_CONFIRMED) { *next = AFR_TARGET; return 0; }
		break;
	case AFR_TARGET:
		if (event == AFR_RESTORE_60) { *next = AFR_WAIT_RESTORE; return 0; }
		break;
	case AFR_WAIT_RESTORE:
		if (event == AFR_BASE_CONFIRMED) { *next = AFR_WAIT_STOP; return 0; }
		break;
	case AFR_WAIT_STOP:
		if (event == AFR_SIGNAL_STOPPED) { *next = AFR_OFF; return 0; }
		break;
	case AFR_FAILED:
		break;
	}
	return -EINVAL;
}
#endif
