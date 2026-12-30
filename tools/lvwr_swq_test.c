/* Host tests of the shared software TX FIFO accounting, quota and priority helpers */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "os/lvwr_swq.h"

#define LEN		128

static struct lvwr_swq_use u;
static struct lvwr_tx_stat st;

static void fill(unsigned int q, unsigned int wcid, int n)
{
	while (n-- > 0)
		lvwr_swq_put(&u, &st, q, wcid);
}

static void clear(void)
{
	memset(&u, 0, sizeof(u));
	memset(&st, 0, sizeof(st));
}

static void test_count(void)
{
	clear();
	fill(0, 1, 10);
	fill(0, 2, 5);
	fill(3, 1, 2);
	assert(u.used[0] == 15 && u.held[0][1] == 10 && u.held[0][2] == 5 && u.used[3] == 2);
	lvwr_swq_take(&u, 0, 1);
	assert(u.used[0] == 14 && u.held[0][1] == 9);
	/* nothing to take: no underflow */
	lvwr_swq_take(&u, 0, 7);
	lvwr_swq_take(&u, 1, 1);
	assert(u.used[0] == 14 && u.used[1] == 0 && u.held[1][1] == 0);
	/* the peak stays */
	assert(st.peak[0] == 15 && st.peak[3] == 2 && st.peak[1] == 0);
	/* out of range: ignored */
	lvwr_swq_put(&u, &st, 4, 1);
	lvwr_swq_put(&u, &st, 0, LVWR_SWQ_IDS);
	lvwr_swq_take(&u, 4, 1);
	assert(u.used[0] == 14);
	assert(!lvwr_swq_over_quota(&u, 4, 1, 0, LEN) && !lvwr_swq_over_quota(&u, 0, LVWR_SWQ_IDS, 0, LEN));
}

/* admit a data frame of the station, as the driver does: quota and reserve, then a free slot */
static int enq(unsigned int q, unsigned int wcid, unsigned int quota)
{
	if (lvwr_swq_over_quota(&u, q, wcid, quota, LEN) || u.used[q] >= LEN)
		return 0;
	lvwr_swq_put(&u, &st, q, wcid);
	return 1;
}

static void test_one_station(void)
{
	int i;

	/* a station alone stops at the reserve, whatever its quota */
	clear();
	for (i = 0; i < LEN; i++)
		enq(0, 1, LVWR_SWQ_QUOTA);
	assert(u.used[0] == LEN - LVWR_SWQ_RESERVE && u.held[0][1] == 112);
	for (i = 0; i < LEN; i++)
		enq(1, 1, LVWR_SWQ_QUOTA_UPLINK);
	assert(u.used[1] == 112);
	/* the first frame of another one gets in */
	assert(enq(0, 2, LVWR_SWQ_QUOTA));
	/* and costs the big one a few slots only, not all those over its quota */
	for (i = 0; i < 5; i++)
		lvwr_swq_take(&u, 0, 1);
	assert(u.held[0][1] == 107 && enq(0, 1, LVWR_SWQ_QUOTA));
	assert(!enq(0, 1, LVWR_SWQ_QUOTA) && u.held[0][1] == 108);
}

static void test_reserve(void)
{
	int i;

	/* 111 in use: a heavy station still gets in; 112: it does not */
	clear();
	fill(0, 1, 111);
	assert(!lvwr_swq_over_quota(&u, 0, 1, LVWR_SWQ_QUOTA, LEN));
	fill(0, 1, 1);
	assert(lvwr_swq_over_quota(&u, 0, 1, LVWR_SWQ_QUOTA, LEN));
	/* other classes have their own reserve */
	assert(!lvwr_swq_over_quota(&u, 2, 1, LVWR_SWQ_QUOTA, LEN));

	/* in the reserve: 7 slots held admitted, 8 refused */
	for (i = 0; i < 8; i++)
		assert(enq(0, 2, LVWR_SWQ_QUOTA));
	assert(!enq(0, 2, LVWR_SWQ_QUOTA) && u.held[0][2] == LVWR_SWQ_FEW);
	/* the rest goes to more small stations, up to the last slot */
	for (i = 0; i < 8; i++)
		assert(enq(0, 3, LVWR_SWQ_QUOTA));
	assert(u.used[0] == LEN && !enq(0, 4, LVWR_SWQ_QUOTA));
}

