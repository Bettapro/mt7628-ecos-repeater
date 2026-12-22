/* Host test for the uplink link decisions of the Wi-Fi driver (ap/ap_apcli.c): when to
 * probe the main router, when to drop the uplink, when the local AP has to restart.
 * The block is cut from the source by tools/test_wifi_ui.py and pasted at IMPLEMENTATION. */
#include <assert.h>
#include <limits.h>
#include <stdio.h>

typedef unsigned long ULONG;
typedef long LONG;
typedef unsigned char UCHAR;
typedef int BOOLEAN;
#define TRUE 1
#define FALSE 0
#define OS_HZ 100
#define EXTCHA_NONE 0
#define EXTCHA_ABOVE 1
#define EXTCHA_BELOW 3

/* IMPLEMENTATION */

static void check_ages(ULONG last)
{
	/* probe after more than 2 s of silence, drop after more than 8 s */
	assert(!apcli_probe_due(last, last));
	assert(!apcli_probe_due(last + 2 * OS_HZ, last));
	assert(apcli_probe_due(last + 2 * OS_HZ + 1, last));
	assert(!apcli_link_lost(last + 4 * OS_HZ + 1, last));
	assert(!apcli_link_lost(last + 8 * OS_HZ, last));
	assert(apcli_link_lost(last + 8 * OS_HZ + 1, last));
	/* a last time moved past now (scan compensation) is not a silence */
	assert(!apcli_probe_due(last - 1, last));
	assert(!apcli_link_lost(last - 1, last));
}

int main(void)
{
	check_ages(1000);
	/* the tick counter goes back to zero between the two times */
	check_ages(ULONG_MAX);
	check_ages(ULONG_MAX - 3 * OS_HZ);
	check_ages(0);

	/* same channel and extension */
	assert(!apcli_ap_restart_needed(6, EXTCHA_ABOVE, 6, 1, EXTCHA_ABOVE));
	assert(!apcli_ap_restart_needed(6, EXTCHA_NONE, 6, 0, EXTCHA_NONE));
	/* 20 MHz main router: no restart whatever the local extension is */
	assert(!apcli_ap_restart_needed(6, EXTCHA_ABOVE, 6, 0, EXTCHA_NONE));
	assert(!apcli_ap_restart_needed(6, EXTCHA_BELOW, 6, 0, EXTCHA_NONE));
	assert(!apcli_ap_restart_needed(6, EXTCHA_BELOW, 6, 0, EXTCHA_ABOVE));
	assert(!apcli_ap_restart_needed(6, EXTCHA_BELOW, 6, 1, EXTCHA_NONE));
	/* 40 MHz main router on the other extension */
	assert(apcli_ap_restart_needed(6, EXTCHA_BELOW, 6, 1, EXTCHA_ABOVE));
	assert(apcli_ap_restart_needed(6, EXTCHA_NONE, 6, 1, EXTCHA_ABOVE));
	/* another channel */
	assert(apcli_ap_restart_needed(6, EXTCHA_ABOVE, 1, 1, EXTCHA_ABOVE));
	assert(apcli_ap_restart_needed(6, EXTCHA_NONE, 11, 0, EXTCHA_NONE));

	puts("apcli_link_test OK");
	return 0;
}
