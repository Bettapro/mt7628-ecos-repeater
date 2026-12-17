/* Host test for dhcpc_lease_times (dhcpc/src/dhcpc.c): T1 and T2 from the server are kept
 * only when 0 < T1 <= T2 <= lease, else the defaults (1/2 and 7/8 of the lease) are used, so
 * every delay of the lease timer (t1, t2 - t1, expiry - t2) is positive and fits the signed
 * 32-bit timeout() delay. The function is cut from the source by tools/test_wifi_ui.py and
 * pasted at IMPLEMENTATION, after DHCPC_LEASE_MAX_S. Built with UBSan. */
#include <assert.h>
#include <stdio.h>

#define DHCPC_LEASE_MAX_S	(0x7fffffffUL / 100)

/* IMPLEMENTATION */

static void check(unsigned int lease, unsigned int t1s, unsigned int t2s, unsigned int t1, unsigned int t2)
{
	unsigned int a = 0, b = 0, expiry = lease * 100;
	dhcpc_lease_times(lease, t1s, t2s, &a, &b);
	if (a != t1 || b != t2) {
		printf("lease %u T1 %u T2 %u: got %u/%u, expected %u/%u\n", lease, t1s, t2s, a, b, t1, t2);
		assert(0);
	}
	assert(a > 0 && a <= b && b <= expiry);
	assert(a <= 0x7fffffffU && b - a <= 0x7fffffffU && expiry - b <= 0x7fffffffU);
}

int main(void)
{
	unsigned int max = DHCPC_LEASE_MAX_S;

	/* defaults */
	check(3600, 0, 0, 180000, 315000);
	/* valid values from the server */
	check(3600, 1000, 2000, 100000, 200000);
	check(3600, 3600, 3600, 360000, 360000);
	/* T2 above the lease: default T2; T1 still valid */
	check(3600, 1000, 7200, 100000, 315000);
	/* T1 above T2: default T1, cut to T2 when T2 is small */
	check(3600, 3000, 2000, 180000, 200000);
	check(3600, 3000, 1000, 100000, 100000);
	/* T1 above the lease (would have wrapped *100): default */
	check(3600, 0xffffffffU, 0, 180000, 315000);
	check(3600, 0xffffffffU, 0xffffffffU, 180000, 315000);
	/* the longest lease: every delay fits */
	check(max, 0, 0, max * 100 / 2, max * 100 - max * 100 / 8);
	check(max, max, max, max * 100, max * 100);
	check(max, 1, max, 100, max * 100);
	/* a very short lease */
	check(1, 0, 0, 50, 88);
	puts("dhcpc_lease_test: all checks passed");
	return 0;
}