static void test_several_heavy(void)
{
	unsigned int w;
	int i;

	/* four stations in turn: none passes its quota by much, the reserve stays free */
	clear();
	for (i = 0; i < LEN; i++)
		for (w = 1; w <= 4; w++)
			enq(0, w, LVWR_SWQ_QUOTA);
	assert(u.used[0] == 112);
	for (w = 1; w <= 4; w++)
		assert(u.held[0][w] >= 24 && u.held[0][w] <= LVWR_SWQ_QUOTA);
	assert(enq(0, 5, LVWR_SWQ_QUOTA));
}

static void test_thresholds(void)
{
	/* half of the FIFO in use: not crowded yet */
	clear();
	fill(0, 1, 44);
	fill(0, 2, 20);
	assert(!lvwr_swq_over_quota(&u, 0, 1, LVWR_SWQ_QUOTA, LEN));
	/* one more: the big one is refused, the small one is not */
	fill(0, 2, 1);
	assert(lvwr_swq_over_quota(&u, 0, 1, LVWR_SWQ_QUOTA, LEN));
	assert(!lvwr_swq_over_quota(&u, 0, 2, LVWR_SWQ_QUOTA, LEN));
	/* other classes do not count */
	assert(!lvwr_swq_over_quota(&u, 2, 1, LVWR_SWQ_QUOTA, LEN));

	/* the share shrinks by 4 for each slot of the others: 10 of them leave 72 */
	clear();
	fill(0, 2, 10);
	fill(0, 1, 71);
	assert(!lvwr_swq_over_quota(&u, 0, 1, LVWR_SWQ_QUOTA, LEN));
	fill(0, 1, 1);
	assert(lvwr_swq_over_quota(&u, 0, 1, LVWR_SWQ_QUOTA, LEN));

	/* never below the quota: 31 slots held admitted, 32 refused */
	clear();
	fill(0, 2, 40);
	fill(0, 3, 40);
	fill(0, 1, 31);
	assert(!lvwr_swq_over_quota(&u, 0, 1, LVWR_SWQ_QUOTA, LEN));
	fill(0, 1, 1);
	assert(lvwr_swq_over_quota(&u, 0, 1, LVWR_SWQ_QUOTA, LEN));

	/* the uplink has the larger quota */
	clear();
	fill(0, 2, 20);
	fill(0, 1, 63);
	assert(!lvwr_swq_over_quota(&u, 0, 1, LVWR_SWQ_QUOTA_UPLINK, LEN));
	fill(0, 1, 1);
	assert(lvwr_swq_over_quota(&u, 0, 1, LVWR_SWQ_QUOTA_UPLINK, LEN));

	assert(lvwr_swq_quota(0, 0) == 32 && lvwr_swq_quota(1, 0) == 64 && lvwr_swq_quota(1, 1) == 32);
}

/* the rule before the reserve, for the comparison below */
static int old_over_quota(unsigned int wcid)
{
	return u.used[0] > LEN / 2 && u.held[0][wcid] >= LVWR_SWQ_QUOTA && u.used[0] > u.held[0][wcid];
}

struct sim {
	long light_sent, light_drop, heavy_sent, heavy_drop, idle, run;
};

/* one FIFO, one frame leaves per tick. The heavy station (1) offers 0..3 frames per tick, more
 * than what leaves; the light one (2) offers burst frames every 50 ticks on average, before,
 * between or after those of the heavy one */
static struct sim simulate(int old, int burst)
{
	static unsigned char ring[LEN];
	unsigned int head = 0, tail = 0, seed = 12345;
	struct sim r;
	long run = 0;
	int t, i, k, n, at;

