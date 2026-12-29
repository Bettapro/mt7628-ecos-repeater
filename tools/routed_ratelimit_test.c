/* Host test for the speed limit of the bridged networks the device routes for (bridge.c:
 * bdg_ratelimit_drop, lvwr_rl_nat_drop). test_wifi_ui.py extracts those functions from bridge.c
 * into rl_bridge.inc. Built with -DLVWR_RL_HOST_TEST. */
#include <stdio.h>
#include <string.h>
#include <sys/types.h>

#define bcmp(a, b, n)	memcmp(a, b, n)
#define bcopy(s, d, n)	memcpy(d, s, n)
#define bzero(p, n)	memset(p, 0, n)
#define LVWR_RL_LOCK()		do { } while (0)
#define LVWR_RL_UNLOCK()	do { } while (0)
#include "lvwr_ratelimit.h"

struct ifnet { const char *if_name; int bridged; };
struct ether_header { u_char ether_dhost[6], ether_shost[6]; unsigned short ether_type; };
#define BDG_USED(ifp)	((ifp)->bridged)
#define CFG_SYS_OPMODE		1
#define CFG_WLN_ApCliEnable	2
static int do_bridge = 1, cfg_opmode, cfg_apcli;
struct ifnet *net_extra_port_ra;

int CFG_get(int id, void *val)
{
	*(int *)val = id == CFG_SYS_OPMODE ? cfg_opmode : cfg_apcli;
	return 0;
}
unsigned long long cyg_current_time(void) { return 100; }

#include "rl_bridge.inc"

static int fails;
#define CHECK(cond, msg) do { if (!(cond)) { printf("FAIL: %s\n", msg); fails++; } } while (0)

static struct ifnet ra0 = { "ra", 1 }, ra1 = { "ra", 1 }, eth0 = { "eth", 1 }, apcli0 = { "apcli", 1 };
static struct ether_header down = { { 2, 1, 2, 3, 4, 5 }, { 2, 0, 0, 0, 0, 1 }, 0 };
static struct ether_header up = { { 2, 0, 0, 0, 0, 1 }, { 2, 1, 2, 3, 4, 5 }, 0 };

/* frames of 1500 bytes dropped out of 10: 1 Mbps lets 8 through (12500 byte burst) */
static int routed_down(struct ifnet *dst)
{
	int i, n = 0;
	bdg_ratelimit_set(1, 1);
	for (i = 0; i < 10; i++)
		n += bdg_ratelimit_drop(NULL, dst, &down, 1500);
	return n;
}

static int routed_up(struct ifnet *src)
{
	int i, n = 0;
	bdg_ratelimit_set(1, 1);
	for (i = 0; i < 10; i++)
		n += lvwr_rl_nat_drop(src, up.ether_shost, 1, 1500);
	return n;
}

static int forwarded(struct ifnet *src, struct ifnet *dst, struct ether_header *eh)
{
	int i, n = 0;
	bdg_ratelimit_set(1, 1);
	for (i = 0; i < 10; i++)
		n += bdg_ratelimit_drop(src, dst, eh, 1500);
	return n;
}

static void mode(int opmode, int apcli)
{
	cfg_opmode = opmode;
	cfg_apcli = apcli;
}

int main(void)
{
	mode(1, 0);		/* gateway */
	CHECK(routed_down(&ra0) == 2, "gateway: routed traffic to a bridged raN limited");
	CHECK(routed_up(&ra0) == 2, "gateway: routed traffic from a bridged raN limited");
	CHECK(routed_down(&eth0) == 0 && routed_up(&eth0) == 0, "gateway: the cable is not limited");
	CHECK(forwarded(&ra0, &eth0, &up) == 2 && forwarded(&eth0, &ra0, &down) == 2, "gateway: bridge ports still limited");
	mode(2, 1);		/* router with a Wi-Fi uplink */
	CHECK(routed_down(&ra1) == 2 && routed_up(&ra1) == 2, "router: routed traffic limited");
	mode(3, 1);		/* repeater */
	CHECK(routed_down(&ra0) == 0 && routed_up(&ra0) == 0, "repeater: the device's own frames not limited");
	CHECK(forwarded(&apcli0, &ra0, &down) == 2 && forwarded(&ra0, &apcli0, &up) == 2, "repeater: forwarding limited");
	mode(2, 0);		/* no uplink: node of the upstream network */
	CHECK(routed_down(&ra0) == 0 && routed_up(&ra0) == 0, "opmode 2 without uplink: as repeater");
	mode(3, 1);
	net_extra_port_ra = &ra1;	/* ra1 and the Ethernet port in a routed network */
	CHECK(routed_down(&ra1) == 2 && routed_up(&ra1) == 2, "network of the Ethernet port: routed traffic limited");
	CHECK(routed_down(&ra0) == 0 && routed_up(&ra0) == 0, "network of the Ethernet port: the LAN bridge not limited");
	mode(1, 0);
	ra0.bridged = 0;
	CHECK(routed_up(&ra0) == 2, "NAT network: from the client limited");
	bdg_ratelimit_set(0, 0);
	CHECK(bdg_ratelimit_drop(NULL, &ra1, &down, 1500) == 0 && lvwr_rl_nat_drop(&ra1, up.ether_shost, 1, 1500) == 0, "no limit set");
	if (fails)
		return 1;
	printf("routed_ratelimit_test: OK\n");
	return 0;
}
