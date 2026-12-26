/* Host test for the network schedule (init/sched.c).
 * Built by tools/test_wifi_ui.py with -DSCHED_HOST_TEST. */
#include <assert.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
/* a macro of the firmware headers (sys/param.h): a name of sched.c must not collide with it */
#define ticks cyg_ticks()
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
	/* the 32-bit time does not end in 2038: the unsigned UNIX time runs to 2106-02-07 06:28:15 (4294967295).
	 * Expected values from Python datetime (UTC date, local minute at -180 / +60, summer time) */
	assert(sched_minute(2085978495UL, -180) == 208 && sched_minute(2085978496UL, -180) == 208);	/* 2036-02-07 06:28:15/16 UTC */
	assert(sched_minute(2085978496UL, 60) == 448 && sched_minute(2085978496UL, 120) == 508);
	assert(sched_minute(2147483647UL, -180) == 14 && sched_minute(2147483648UL, -180) == 14);	/* 2038-01-19 03:14:07/08 UTC */
	assert(sched_minute(2147483647UL, 60) == 254 && sched_minute(2147483648UL, 60) == 254);
	assert(sched_minute(2147483648UL, 120) == 314);
	assert(sched_minute(2216250000UL, -180) == 1320 && sched_minute(2216250000UL, 60) == 120);	/* 2040-03-25 01:00 UTC */
	assert(sched_minute(2224756800UL, 60) == 780);						/* 2040-07-01 12:00 UTC */
	assert(sched_minute(4291747199UL, -180) == 1259 && sched_minute(4291747199UL, 60) == 59);	/* 2105-12-31 23:59:59 UTC */
	assert(sched_minute(4294967295UL, -180) == 208 && sched_minute(4294967295UL, 120) == 508);	/* 2106-02-07 06:28:15 UTC */
	assert(!sched_eu_dst(2085978496UL) && !sched_eu_dst(2147483647UL) && !sched_eu_dst(2147483648UL));	/* winter */
	assert(!sched_eu_dst(2153350799UL) && sched_eu_dst(2153350800UL));			/* 2038-03-28 01:00 UTC */
	assert(!sched_eu_dst(2216249999UL) && sched_eu_dst(2216250000UL));			/* 2040-03-25 01:00 UTC */
	assert(sched_eu_dst(2224756800UL));							/* 2040-07-01 */
	assert(sched_eu_dst(2234998799UL) && !sched_eu_dst(2234998800UL));			/* 2040-10-28 01:00 UTC */
	assert(!sched_eu_dst(4267731599UL) && sched_eu_dst(4267731600UL));			/* 2105-03-29 01:00 UTC */
	assert(sched_eu_dst(4275849600UL));							/* 2105-07-01 */
	assert(sched_eu_dst(4285875599UL) && !sched_eu_dst(4285875600UL));			/* 2105-10-25 01:00 UTC */
	assert(!sched_eu_dst(4291747199UL) && !sched_eu_dst(4293000000UL) && !sched_eu_dst(4294967295UL));	/* 2105-12-31, 2106-01-15, 2106-02-07 */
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
	/* sent once; mon refuses it (install incomplete): due again at the next due time, not in the same minute */
	assert(sched_reboot_due(239, 240, 240));
	sched_reboot_mark_sent();
	assert(!sched_reboot_due(239, 240, 240) && !sched_reboot_due(238, 241, 240));	/* sent: not sent again */
	sched_reboot_refused();
	assert(sched_reboot_due(239, 240, 240));	/* refused: the restart can be sent again */
	assert(!sched_reboot_due(240, 240, 240) && !sched_reboot_due(240, 241, 240));	/* but not twice in the same minute */
	assert(sched_reboot_due(1439, 0, 0) && !sched_reboot_due(239, 240, -1));	/* the next day's minute is due */
	/* summer time starts, local 02:00 becomes 03:00: a time in the missing hour is due at the jump */
	assert(sched_due(119, 180, 120) && sched_due(119, 180, 150) && sched_due(119, 180, 179));
	assert(sched_due(118, 181, 120) && sched_due(119, 180, 180) && !sched_due(180, 181, 150));
	assert(sched_due(100, 160, 130) && sched_due(100, 170, 130));		/* 60 and 70 minutes: the whole step */
	assert(!sched_due(100, 159, 130) && !sched_due(100, 171, 130));		/* 59 and 71: exact only */
	/* summer time ends, local 02:59 becomes 02:00: the hour comes again. Restart in the first pass
	 * (10 ms ticks): 65 minutes of uptime cover the second one, with rounds up to 90 s late */
	assert(sched_due(179, 120, 120) && !sched_due(179, 120, 150));
	assert(!sched_reboot_uptime_ok(0) && !sched_reboot_uptime_ok(360000));
	assert(!sched_reboot_uptime_ok((3600 + 90) * 100ULL) && !sched_reboot_uptime_ok(65 * 60 * 100));
	assert(sched_reboot_uptime_ok(65 * 60 * 100 + 1) && sched_reboot_uptime_ok(0x100000000ULL));
	{
		char s[16];
		/* 26/12/2026 15:35 UTC */
		unsigned long now = 1798299300UL;
		sched_stamp(now, now, 0, s, sizeof(s));
		assert(!strcmp(s, "15:35"));
		/* yesterday */
		sched_stamp(now - 86400 + 54 * 60, now, 0, s, sizeof(s));
		assert(!strcmp(s, "25/12 16:29"));
		/* the day changes at local midnight, not after 24 hours: 26/12 23:30 UTC is 27/12 at +60 */
		sched_stamp(1798327800UL, now, 60, s, sizeof(s));
		assert(!strcmp(s, "27/12 00:30"));
		sched_stamp(1798327800UL, 1798329600UL, 60, s, sizeof(s));
		assert(!strcmp(s, "00:30"));
		/* new year: 31/12/2026 23:59 seen on 1/1/2027 00:01 */
		sched_stamp(1798761540UL, 1798761660UL, 0, s, sizeof(s));
		assert(!strcmp(s, "31/12 23:59"));
		/* leap day 2028, and March after February in a common year */
		sched_stamp(1835438400UL, now, 0, s, sizeof(s));
		assert(!strcmp(s, "29/02 12:00"));
		sched_stamp(1804507200UL, now, 0, s, sizeof(s));
		assert(!strcmp(s, "08/03 12:00"));
		/* clock not synchronized: no time and no invented date */
		strcpy(s, "x");
		sched_stamp(0, 0, 60, s, sizeof(s));
		assert(!s[0]);
	}
	puts("PASS: event time (today, another day, new year, unknown clock)");
	puts("PASS: network schedule (format, windows across midnight, local time), LED setting and restart minute");
	return 0;
}
