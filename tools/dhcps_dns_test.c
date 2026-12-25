/* Host test of DHCPS_net_set_dns (dhcpd/src/dhcps_net.c): other DNS servers for a running pool.
 * The function is cut from the source by tools/test_wifi_ui.py and pasted at IMPLEMENTATION. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

struct net { char ifname[8]; unsigned long dns, dns2; int leases; };
typedef int cyg_mutex_t;
static struct net *nets[7];
static int n_nets, started, held, taken;
static cyg_mutex_t lock;
static void cyg_mutex_lock(cyg_mutex_t *m) { assert(started && m == &lock && !held); held = 1; taken++; }
static void cyg_mutex_unlock(cyg_mutex_t *m) { assert(m == &lock && held); held = 0; }

/* IMPLEMENTATION */

int main(void)
{
	static struct net a = { "ra1", 1, 2, 3 }, b = { "ra2", 4, 5, 6 };

	DHCPS_net_set_dns("ra1", 9, 8);	/* no pool yet: the lock is not there */
	assert(!taken);
	nets[0] = &a;
	nets[1] = &b;
	n_nets = 2;
	started = 1;
	DHCPS_net_set_dns("ra2", 9, 8);
	assert(b.dns == 9 && b.dns2 == 8 && b.leases == 6 && a.dns == 1 && a.dns2 == 2 && !held);
	DHCPS_net_set_dns("ra5", 7, 7);
	assert(a.dns == 1 && b.dns == 9 && n_nets == 2);
	DHCPS_net_set_dns("ra2", 0, 0);
	assert(!b.dns && !b.dns2 && !held);
	puts("PASS: DNS of a running NAT DHCP pool changed, leases kept");
	return 0;
}
