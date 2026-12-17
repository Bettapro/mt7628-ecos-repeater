/* Host test for the network schedule (init/sched.c).
 * Built by tools/test_wifi_ui.py with -DSCHED_HOST_TEST. */
#include <assert.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "../ra305x_ap_adv/ra305x_router/init/sched.c"

int main(void)
{
	int f, t;
	assert(!sched_parse("08:00-22:30", &f, &t) && f == 480 && t == 1350);
	assert(!sched_parse("22:00-06:00", &f, &t) && f == 1320 && t == 360);
	assert(!sched_parse("00:00-24:00", &f, &t) && f == 0 && t == 1440);
	assert(sched_parse("8:00-22:00", &f, &t) && sched_parse("08:00-25:00", &f, &t) && sched_parse("08:60-09:00", &f, &t));
	assert(sched_parse("08:00-24:30", &f, &t) && sched_parse("08:00-22:00x", &f, &t) && sched_parse("", &f, &t));
	/* inside, edges, crossing midnight, whole day */
	assert(sched_on(480, 480, 1350) && !sched_on(1350, 480, 1350) && !sched_on(479, 480, 1350));
	assert(sched_on(1400, 1320, 360) && sched_on(100, 1320, 360) && !sched_on(720, 1320, 360));
	assert(sched_on(5, 600, 600));
	/* local minute: UTC 12:00 at -180 is 09:00; negative wrap */
	assert(sched_minute(12 * 3600L, -180) == 9 * 60);
	assert(sched_minute(60L, -180) == 1440 - 180 + 1);
	assert(sched_minute(23 * 3600L, 120) == 60);
	/* EU summer time: last Sunday of March/October at 01:00 UTC (2026: 29/3 and 25/10; 2024: 31/3) */
	assert(!sched_eu_dst(1774745999L) && sched_eu_dst(1774746000L));
	assert(sched_eu_dst(1792889999L) && !sched_eu_dst(1792890000L));
	assert(sched_eu_dst(1782864000L) && !sched_eu_dst(1768435200L) && !sched_eu_dst(1767225599L));
	assert(!sched_eu_dst(1711846799L) && sched_eu_dst(1711846800L));
	/* scheduled restart: "HH:MM" */
	assert(sched_hhmm("04:00") == 240 && sched_hhmm("23:59") == 1439 && sched_hhmm("00:00") == 0);
	assert(sched_hhmm("24:00") < 0 && sched_hhmm("4:00") < 0 && sched_hhmm("04:60") < 0 && sched_hhmm("04:00x") < 0 && sched_hhmm("") < 0);
	/* LEDs: on (empty or "on"), off, or off inside a window */
	{
		int m, a, b;
		assert(!sched_led_parse("", &m, &a, &b) && m == 0);
		assert(!sched_led_parse("on", &m, &a, &b) && m == 0);
		assert(!sched_led_parse("off", &m, &a, &b) && m == 1);
		assert(!sched_led_parse("22:30-07:00", &m, &a, &b) && m == 2 && a == 1350 && b == 420);
		assert(sched_led_parse("07:00-07:00", &m, &a, &b) && sched_led_parse("Off", &m, &a, &b) && sched_led_parse("22:30", &m, &a, &b));
		assert(sched_led_parse("25:00-07:00", &m, &a, &b) && sched_led_parse("22:30-07:00 ", &m, &a, &b));
		assert(!sched_led_dark(0, 0, 0, 100, 1) && sched_led_dark(1, 0, 0, 100, 0));
		assert(sched_led_dark(2, 1350, 420, 1400, 1) && sched_led_dark(2, 1350, 420, 60, 1) && !sched_led_dark(2, 1350, 420, 420, 1));
		assert(!sched_led_dark(2, 1350, 420, 60, 0)); /* the window waits for the clock: LEDs stay on */
		assert(sched_led_dark(2, 60, 120, 60, 1) && !sched_led_dark(2, 60, 120, 120, 1));
	}
	/* scheduled restart: a minute skipped by a long round still counts, once */
	assert(sched_due(-1, 240, 240) && !sched_due(-1, 241, 240));		/* first round: exact minute only */
	assert(sched_due(239, 240, 240) && sched_due(238, 241, 240));		/* 04:00 skipped by a long round */
	assert(!sched_due(240, 241, 240) && !sched_due(240, 240, 240));	/* already past: not again */
	assert(sched_due(1438, 1, 0) && sched_due(1439, 0, 0));		/* across midnight */
	assert(!sched_due(100, 200, 150) && sched_due(100, 200, 200));		/* clock step over 10 minutes: exact only */
	assert(!sched_due(239, 240, -1) && !sched_due(239, -1, 240));
	puts("PASS: network schedule (format, windows across midnight, local time), LED setting and restart minute");
	return 0;
}
