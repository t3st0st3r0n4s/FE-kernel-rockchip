/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef DW_HDMI_QP_HDR10PLUS_H
#define DW_HDMI_QP_HDR10PLUS_H

#define HDR10PLUS_VSIF_SIZE 31
#define HDR10PLUS_VSIF_WORDS 8

/*
 * Complete HDMI wire InfoFrame, not a Dolby register blob. Validate before
 * touching packet RAM. Empty/clear is a distinct atomic property value.
 */
static inline int hdr10plus_vsif_pack_qp(const unsigned char *packet,
				       unsigned long len, unsigned int *words)
{
	unsigned int i, sum = 0;

	if (!packet || !words || len != HDR10PLUS_VSIF_SIZE ||
	    packet[0] != 0x81 || packet[1] != 1 || packet[2] != 27 ||
	    packet[4] != 0x8b || packet[5] != 0x84 || packet[6] != 0x90 ||
	    (packet[7] >> 6) > 1 || (packet[7] & 1) ||
	    (packet[18] >> 4) > 9 || (packet[30] & 0x3f) ||
	    ((packet[7] >> 6) == 1 && packet[11] > 100))
		return 0;

	for (i = 0; i < len; ++i)
		sum += packet[i];
	if (sum & 0xff)
		return 0;

	words[0] = packet[0] | (packet[1] << 8) | (packet[2] << 16);
	for (i = 1; i < HDR10PLUS_VSIF_WORDS; ++i) {
		unsigned int off = 3 + (i - 1) * 4;

		words[i] = (unsigned int)packet[off] |
			   ((unsigned int)packet[off + 1] << 8) |
			   ((unsigned int)packet[off + 2] << 16) |
			   ((unsigned int)packet[off + 3] << 24);
	}
	return 1;
}

// Encoded capability: 0 = absent/invalid, otherwise application version + 1.
static inline unsigned int hdr10plus_edid_cap(const unsigned char *edid,
					     unsigned long size)
{
	unsigned int block, version = 0;

	if (!edid || size < 128 || edid[0] || edid[7] ||
	    size / 128 <= edid[126])
		return 0;
	for (block = 1; block < 7; ++block)
		if (edid[block] != 0xff)
			return 0;
	for (block = 0; block <= edid[126]; ++block) {
		const unsigned char *p = edid + block * 128;
		unsigned int i, sum = 0, end;

		for (i = 0; i < 128; ++i)
			sum += p[i];
		if (sum & 0xff)
			return 0;
		if (!block || p[0] != 2 || !p[2])
			continue;
		end = p[2];
		if (end < 4 || end > 127)
			return 0;
		for (i = 4; i < end;) {
			unsigned int type = p[i] >> 5;
			unsigned int len = p[i++] & 31;

			if (i + len > end)
				return 0;
			if (type == 7 && len >= 5 && p[i] == 1 &&
			    p[i+1] == 0x8b && p[i+2] == 0x84 &&
			    p[i+3] == 0x90) {
				unsigned int found = (p[i+4] & 3) + 1;

				if (version && version != found)
					return 0;
				version = found;
			}
			i += len;
		}
	}
	return version;
}

#endif
