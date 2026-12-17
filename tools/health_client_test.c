/* Host test for health_client_rejoined (init/health.c): a client whose association is younger
 * than the time since the previous snapshot left and joined again in between. The function is
 * cut from the source by tools/test_wifi_ui.py and pasted at IMPLEMENTATION. */
#include <assert.h>
#include <stdio.h>

/* IMPLEMENTATION */

int main(void)
{
	/* 30 s round: connected for a long time, or since before the previous round */
	assert(!health_client_rejoined(3600, 30));
	assert(!health_client_rejoined(30, 30));
	assert(!health_client_rejoined(28, 30));
	/* margin of 3 s: exactly at the margin is still the same association */
	assert(!health_client_rejoined(27, 30));
	assert(health_client_rejoined(26, 30));
	/* flushed and back within the round */
	assert(health_client_rejoined(5, 30));
	assert(health_client_rejoined(0, 30));
	/* no negative wrap with a short elapsed time */
	assert(!health_client_rejoined(0, 2));
	assert(!health_client_rejoined(0, 3));
	assert(health_client_rejoined(0, 4));
	puts("PASS: client re-association detection");
	return 0;
}
