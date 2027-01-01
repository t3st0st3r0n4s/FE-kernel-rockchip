/* SPDX-License-Identifier: GPL-2.0 */
#ifndef AFR_LINK_FORMAT_H
#define AFR_LINK_FORMAT_H

/* HDMI TMDS character-rate budget. Format/depth capability is supplied
 * by the existing HDMI selector and EDID, not a AFR pixel-format list.
 * Compare products before division so a fractional clock cannot pass
 * a rounded-down limit. 422 uses one character per pixel up to 12 bpc;
 * 420 halves the pixel clock before the deep-color multiplier.
 */
static inline int afr_tmds_clock_fits(unsigned int pixel_khz,
		unsigned int bpc, int yuv422, int yuv420, unsigned int limit_khz)
{
	unsigned int numerator = bpc, denominator = 8;

	if (!pixel_khz || !limit_khz ||
	    (bpc != 8 && bpc != 10 && bpc != 12 && bpc != 16) ||
	    (yuv422 && yuv420) || (yuv422 && bpc > 12))
		return 0;
	if (yuv422)
		numerator = 8;
	if (yuv420)
		denominator *= 2;
	return (unsigned long long)pixel_khz * numerator <=
	       (unsigned long long)limit_khz * denominator;
}

/* Uncompressed FRL budget for the physical (maximum cadence) carrier.
 * Use the standard lane/rate encodings and 16b/18b coding. Charging
 * total pixel clock, including blanking, is conservative; do not assume
 * DSC or active-pixel-only throughput. Cadence itself is unrestricted
 * by this helper and keeps the carrier clock and format unchanged.
 */
static inline int afr_frl_payload_fits(unsigned int pixel_khz,
		unsigned int bpc, int yuv422, int yuv420,
		unsigned int lanes, unsigned int rate_gbps)
{
	unsigned int samples_x2 = yuv420 ? 3 : yuv422 ? 4 : 6;

	if (!pixel_khz ||
	    (bpc != 8 && bpc != 10 && bpc != 12 && bpc != 16) ||
	    (yuv422 && yuv420) || (yuv422 && bpc > 12) ||
	    !((lanes == 3 && (rate_gbps == 3 || rate_gbps == 6)) ||
	      (lanes == 4 && (rate_gbps == 6 || rate_gbps == 8 ||
			       rate_gbps == 10 || rate_gbps == 12))))
		return 0;
	return (unsigned long long)pixel_khz * bpc * samples_x2 * 18 <=
	       (unsigned long long)lanes * rate_gbps * 1000000 * 16 * 2;
}

/* The encoder validated the established format on arm. No color-space
 * or bit-depth renegotiation belongs to a cadence-only transaction.
 */
static inline int afr_same_wire_format(unsigned int established,
				       unsigned int proposed)
{
	return established && established == proposed;
}

#endif /* AFR_LINK_FORMAT_H */
