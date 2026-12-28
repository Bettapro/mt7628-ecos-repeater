/* Host test of the blocked beacon detection (embedded/include/os/lvwr_bcn_stall.h, BW095) */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "lvwr_bcn_stall.h"

#define ROUND	10	/* the MLME task runs every 100 ms */

/* rounds for ticks, with one flush every "every" ticks (0: none); counts what was asked */
static unsigned int now, flushes, resets, logs;
static void run(struct lvwr_bcn_stall *s, unsigned int ticks, unsigned int every)
{
	unsigned int end = now + ticks;

	for (; now != end; now += ROUND) {
		int act;

		if (every && now / every != (now - ROUND) / every)
			flushes++;
		act = lvwr_bcn_stall_tick(s, flushes, 0, now);
		resets += !!(act & LVWR_STALL_DO_RESET);
		logs += !!(act & LVWR_STALL_DO_LOG);
	}
}

static void restart(struct lvwr_bcn_stall *s, unsigned int at)
{
	memset(s, 0, sizeof(*s));
	now = at;
	flushes = resets = logs = 0;
	lvwr_bcn_stall_tick(s, 0, 0, now);
}

/* rounds that do not measure (scan, no network), with the flushes going on */
static void idle(struct lvwr_bcn_stall *s, unsigned int ticks, unsigned int every)
{
	unsigned int end = now + ticks;

	for (; now != end; now += ROUND) {
		if (every && now / every != (now - ROUND) / every)
			flushes++;
		lvwr_bcn_stall_pause(s, flushes, now);
	}
}

/* one round now, with the flushes so far */
static int tick(struct lvwr_bcn_stall *s, int asked)
{
	return lvwr_bcn_stall_tick(s, flushes, asked, now);
}

/* rounds as MonitorBcnStall does them: the scan flag first, then pause or tick */
static void rounds(struct lvwr_bcn_stall *s, unsigned int ticks, unsigned int every, int scanning)
{
	unsigned int end = now + ticks;

	for (; now != end; now += ROUND) {
		int act;

		if (every && now / every != (now - ROUND) / every)
			flushes++;
		if (lvwr_bcn_stall_scan(s, scanning, now)) {
			lvwr_bcn_stall_pause(s, flushes, now);
			continue;
		}
		act = lvwr_bcn_stall_tick(s, flushes, 0, now);
		resets += !!(act & LVWR_STALL_DO_RESET);
		logs += !!(act & LVWR_STALL_DO_LOG);
	}
}

static void test_after_scan(void)
{
	struct lvwr_bcn_stall s;
	struct lvwr_bcn_mark m;
	unsigned int i, at;

	/* no main router: scan after scan, each leaving flushes behind: no verdict */
	restart(&s, 100000);
	for (i = 0; i < 200; i++) {
		rounds(&s, 300, 10, 1);
		rounds(&s, LVWR_STALL_SCAN_HOLD - 2 * ROUND, 10, 0);
		rounds(&s, 100, 0, 0);
	}
	assert(!resets && !logs && !s.on);
	/* the same flushes with no scan before them do give a verdict */
	restart(&s, 100000);
	rounds(&s, LVWR_STALL_SCAN_HOLD, 10, 0);
	assert(resets == 1 && s.on);
	/* the hold ends: LVWR_STALL_SCAN_HOLD after the last round of the scan */
	restart(&s, 100000);
	rounds(&s, 300, 0, 1);
	at = now - ROUND;
	assert(lvwr_bcn_stall_scan(&s, 0, at + LVWR_STALL_SCAN_HOLD - 1));
	assert(!lvwr_bcn_stall_scan(&s, 0, at + LVWR_STALL_SCAN_HOLD));
	/* a real block with no scan is found as before */
	restart(&s, 100000);
	rounds(&s, 6000, 100, 0);
	assert(resets == 1 && logs == 1 && s.on);
	rounds(&s, 18000, 100, 0);
	assert(s.failed >= 2 && lvwr_bcn_stall_blocked(&s, now));
	/* and across the wrap of the ticks */
	restart(&s, 0xffffff00u);
	rounds(&s, 200, 0, 1);
	rounds(&s, 6000, 100, 0);
	assert(resets == 1);

	/* the reference of the log line: 60-120 s old while the rounds go on */
	memset(&m, 0, sizeof(m));
	for (at = 100000; at <= 130000; at += ROUND)
		lvwr_bcn_mark_round(&m, at / 10, at);
	at -= ROUND;
	assert(at - m.old_at >= LVWR_STALL_WINDOW && at - m.old_at < 2 * LVWR_STALL_WINDOW);
	assert(at / 10 - m.old_tx == (at - m.old_at) / 10);
	/* rounds stopped for two hours (radio off): it starts from here */
	at += 720000;
	lvwr_bcn_mark_round(&m, 20000, at);
	assert(m.old_at == at && m.new_at == at && m.old_tx == 20000 && m.new_tx == 20000);
	lvwr_bcn_mark_round(&m, 20001, at + ROUND);
	assert(m.old_at == at && m.old_tx == 20000);
}

