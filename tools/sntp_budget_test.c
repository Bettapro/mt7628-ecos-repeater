/* Host test for the time budget of one SNTP attempt (wg/wg_sntp_budget.h).
 * Built by tools/test_wifi_ui.py. */
#include <assert.h>
#include <stdio.h>
#include "../ra305x_ap_adv/ra305x_router/wg/wg_sntp_budget.h"

int main(void)
{
	long s, u;

	/* left: full budget at the start, shrinking, zero when used up or past it */
	assert(wg_sntp_left(1000, 1000, 600) == 600);
	assert(wg_sntp_left(1000, 1250, 600) == 350);
	assert(wg_sntp_left(1000, 1599, 600) == 1);
	assert(wg_sntp_left(1000, 1600, 600) == 0);
	assert(wg_sntp_left(1000, 9000, 600) == 0);
	/* the 32 bit tick counter wraps: 0x20 ticks used across the wrap */
	assert(wg_sntp_left(0xFFFFFFF0UL, 0x10UL, 600) == 568);
	assert(wg_sntp_left(0xFFFFFFF0UL, 0x10UL + 600UL, 600) == 0);

	/* timeout: capped at 3 s, trimmed to what is left, refused when nothing is left */
	assert(wg_sntp_rcv_timeout(600, &s, &u) == 1 && s == 3 && u == 0);
	assert(wg_sntp_rcv_timeout(300, &s, &u) == 1 && s == 3 && u == 0);
	assert(wg_sntp_rcv_timeout(250, &s, &u) == 1 && s == 2 && u == 500000);
	assert(wg_sntp_rcv_timeout(1, &s, &u) == 1 && s == 0 && u == 10000);
	assert(wg_sntp_rcv_timeout(0, &s, &u) == 0);
	assert(wg_sntp_rcv_timeout(-5, &s, &u) == 0);

	/* three servers that each use their whole timeout: the third is skipped (6 s budget) */
	{
		long now = 0, asked = 0, i;
		for (i = 0; i < 3; i++) {
			long left = wg_sntp_left(0, now, WG_SNTP_BUDGET_TICKS);
			if (!wg_sntp_rcv_timeout(left, &s, &u))
				break;
			asked++;
			now += s * 100 + u / 10000;
		}
		assert(asked == 2 && now == 600);
	}
	/* the first server always gets its turn, even if DNS took longer than the budget afterwards */
	assert(wg_sntp_rcv_timeout(wg_sntp_left(0, 0, WG_SNTP_BUDGET_TICKS), &s, &u) == 1);
	assert(wg_sntp_rcv_timeout(wg_sntp_left(0, 900, WG_SNTP_BUDGET_TICKS), &s, &u) == 0);

	printf("PASS sntp_budget\n");
	return 0;
}
