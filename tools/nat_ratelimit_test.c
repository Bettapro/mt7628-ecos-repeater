/* Host test for ra305x_ap_adv/ra305x_router/include/lvwr_ratelimit.h (speed limit per Wi-Fi client):
 * decision for the Wi-Fi networks in NAT mode (off = never drop, interface in the bridge = untouched,
 * NAT = drop over the bucket) and the shared token bucket. Built with -DLVWR_RL_HOST_TEST. */
#include <stdio.h>
#include <string.h>

#define bcmp(a, b, n)	memcmp(a, b, n)
#define bcopy(s, d, n)	memcpy(d, s, n)
#define bzero(p, n)	memset(p, 0, n)
#define LVWR_RL_LOCK()	do { locks++; } while (0)
#define LVWR_RL_UNLOCK()	do { } while (0)

static int locks;
#include "lvwr_ratelimit.h"

static int fails;
#define CHECK(cond, msg) do { if (!(cond)) { printf("FAIL: %s\n", msg); fails++; } } while (0)

static const unsigned char cli[6] = { 0x02, 1, 2, 3, 4, 5 };
static const unsigned char cli2[6] = { 0x02, 9, 9, 9, 9, 9 };
static const unsigned char mc[6] = { 0x01, 0, 0x5e, 0, 0, 1 };

static void test_off(void)
{
	int i;

	lvwr_rl_set(0, 0);
	locks = 0;
	for (i = 0; i < 100; i++)
		CHECK(lvwr_rl_nat("ra1", 0, cli, 0, 1500, 0) == 0 && lvwr_rl_nat("ra1", 0, cli, 1, 1500, 0) == 0, "limit off: never drop");
	CHECK(locks == 0, "limit off: no lock");
	lvwr_rl_set(0, 10);		/* only up limited: down stays off */
	locks = 0;
	CHECK(lvwr_rl_nat("ra1", 0, cli, 0, 1500, 0) == 0 && locks == 0, "down off with up set: no lock");
}

static void test_bridge_untouched(void)
{
	int i;
	unsigned long d, u;

	lvwr_rl_set(1, 1);
	for (i = 0; i < 100; i++)
		CHECK(lvwr_rl_nat("ra1", 1, cli, 1, 1500, 0) == 0, "interface in the bridge: not touched");
	CHECK(lvwr_rl_drops_get(cli, &d, &u) < 0, "interface in the bridge: no entry created");
	CHECK(lvwr_rl_nat("eth2", 0, cli, 1, 1500, 0) == 0 && lvwr_rl_nat("apcli0", 0, cli, 0, 1500, 0) == 0, "not a raN interface: not touched");
	CHECK(lvwr_rl_nat(NULL, 0, cli, 0, 1500, 0) == 0, "no name: not touched");
	CHECK(lvwr_rl_nat("ra1", 0, mc, 0, 1500, 0) == 0, "multicast: not limited");
}

static void test_nat_drop(void)
{
	int i, passed = 0, dropped = 0;
	unsigned long d, u;

	lvwr_rl_set(1, 2);	/* 1250 and 2500 bytes per tick; burst 12500 and 25000 bytes */
	for (i = 0; i < 10; i++)
		if (lvwr_rl_nat("ra2", 0, cli, 0, 1500, 100)) dropped++; else passed++;
	CHECK(passed == 8 && dropped == 2, "down: burst of 8 frames (12500 bytes), then drop");
	CHECK(lvwr_rl_drops_get(cli, &d, &u) == 0 && d == 2 && u == 0, "down drops counted per client");
	CHECK(lvwr_rl_nat("ra2", 0, cli2, 0, 1500, 100) == 0, "other client has its own bucket");
	CHECK(lvwr_rl_nat("ra2", 0, cli, 1, 1500, 100) == 0, "up bucket is separate from down");
	CHECK(lvwr_rl_nat("ra2", 0, cli, 0, 1500, 101) == 0, "refilled after a tick (500 + 1250 bytes)");
	passed = dropped = 0;
	for (i = 0; i < 40; i++)
		if (lvwr_rl_nat("ra6", 0, cli, 1, 1500, 200)) dropped++; else passed++;
	CHECK(passed == 16 && dropped == 24, "up: 25000 byte burst, same table for ra6");
	CHECK(lvwr_rl_drops_get(cli, &d, &u) == 0 && u == 24, "up drops counted");
}

/* 64 clients keep their own bucket; one more replaces only the least recent */
static void test_table(void)
{
	unsigned char m[6] = { 0x02, 0, 0, 0, 1, 0 };
	unsigned long d, u;
	int i, j, known = 0;

	lvwr_rl_set(1, 1);
	for (j = 0; j < 2; j++)
		for (i = 0; i < 64; i++) {
			m[5] = i;
			lvwr_rl_nat("ra1", 0, m, 0, 1500, 0);
		}
	for (i = 0; i < 64; i++) {
		m[5] = i;
		known += lvwr_rl_drops_get(m, &d, &u) == 0;
	}
	CHECK(known == 64, "64 clients all kept");
	CHECK(lvwr_rl_tab[0].used && lvwr_rl_tab[0].mac[5] == 0, "entries fill from the start");
	m[5] = 64;
	lvwr_rl_nat("ra1", 0, m, 0, 1500, 0);
	CHECK(lvwr_rl_drops_get(m, &d, &u) == 0, "65th client added");
	m[5] = 0;
	CHECK(lvwr_rl_drops_get(m, &d, &u) < 0, "least recent client replaced");
	m[5] = 1;
	CHECK(lvwr_rl_drops_get(m, &d, &u) == 0, "the others stay");
}

int main(void)
{
	test_off();
	test_bridge_untouched();
	test_nat_drop();
	test_table();
	if (fails)
		return 1;
	printf("nat_ratelimit_test: OK\n");
	return 0;
}