int main(void)
{
	struct lvwr_bcn_stall s;
	unsigned int i;

	/* the limit is not above the rate, the limit + 1 is */
	restart(&s, 100000);
	now += ROUND;
	flushes = LVWR_STALL_FLUSHES;
	assert(!tick(&s, 0) && !s.on);
	flushes++;
	assert(tick(&s, 0) == (LVWR_STALL_DO_LOG | LVWR_STALL_DO_RESET));
	assert(s.on && s.resets == 1 && s.failed == 0);

	/* a working unit: 13 flushes at once every 5 minutes, or 3 in 36 hours */
	restart(&s, 100000);
	for (i = 0; i < 288; i++) {
		flushes += 13;
		run(&s, LVWR_STALL_SLOW_WINDOW, 0);
	}
	assert(!resets && !logs && !s.on);
	restart(&s, 100000);
	for (i = 0; i < 3; i++) {
		flushes++;
		run(&s, 12 * 360000u, 0);
	}
	assert(!resets && !logs && !s.on && !s.failed);

	/* two networks blocked, 1.0/s: found within a minute, reset again, then seldom */
	restart(&s, 100000);
	run(&s, 6000, 100);
	assert(resets == 1 && logs == 1 && s.on && !s.failed);
	run(&s, 12000, 100);
	assert(resets == 2);
	run(&s, 6000, 100);
	assert(resets == 2 && s.failed == 2);	/* both had no effect: init/health.c may restart */
	run(&s, 360000, 100);			/* one hour */
	assert(resets >= 13 && resets <= 14);
	assert(logs <= 64);			/* at most one a minute */

	/* one network only, 11 and 15 a minute: below the short window, found by the long one */
	for (i = 400; i <= 545; i += 145) {
		restart(&s, 100000);
		run(&s, 15000, i);
		assert(!resets);
		run(&s, 15000, i);
		assert(resets == 1 && s.on);
		run(&s, 45000, i);
		assert(resets >= 2 && s.failed >= 2 && lvwr_bcn_stall_blocked(&s, now));
	}

	/* a block that comes and goes (4 s out of 15): the resets are not counted as successful */
	restart(&s, 100000);
	for (i = 0; i < 80; i++) {		/* 20 minutes */
		run(&s, 400, 100);
		run(&s, 1100, 0);
	}
	assert(resets >= 2 && s.failed >= 2);
	/* one minute blocked, four free, again and again */
	restart(&s, 100000);
	for (i = 0; i < 3; i++) {
		run(&s, 6000, 100);
		run(&s, 23000, 0);
	}
	assert(s.failed >= 2);

	/* asked by the handler: served at once, and never put off for the long gap */
	restart(&s, 100000);
	for (i = 0; i < 5; i++) {
		now += ROUND;
		assert(tick(&s, 1) & LVWR_STALL_DO_RESET);
		run(&s, LVWR_STALL_RESET_GAP - 2 * ROUND, 0);
		now += ROUND;
		assert(!(tick(&s, 1) & LVWR_STALL_DO_RESET));
	}

	/* a reset worked only after 5 clean minutes, the stall is forgotten after 10 */
	restart(&s, 100000);
	run(&s, 1920, 60);
	assert(resets == 1 && s.on);
	run(&s, LVWR_STALL_OK - 2000, 0);
	assert(s.on && !s.worked && !lvwr_bcn_stall_blocked(&s, now));
	run(&s, 1920, 60);			/* back before: the first reset did not work */
	assert(s.failed == 1);
	run(&s, LVWR_STALL_OK + ROUND, 0);
	assert(!s.on && s.worked == s.resets && !s.failed);
	run(&s, 1920, 60);
	assert(s.on && !s.failed);
	run(&s, LVWR_STALL_CLEAR + ROUND, 0);
	assert(!s.on && !s.resets && !s.worked && !s.failed);

	/* rounds stopped (radio off): not reported, all forgotten, what was flushed does not count */
	restart(&s, 100000);
	run(&s, 30000, 100);
	assert(s.failed == 2 && lvwr_bcn_stall_blocked(&s, now));
	assert(!lvwr_bcn_stall_blocked(&s, now + LVWR_STALL_ROUNDS_GAP));
	now += 2 * LVWR_STALL_ROUNDS_GAP;
	flushes += 100;
	assert(!tick(&s, 0) && !s.on && !s.failed && !s.resets);

	/* scan or no network: not reported meanwhile, neither time nor flushes count */
	restart(&s, 100000);
	idle(&s, 30000, 50);
	run(&s, 30000, 0);
	assert(!resets && !s.on);
	restart(&s, 100000);
	run(&s, 1920, 60);
	idle(&s, 2 * LVWR_STALL_CLEAR, 50);
	assert(!lvwr_bcn_stall_blocked(&s, now));
	run(&s, ROUND, 0);
	assert(resets == 1 && s.on && s.resets == 1 && !s.worked);
	/* short scans do not hide a slow stall */
	restart(&s, 100000);
	for (i = 0; i < 60; i++) {
		run(&s, 3000, 500);
		idle(&s, 300, 0);
	}
	assert(resets >= 2);

	/* the tick counter wraps, the driver counters start again */
	restart(&s, 0xffffff00u);
	run(&s, 12000, 0);
	assert(!resets && !s.on);
	restart(&s, 0xfffff000u);
	run(&s, 6000, 60);
	assert(resets == 1 && lvwr_bcn_stall_blocked(&s, now));
	flushes = 0;
	assert(!tick(&s, 0) && s.base == 0 && s.base5 == 0);

	test_after_scan();

	puts("PASS: blocked beacons (two windows, one network, intermittent, asked resets, success after 5 clean minutes, pause, hold after a scan, log reference, radio off, wrap)");
	return 0;
}