	clear();
	memset(&r, 0, sizeof(r));
	for (t = 0; t < 200000; t++) {
		if (u.used[0]) {
			lvwr_swq_take(&u, 0, ring[head]);
			head = (head + 1) % LEN;
		} else
			r.idle++;
		seed = seed * 1103515245u + 12345u;
		n = (seed >> 16) & 3;
		at = ((seed >> 18) % 50) ? -1 : (int)((seed >> 24) % (n + 1));
		for (i = 0; i <= n; i++) {
			for (k = 0; i == at && k < burst; k++) {
				r.light_sent++;
				if ((old ? old_over_quota(2) : lvwr_swq_over_quota(&u, 0, 2, LVWR_SWQ_QUOTA, LEN)) || u.used[0] >= LEN)
					r.light_drop++;
				else {
					lvwr_swq_put(&u, &st, 0, 2);
					ring[tail] = 2;
					tail = (tail + 1) % LEN;
				}
			}
			if (i == n)
				break;
			r.heavy_sent++;
			if ((old ? old_over_quota(1) : lvwr_swq_over_quota(&u, 0, 1, LVWR_SWQ_QUOTA, LEN)) || u.used[0] >= LEN) {
				r.heavy_drop++;
				if (++run > r.run)
					r.run = run;
			} else {
				lvwr_swq_put(&u, &st, 0, 1);
				ring[tail] = 1;
				tail = (tail + 1) % LEN;
				run = 0;
			}
		}
	}
	return r;
}

static void test_simulation(void)
{
	static const int burst[] = { 1, 4, 8 };
	struct sim o, n;
	int i;

	for (i = 0; i < 3; i++) {
		o = simulate(1, burst[i]);
		n = simulate(0, burst[i]);
		printf("lvwr_swq sim, burst %d: light dropped %ld/%ld old, %ld/%ld new; heavy dropped %ld old, %ld new; "
			"longest run of heavy drops %ld old, %ld new; idle ticks %ld old, %ld new\n",
			burst[i], o.light_drop, o.light_sent, n.light_drop, n.light_sent, o.heavy_drop, n.heavy_drop,
			o.run, n.run, o.idle, n.idle);
		/* a lone frame always gets in; a station with more in the FIFO than LVWR_SWQ_FEW can still
		 * lose some, and one with bursts of 8 is no longer a light one: no gain for it */
		assert(o.light_drop > 0);
		assert(burst[i] > 1 || n.light_drop == 0);
		assert(burst[i] > 4 || n.light_drop * 5 < o.light_drop);
		assert(n.run < o.run);	/* the FIFO never empties here: this says nothing about the throughput */
	}
}

static void test_stats(void)
{
	clear();
	lvwr_swq_count_full(&st, 0, 0);
	lvwr_swq_count_full(&st, 3, 1);
	lvwr_swq_count_full(&st, 4, 1);
	assert(st.full[0] == 1 && st.full[3] == 1 && st.prio == 1 && st.quota[0] == 0);
}

static void test_promote(void)
{
	assert(lvwr_swq_promote(1, 0, 1, 0));
	assert(!lvwr_swq_promote(0, 0, 1, 0));	/* ordinary data */
	assert(!lvwr_swq_promote(1, 1, 1, 0));	/* broadcast, multicast */
	assert(!lvwr_swq_promote(1, 0, 0, 0));	/* no WMM */
	assert(!lvwr_swq_promote(1, 0, 1, 1));	/* asleep */
}

static void test_group_addr(void)
{
	/* uplink: a group DHCP request is promoted, a group ARP is not */
	assert(lvwr_swq_promote(1, lvwr_swq_group_addr(1, 1, 1), 1, 0));
	assert(!lvwr_swq_promote(1, lvwr_swq_group_addr(1, 1, 0), 1, 0));
	/* client entry: no group frame is */
	assert(!lvwr_swq_promote(1, lvwr_swq_group_addr(1, 0, 1), 1, 0));
	assert(!lvwr_swq_promote(1, lvwr_swq_group_addr(1, 0, 0), 1, 0));
	/* unicast is as before on both */
	assert(!lvwr_swq_group_addr(0, 0, 0) && !lvwr_swq_group_addr(0, 1, 1));
}

int main(void)
{
	test_count();
	test_one_station();
	test_reserve();
	test_several_heavy();
	test_thresholds();
	test_simulation();
	test_stats();
	test_promote();
	test_group_addr();
	puts("PASS: lvwr_swq");
	return 0;
}
