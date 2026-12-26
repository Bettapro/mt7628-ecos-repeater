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

int main(void)
{
	struct lvwr_bcn_stall s;
	unsigned int first;

	/* the limit is not above the rate, the limit + 1 is */
	restart(&s, 100000);
	assert(!lvwr_bcn_stall_tick(&s, LVWR_STALL_FLUSHES, 0, 100010) && !s.on);
	assert(lvwr_bcn_stall_tick(&s, LVWR_STALL_FLUSHES + 1, 0, 100020) == (LVWR_STALL_DO_LOG | LVWR_STALL_DO_RESET));
	assert(s.on && s.resets == 1 && s.failed == 0);

	/* the window: what is left of the previous one does not count */
	restart(&s, 100000);
	lvwr_bcn_stall_tick(&s, 0, 0, 100000);
	lvwr_bcn_stall_tick(&s, LVWR_STALL_FLUSHES, 0, 100000 + LVWR_STALL_WINDOW);
	assert(!lvwr_bcn_stall_tick(&s, LVWR_STALL_FLUSHES + 1, 0, 100010 + LVWR_STALL_WINDOW));

	/* a working unit: 13 flushes at once every 5 minutes, for a day */
	restart(&s, 100000);
	for (first = 0; first < 288; first++) {
		flushes += 13;
		run(&s, 30000, 0);
	}
	assert(!resets && !logs && !s.on);

	/* the slowest stall seen, 1.0/s: found within a minute, reset again after one, then seldom */
	restart(&s, 100000);
	run(&s, 6000, 100);
	assert(resets == 1 && logs == 1 && s.on && !s.failed);
	run(&s, 12000, 100);
	assert(resets == 2);
	run(&s, 6000, 100);
	assert(resets == 2 && s.failed == 2);	/* both had no effect: init/health.c may restart */
	first = resets;
	run(&s, 360000, 100);			/* one hour */
	assert(resets - first >= 11 && resets - first <= 12);
	assert(logs <= 64);			/* at most one a minute */

	/* never two resets closer than the gap, whoever asks */
	restart(&s, 100000);
	assert(lvwr_bcn_stall_tick(&s, 0, 1, now) & LVWR_STALL_DO_RESET);
	assert(!(lvwr_bcn_stall_tick(&s, 0, 1, now + LVWR_STALL_RESET_GAP - 1) & LVWR_STALL_DO_RESET));
	assert(lvwr_bcn_stall_tick(&s, 0, 1, now + LVWR_STALL_RESET_GAP) & LVWR_STALL_DO_RESET);
	assert(!(lvwr_bcn_stall_tick(&s, 0, 1, now + LVWR_STALL_RESET_GAP + LVWR_STALL_RESET_GAP_LONG - 1) & LVWR_STALL_DO_RESET));
	assert(lvwr_bcn_stall_tick(&s, 0, 1, now + LVWR_STALL_RESET_GAP + LVWR_STALL_RESET_GAP_LONG) & LVWR_STALL_DO_RESET);

	/* a reset that works: not above the rate after a whole window, forgotten after ten minutes */
	restart(&s, 100000);
	run(&s, 1920, 60);
	assert(resets == 1 && s.on);
	run(&s, 2 * LVWR_STALL_WINDOW, 0);
	assert(!s.on && s.resets == 1 && !s.failed);
	run(&s, LVWR_STALL_CLEAR, 0);
	assert(!s.resets && !s.failed && resets == 1);

	/* three short stalls, each ended by its reset: none is without effect, no restart */
	restart(&s, 100000);
	for (first = 0; first < 3; first++) {
		run(&s, 1920, 60);
		assert(s.on && !s.failed);
		run(&s, 2 * LVWR_STALL_WINDOW, 0);
		assert(!s.on && !s.failed);
	}
	assert(resets >= 2);
	run(&s, 12000, 60);			/* then one that no reset ends */
	assert(s.on && s.failed >= 1);

	/* the rounds stop during a stall (radio off): it is not reported for ever */
	restart(&s, 0xfffff000u);
	run(&s, 6000, 60);
	assert(lvwr_bcn_stall_blocked(&s, now));
	assert(lvwr_bcn_stall_blocked(&s, s.last_bad + 2 * LVWR_STALL_WINDOW - 1));
	assert(!lvwr_bcn_stall_blocked(&s, s.last_bad + 2 * LVWR_STALL_WINDOW));

	/* the tick counter wraps, the driver counters start again */
	restart(&s, 0xffffff00u);
	run(&s, 12000, 0);
	assert(!resets && !s.on);
	run(&s, 6000, 60);
	assert(resets == 1);
	flushes = 0;
	assert(!lvwr_bcn_stall_tick(&s, 0, 0, now) && s.base == 0);

	puts("PASS: blocked beacons (rate at the limit, gap between resets, resets that worked, end of the stall)");
	return 0;
}
