/* Host test for the limit to the repeated group frames (include/lvwr_mcgate.h). */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lvwr_mcgate.h"

/* the frame in a block of exactly len bytes: AddressSanitizer catches a read past it */
static int class_of(unsigned int etype, const unsigned char *p, int len)
{
	unsigned char *b = malloc(len ? len : 1);
	int r;

	memcpy(b, p, len);
	r = lvwr_mc_class(etype, len ? b : b + 1, len);
	free(b);
	return r;
}

static unsigned char f[128];

/* IPv4 with a header of hl bytes; returns the length up to the destination port */
static int ip4(int hl, int proto, int port)
{
	memset(f, 0, sizeof(f));
	f[0] = 0x40 | (hl / 4);
	f[9] = proto;
	f[hl + 2] = port >> 8;
	f[hl + 3] = port & 0xff;
	return hl + 4;
}

/* IPv6, with a hop-by-hop header of 8 * (hbh) bytes if hbh */
static int ip6(int hbh, int proto, int type_or_port)
{
	int h = 40 + 8 * hbh;

	memset(f, 0, sizeof(f));
	f[0] = 0x60;
	f[6] = hbh ? 0 : proto;
	if (hbh) {
		f[40] = proto;
		f[41] = hbh - 1;
	}
	if (proto == 58) {
		f[h] = type_or_port;
		return h + 1;
	}
	f[h + 2] = type_or_port >> 8;
	f[h + 3] = type_or_port & 0xff;
	return h + 4;
}

#define REST	LVWR_MC_REST
#define FIND	LVWR_MC_FIND
#define VITAL	LVWR_MC_VITAL

/* of class want at the full length, the rest at any shorter one */
static void needs(unsigned int etype, int n, int want)
{
	int i;

	assert(class_of(etype, f, n) == want);
	for (i = 0; i < n; i++)
		assert(class_of(etype, f, i) == REST);
}

int main(void)
{
	static const int v4[] = { 67, 68, 5353, 1900 }, v6[] = { 546, 547, 5353, 1900 };
	static const int want_port[] = { VITAL, VITAL, FIND, FIND };
	int i, n, t;

	/* thresholds: 600 clusters, 420, 510 and 570 */
	for (i = REST; i <= VITAL; i++)
		assert(!lvwr_mc_refused(0, 0, i) && !lvwr_mc_refused(600, 0, i) && lvwr_mc_refused(600, 600, i));
	assert(!lvwr_mc_refused(419, 600, REST) && lvwr_mc_refused(420, 600, REST));
	assert(!lvwr_mc_refused(420, 600, FIND) && !lvwr_mc_refused(509, 600, FIND) && lvwr_mc_refused(510, 600, FIND));
	assert(!lvwr_mc_refused(510, 600, VITAL) && !lvwr_mc_refused(569, 600, VITAL) && lvwr_mc_refused(570, 600, VITAL));

	/* ARP and EAPOL by ethertype, whatever follows */
	assert(class_of(0x0806, f, 0) == VITAL && class_of(0x888e, f, 0) == VITAL);
	assert(class_of(0x8100, f, 46) == REST && class_of(0x0100, f, 46) == REST);

	/* IPv4: IGMP, DHCP, mDNS, SSDP; options up to the longest header */
	ip4(20, 2, 0);
	needs(0x0800, 20, FIND);
	ip4(24, 2, 0);
	needs(0x0800, 24, FIND);
	for (i = 0; i < 4; i++) {
		n = ip4(20, 17, v4[i]);
		needs(0x0800, n, want_port[i]);
		n = ip4(60, 17, v4[i]);
		assert(n == LVWR_MC_PEEK);
		needs(0x0800, n, want_port[i]);
	}
	n = ip4(20, 17, 9999);		/* other UDP */
	assert(class_of(0x0800, f, n) == REST);
	n = ip4(20, 6, 5353);		/* TCP */
	assert(class_of(0x0800, f, n) == REST);
	n = ip4(20, 17, 546);		/* an IPv6 port */
	assert(class_of(0x0800, f, n) == REST);
	n = ip4(20, 17, 67);
	f[0] = 0x44;			/* header of 16 bytes */
	assert(class_of(0x0800, f, 46) == REST);
	f[0] = 0x4f;			/* 60 bytes, longer than the frame */
	assert(class_of(0x0800, f, 46) == REST);
	f[0] = 0x65;			/* wrong version */
	assert(class_of(0x0800, f, 46) == REST);
	n = ip4(20, 17, 67);
	f[6] = 0x20;			/* first fragment */
	assert(class_of(0x0800, f, n) == VITAL);
	f[7] = 1;			/* a later one */
	assert(class_of(0x0800, f, n) == REST);
	f[6] = 0x01, f[7] = 0;
	assert(class_of(0x0800, f, n) == REST);

	/* IPv6: ICMPv6 133-137 vital, 130-132 and 143 discovery, also after hop-by-hop */
	for (t = 0; t < 256; t++) {
		int want = t >= 133 && t <= 137 ? VITAL : (t >= 130 && t <= 132) || t == 143 ? FIND : REST;

		n = ip6(0, 58, t);
		assert(class_of(0x86dd, f, n) == want);
		n = ip6(1, 58, t);
		assert(class_of(0x86dd, f, n) == want);
	}
	n = ip6(0, 58, 135);
	needs(0x86dd, n, VITAL);
	n = ip6(1, 58, 143);
	needs(0x86dd, n, FIND);
	for (i = 0; i < 4; i++) {
		n = ip6(0, 17, v6[i]);
		needs(0x86dd, n, want_port[i]);
		n = ip6(1, 17, v6[i]);
		needs(0x86dd, n, want_port[i]);
	}
	n = ip6(0, 17, 67);		/* an IPv4 port */
	assert(class_of(0x86dd, f, n) == REST);
	n = ip6(0, 17, 9999);
	assert(class_of(0x86dd, f, n) == REST);
	n = ip6(0, 6, 5353);		/* TCP */
	assert(class_of(0x86dd, f, n) == REST);
	ip6(1, 58, 135);
	f[41] = 255;			/* options longer than the frame */
	assert(class_of(0x86dd, f, LVWR_MC_PEEK) == REST);
	n = ip6(0, 58, 135);
	f[0] = 0x40;			/* wrong version */
	assert(class_of(0x86dd, f, n) == REST);

	puts("PASS: group frame limit: cluster thresholds and classes of protocols");
	return 0;
}
