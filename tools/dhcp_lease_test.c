/* Host test of dhcpd/src/lvwr_dhcp_lease.h: short leases while the DNS to announce is unknown,
 * only for a while after boot or after its loss. */
#include <assert.h>
#include <stdio.h>
#include "lvwr_dhcp_lease.h"

#define S	LVWR_DHCP_SHORT_SECS
#define W	LVWR_DHCP_SHORT_WINDOW

int main(void)
{
	static struct lvwr_dns_gap g;
	struct lvwr_dns_gap boot = { 0, 0, 0 }, wrap = { 0, 0, 0 };

	/* from boot */
	assert(lvwr_dhcp_short_lease(&g, 0, 0) == S);
	assert(lvwr_dhcp_short_lease(&g, 0, W - 1) == S);
	assert(lvwr_dhcp_short_lease(&g, 0, W) == 0);
	assert(lvwr_dhcp_short_lease(&g, 0, W + 5000) == 0);
	/* the DNS arrives: full leases */
	assert(lvwr_dhcp_short_lease(&g, 1, W + 6000) == 0);
	/* lost: a new window, dated at the loss */
	assert(lvwr_dhcp_short_lease(&g, 0, 10000) == S);
	assert(lvwr_dhcp_short_lease(&g, 0, 10000 + W - 1) == S);
	assert(lvwr_dhcp_short_lease(&g, 0, 10000 + W) == 0);

	/* the DNS arrives within the boot window */
	assert(lvwr_dhcp_short_lease(&boot, 0, 20) == S);
	assert(lvwr_dhcp_short_lease(&boot, 1, 40) == 0);
	assert(lvwr_dhcp_short_lease(&boot, 1, 50) == 0);

	/* a window across the wrap of the counter, then over for good */
	wrap.known = 1;
	assert(lvwr_dhcp_short_lease(&wrap, 0, (unsigned long)-10) == S);
	assert(lvwr_dhcp_short_lease(&wrap, 0, 20) == S);
	assert(lvwr_dhcp_short_lease(&wrap, 0, W) == 0);
	assert(lvwr_dhcp_short_lease(&wrap, 0, 30) == 0);

	puts("dhcp_lease: all tests passed");
	return 0;
}
