/* Host test of the address choice of the routed networks' DHCP server (dhcpd/src/dhcps_net.c).
 * The constants, types and functions under test are cut from the source by tools/test_wifi_ui.py and
 * pasted at IMPLEMENTATION_TYPES and IMPLEMENTATION; there are no reservations and the clock is a variable. */
#include <arpa/inet.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>


static long clock_s;
static long now(void) { return clock_s; }

/* IMPLEMENTATION_TYPES */

/* no reservations */
static void res_load(struct res_tab *t, int net, unsigned long ip, unsigned long mask) { t->n = 0; }
static int res_find(const struct res_tab *t, const unsigned char *mac, unsigned long net, unsigned long mask, unsigned long *ip)
{
	(void)t; (void)mac; (void)net; (void)mask; (void)ip;
	return 0;
}
static int res_other(const struct res_tab *t, unsigned long ip, const unsigned char *mac)
{
	(void)t; (void)ip; (void)mac;
	return 0;
}

/* IMPLEMENTATION */

static struct net net;
static const unsigned char A[6] = { 2, 0, 0, 0, 0, 0xa };
static const unsigned char B[6] = { 2, 0, 0, 0, 0, 0xb };
static const unsigned char C[6] = { 2, 0, 0, 0, 0, 0xc };

/* DHCPREQUEST that is ACKed */
static struct lease *take(const unsigned char *mac, unsigned long want)
{
	struct lease *l = assign(&net, mac, want, 1);

	assert(l);
	l->expires = now() + LEASE_SECS;
	return l;
}

int main(void)
{
	unsigned long ip100 = inet_addr("192.168.5.100"), ip101 = inet_addr("192.168.5.101");
	struct lease *a, *b;

	net.ip = inet_addr("192.168.5.1");
	net.mask = inet_addr("255.255.255.0");
	clock_s = 10;

	/* renewal with a valid lease */
	take(C, ip100);		/* slot 0 */
	a = take(A, ip101);	/* slot 1 */
	assert(a == &net.leases[1] && a->ip == ip101);
	assert(take(A, ip101) == a && a->ip == ip101);

	/* renewal with an expired lease whose address is free */
	clock_s += LEASE_SECS + 1;
	assert(take(A, ip101) == a && a->ip == ip101);

	/* A holds .100 in slot 1 and expires, B gets .100 in slot 0, A returns */
	memset(net.leases, 0, sizeof net.leases);
	net.leases[0].ip = ip101;
	memcpy(net.leases[0].mac, C, 6);
	net.leases[0].expires = now() + 10;
	a = take(A, ip100);
	assert(a == &net.leases[1] && a->ip == ip100);
	clock_s += LEASE_SECS + 1;
	b = take(B, ip100);
	assert(b == &net.leases[0] && b->ip == ip100);
	a = take(A, ip100);
	assert(a->ip != ip100 && a->ip && !memcmp(a->mac, A, 6));
	assert(take(B, ip100)->ip == ip100);

	puts("PASS: dhcps lease of an address taken after expiry");
	return 0;
}
