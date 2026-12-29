#ifndef LVWR_DHCP_LEASE_H
#define LVWR_DHCP_LEASE_H

/* While the uplink DNS is unknown a lease carries none: it is kept short so that the client soon
 * renews and gets it. Only for a while after boot or after the loss of the DNS: an uplink that
 * has none must not cause renewals for ever. Times in seconds. */
#define LVWR_DHCP_SHORT_SECS	120
#define LVWR_DHCP_SHORT_WINDOW	600

/* all zero: no DNS yet, missing since boot */
struct lvwr_dns_gap {
	unsigned long since;
	int known, over;
};

/* lease time to offer instead of the full one, 0 for the full one */
static __inline__ unsigned long lvwr_dhcp_short_lease(struct lvwr_dns_gap *g, int have_dns, unsigned long now)
{
	if (have_dns) {
		g->known = 1;
		return 0;
	}
	if (g->known) {
		g->known = 0;
		g->over = 0;
		g->since = now;
	}
	/* latched: a counter that wraps does not reopen the window */
	if (now - g->since >= LVWR_DHCP_SHORT_WINDOW)
		g->over = 1;
	return g->over ? 0 : LVWR_DHCP_SHORT_SECS;
}

#endif
