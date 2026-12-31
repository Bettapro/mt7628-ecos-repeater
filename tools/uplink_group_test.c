/* Group frames of the main router lost: probes, new connection, brake
 * (include/os/lvwr_uplink_group.h). Built by tools/test_wifi_ui.py. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "os/lvwr_uplink_group.h"

#define HZ	100u

static struct lvwr_uplink_group g;
static unsigned int now, linked;
static unsigned int probes, rejoins;

/* "seconds" checks, one a second; each second the frames given arrive */
static void run(unsigned int seconds, int group, int unicast)
{
	while (seconds--) {
		int what;

		now += HZ;
		if (group)
			lvwr_uplink_group_rx(&g, 1);
		if (unicast)
			lvwr_uplink_group_rx(&g, 0);
		what = lvwr_uplink_group_tick(&g, now, linked, HZ);
		if (what == LVWR_UPGROUP_PROBE)
			probes++;
		if (what == LVWR_UPGROUP_REJOIN) {
			rejoins++;
			linked = now;	/* the driver connects again */
		}
	}
}

/* seconds until the next new connection, 0 if none within "limit" */
static unsigned int until_rejoin(unsigned int limit)
{
	unsigned int before = rejoins, s;

	for (s = 1; s <= limit; s++) {
		run(1, 0, 1);
		if (rejoins != before)
			return s;
	}
	return 0;
}

/* the next new connection comes "s" seconds after the last one, or at the first probe after that */
static void held(unsigned int s)
{
	unsigned int took = until_rejoin(8000);

	assert(took >= s && took < s + LVWR_UPGROUP_PROBE_S);
}

static void start(unsigned int at)
{
	memset(&g, 0, sizeof(g));
	now = at;
	linked = at;
	probes = rejoins = 0;
}

int main(void)
{
	unsigned int s, at[2] = {1000, 0u - 90 * HZ};
	int i;

	/* the second round: the ticks wrap during the fault */
	for (i = 0; i < 2; i++) {
		/* healthy: no probe */
		start(at[i]);
		run(300, 1, 1);
		assert(!probes && !rejoins);

		/* deaf: the first probe after 60 s, one every 10 s, the verdict 10 s after the sixth */
		run(59, 0, 1);
		assert(!probes);
		run(1, 0, 1);
		assert(probes == 1);
		run(9, 0, 1);
		assert(probes == 1);
		run(1, 0, 1);
		assert(probes == 2);
		run(49, 0, 1);
		assert(probes == 6 && !rejoins);
		run(1, 0, 1);
		assert(rejoins == 1);
	}

	/* probes answered by their echo: the connection stays */
	start(1000);
	run(10, 1, 1);
	for (s = 0; s < 20; s++) {
		run(60, 0, 1);
		run(1, 1, 1);
	}
	assert(probes == 20 && !rejoins);

	/* no unicast either: nothing is sent, and it starts when unicast comes back */
	start(1000);
	run(10, 1, 1);
	run(3600, 0, 0);
	assert(probes <= 1 && !rejoins);
	probes = 0;
	run(1, 0, 1);
	assert(probes == 1);
	/* never any unicast: not even one probe */
	start(1000);
	run(10, 1, 0);
	run(3600, 0, 0);
	assert(!probes && !rejoins);

	/* brake: at least 10 minutes, doubled each time, at most 2 hours */
	start(0u - 1000 * HZ);
	run(10, 1, 1);
	assert(until_rejoin(200) == 120);
	for (s = 600; s <= 4800; s *= 2)
		held(s);
	held(7200);
	held(7200);
	/* the probes go on while held */
	probes = 0;
	run(600, 0, 1);
	assert(probes > 50);
	/* group frames for twice the wait release the brake */
	run(2 * 7200, 1, 1);
	assert(until_rejoin(200) == 120);
	held(600);

	/* a router that does not send the probes back, one group frame every 3 minutes for a day:
	 * never two connections within 10 minutes, the wait grows to 2 hours */
	start(1000);
	run(10, 1, 1);
	{
		unsigned int last = 0, want = 600, before;

		for (s = 1; s <= 86400; s++) {
			before = rejoins;
			run(1, s % 180 == 0, 1);
			if (rejoins == before)
				continue;
			if (last) {
				assert(s - last >= want);
				want = want * 2 > 7200 ? 7200 : want * 2;
			}
			last = s;
		}
		assert(want == 7200 && rejoins >= 10 && rejoins <= 20);
	}

	/* one real fault, a second one 30 minutes later: repaired without waiting */
	start(1000);
	run(10, 1, 1);
	assert(until_rejoin(200) == 120);
	run(1800, 1, 1);
	assert(until_rejoin(200) == 120);
	assert(g.hold == 600 * HZ);

	/* a second one after 5 minutes: repaired as soon as the brake ends, then the wait is doubled */
	start(1000);
	run(10, 1, 1);
	assert(until_rejoin(200) == 120);
	run(300, 1, 1);
	s = 300 + until_rejoin(1000);
	assert(s >= 600 && s < 600 + LVWR_UPGROUP_PROBE_S);
	assert(g.hold == 1200 * HZ);

	/* between the wait and twice the wait: no delay, but the next wait is doubled */
	start(1000);
	run(10, 1, 1);
	assert(until_rejoin(200) == 120);
	run(900, 1, 1);
	assert(until_rejoin(200) == 120);
	assert(g.hold == 1200 * HZ);

	/* a router that never sends a group frame: one try */
	start(1000);
	assert(until_rejoin(200) > 0);
	probes = 0;
	run(30000, 0, 1);
	assert(rejoins == 1 && !probes);
	/* and the watch is on again from the first group frame */
	run(1, 1, 1);
	assert(until_rejoin(200) == 120);

	/* a new connection starts the count again */
	start(1000);
	run(10, 1, 1);
	run(100, 0, 1);
	assert(probes == 5);
	linked = now;
	probes = 0;
	run(60, 0, 1);
	assert(!probes && !rejoins);

	/* a brake that has ended stays ended after a whole round of the ticks */
	start(1000);
	run(10, 1, 1);
	assert(until_rejoin(200) == 120);
	run(30, 1, 1);
	g.braked = 1;
	g.hold = 600 * HZ;
	g.rejoin = now - 601 * HZ;
	run(1, 0, 1);
	assert(!g.braked);

	puts("uplink group: ok");
	return 0;
}
