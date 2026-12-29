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

static void test_full_fifo_of_one(void)
{
	int i;

	/* a station alone fills all the slots */
	clear();
	for (i = 0; i < LEN; i++) {
		assert(!lvwr_swq_over_quota(&u, 0, 1, LVWR_SWQ_QUOTA, LEN));
		lvwr_swq_put(&u, &st, 0, 1);
	}
	assert(u.used[0] == LEN && u.held[0][1] == LEN && st.peak[0] == LEN);
}

static void test_thresholds(void)
{
	/* half of the FIFO in use: not crowded yet */
	clear();
	fill(0, 1, 63);
	fill(0, 2, 1);
	assert(!lvwr_swq_over_quota(&u, 0, 1, LVWR_SWQ_QUOTA, LEN));
	/* one more: the big one is refused, the small one is not */
	fill(0, 2, 1);
	assert(lvwr_swq_over_quota(&u, 0, 1, LVWR_SWQ_QUOTA, LEN));
	assert(!lvwr_swq_over_quota(&u, 0, 2, LVWR_SWQ_QUOTA, LEN));
	/* other classes do not count */
	assert(!lvwr_swq_over_quota(&u, 2, 1, LVWR_SWQ_QUOTA, LEN));

	/* 31 slots held: admitted; 32: refused */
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
	test_full_fifo_of_one();
	test_thresholds();
	test_stats();
	test_promote();
	test_group_addr();
	puts("PASS: lvwr_swq");
	return 0;
}
