/* Admission of what reaches the 802.1X daemon. Pure functions, also compiled by
 * tools/dot1x_test.c. */
#ifndef LVWR_DOT1X_H
#define LVWR_DOT1X_H

#include <string.h>

#define LVWR_1X_ETH_HLEN	14
#define LVWR_1X_BODY_MAX	1600	/* longest EAPOL frame accepted, header excluded */
#define LVWR_1X_EAP_MAX		1500	/* longest EAP packet sent to a client */
#define LVWR_1X_QUEUE_MAX	32	/* frames waiting for the daemon */

/* frame received on ifname/unit: only raN networks with their bit in mask */
static inline int lvwr_1x_frame_wanted(unsigned int mask, const char *ifname, int unit)
{
	return ifname != NULL && ifname[0] == 'r' && ifname[1] == 'a' && !ifname[2] &&
		unit >= 0 && unit < 8 && ((mask >> unit) & 1);
}

static inline int lvwr_1x_queue_over(int queued)
{
	return queued > LVWR_1X_QUEUE_MAX;
}

/* message of the Wi-Fi driver to the daemon, in place of an EAPOL packet */
static inline int lvwr_1x_is_command(const unsigned char *p, unsigned int len)
{
	static const unsigned char ie[5] = {221, 7, 0x00, 0x0c, 0x43};

	return len == 9 && memcmp(p, ie, sizeof(ie)) == 0;
}

/*
	Offset of the 802.1X header in the payload of the frame (0, or 8 after a
	SNAP header), -1 unless the header and the body it declares are all there.
*/
static inline int lvwr_1x_eapol_offset(const unsigned char *p, unsigned int len)
{
	static const unsigned char snap[6] = {0xaa, 0xaa, 0x03, 0x00, 0x00, 0x00};
	unsigned int off = 0, body;

	if (len >= 8 && memcmp(p, snap, sizeof(snap)) == 0)
		off = 8;
	if (len - off < 4)
		return -1;
	/* version 1 or 2; type packet, start or logoff */
	if (p[off] < 1 || p[off] > 2 || p[off + 1] > 2)
		return -1;
	body = (p[off + 2] << 8) | p[off + 3];
	if (body > len - off - 4)
		return -1;
	return off;
}

#endif /* LVWR_DOT1X_H */
