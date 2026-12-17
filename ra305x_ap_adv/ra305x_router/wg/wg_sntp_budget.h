/* Time budget of one SNTP attempt (wg/wg_ecos.c sntp_sync), free of eCos headers so that
 * tools/sntp_budget_test.c can include it on the host. The attempt may run on the sched
 * thread, which feeds the watchdog (init/health.c): the servers are tried in turn only while
 * the budget lasts, and the receive timeout of a server never goes past it. Times are in
 * kernel ticks (CYGNUM_HAL_RTC_DENOMINATOR = 100 per second on this SoC). */
#ifndef WG_SNTP_BUDGET_H
#define WG_SNTP_BUDGET_H

#define WG_SNTP_TICKS_PER_S	100L
#define WG_SNTP_BUDGET_TICKS	(6 * WG_SNTP_TICKS_PER_S)	/* whole attempt */
#define WG_SNTP_ASK_MAX_TICKS	(3 * WG_SNTP_TICKS_PER_S)	/* one server, as before */

/* ticks left of the budget; 0 when used up. The ticks are 32 bit counters that may wrap:
 * the difference is taken unsigned (modulo 2^32), which is well defined in C */
static inline long wg_sntp_left(unsigned long start, unsigned long now, long budget)
{
	unsigned long used = (now - start) & 0xFFFFFFFFUL;
	return used >= (unsigned long)budget ? 0 : budget - (long)used;
}

/* receive timeout for one server given the ticks left: 0 = do not ask (budget used up);
 * otherwise 1 = timeout set in *sec / *usec, never above WG_SNTP_ASK_MAX_TICKS */
static inline int wg_sntp_rcv_timeout(long left, long *sec, long *usec)
{
	if (left <= 0)
		return 0;
	if (left > WG_SNTP_ASK_MAX_TICKS)
		left = WG_SNTP_ASK_MAX_TICKS;
	*sec = left / WG_SNTP_TICKS_PER_S;
	*usec = (left % WG_SNTP_TICKS_PER_S) * (1000000L / WG_SNTP_TICKS_PER_S);
	return 1;
}

#endif
