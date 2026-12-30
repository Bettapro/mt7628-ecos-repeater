/*
 * LV-WR01M: limit to the copies of broadcast and multicast frames (bridge.c: bdg_forward).
 *
 * The bridge repeats a group frame once per port, and every copy towards a Wi-Fi network takes a
 * cluster: a burst can empty the cluster pool. With many clusters in use the frame is not
 * repeated (the device itself still receives it). Three classes, each with its own limit:
 * - vital, what a client needs to get and keep an address and reach its router: ARP, EAPOL,
 *   DHCP, DHCPv6, router and neighbour discovery, redirect;
 * - discovery: IGMP, MLD, mDNS, SSDP;
 * - the rest. A frame with an 802.1Q tag counts as the rest, whatever it carries.
 *
 * Plain types only, so tools/lvwr_mcgate_test.c can run it on the host.
 */
#ifndef __LVWR_MCGATE_H__
#define __LVWR_MCGATE_H__

#define LVWR_MC_REST_PCT	70	/* clusters in use: from here the rest is not repeated */
#define LVWR_MC_FIND_PCT	85	/* nor discovery */
#define LVWR_MC_VITAL_PCT	95	/* nothing is */
#define LVWR_MC_PEEK		64	/* bytes after the Ethernet header lvwr_mc_class looks at */

#define LVWR_MC_REST		0
#define LVWR_MC_FIND		1
#define LVWR_MC_VITAL		2

static inline int
lvwr_mc_udp_class(unsigned int port)
{
	return port == 5353 || port == 1900 ? LVWR_MC_FIND : LVWR_MC_REST;	/* mDNS, SSDP */
}

/* etype in host order; p: the len bytes after the Ethernet header, read one at a time (they are
 * not aligned). A frame too short to tell is the rest. */
static inline int
lvwr_mc_class(unsigned int etype, const unsigned char *p, int len)
{
	unsigned int port, proto, type;
	int hl;

	if (etype == 0x0806 || etype == 0x888e)		/* ARP, EAPOL */
		return LVWR_MC_VITAL;

	if (etype == 0x0800) {
		if (len < 20 || (p[0] >> 4) != 4)
			return 0;
		hl = (p[0] & 0x0f) * 4;
		/* a later fragment has no transport header */
		if (hl < 20 || hl > len || (((p[6] & 0x1f) << 8) | p[7]) != 0)
			return 0;
		if (p[9] == 2)				/* IGMP */
			return LVWR_MC_FIND;
		if (p[9] != 17 || len < hl + 4)
			return 0;
		port = (p[hl + 2] << 8) | p[hl + 3];
		return port == 67 || port == 68 ? LVWR_MC_VITAL : lvwr_mc_udp_class(port);
	}

	if (etype == 0x86dd) {
		if (len < 40 || (p[0] >> 4) != 6)
			return 0;
		proto = p[6];
		hl = 40;
		if (proto == 0) {			/* hop-by-hop options (MLD) */
			if (len < hl + 2)
				return 0;
			proto = p[hl];
			hl += (p[hl + 1] + 1) * 8;
		}
		if (proto == 58) {			/* ICMPv6 */
			if (len < hl + 1)
				return 0;
			type = p[hl];
			if (type >= 133 && type <= 137)	/* router and neighbour discovery, redirect */
				return LVWR_MC_VITAL;
			/* MLD, MLDv2 */
			return (type >= 130 && type <= 132) || type == 143 ? LVWR_MC_FIND : LVWR_MC_REST;
		}
		if (proto != 17 || len < hl + 4)
			return 0;
		port = (p[hl + 2] << 8) | p[hl + 3];
		return port == 546 || port == 547 ? LVWR_MC_VITAL : lvwr_mc_udp_class(port);
	}
	return 0;
}

/* 1: do not repeat a frame of this class. used and total are clusters; total 0 means unknown */
static inline int
lvwr_mc_refused(unsigned int used, unsigned int total, int class)
{
	unsigned int pct = class == LVWR_MC_VITAL ? LVWR_MC_VITAL_PCT :
	    class == LVWR_MC_FIND ? LVWR_MC_FIND_PCT : LVWR_MC_REST_PCT;

	return total != 0 && used * 100 >= total * pct;
}

#endif /* __LVWR_MCGATE_H__ */
