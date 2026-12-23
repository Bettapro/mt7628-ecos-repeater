/* The time server setting (include/time_server.h) and the order the servers are asked (wg/wg_ecos.c) */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <time_server.h>

#define CFG_SYS_NTPSRV 1
#define WD_SCHED 0
#define WG_SNTP_BUDGET_TICKS 600
typedef unsigned long long cyg_tick_count_t;

static cyg_tick_count_t now;
static const char *setting = "", *answering = "";
static char asked[256];
static int fed;

static cyg_tick_count_t cyg_current_time(void) { return now; }
static long wg_sntp_left(unsigned long start, unsigned long t, unsigned long budget) { return (long)budget - (long)(t - start); }
static void wd_alive(int who) { (void)who; fed++; }
static int CFG_get_strn(int id, char *val, int sz) { (void)id; snprintf(val, sz, "%s", setting); return 0; }
#define diag_printf printf
static int sntp_ask(const char *server, const char **why, cyg_tick_count_t start)
{
	(void)start;
	*why = "no answer";
	strcat(strcat(asked, server), " ");
	now += 900;	/* a dead server: longer than the whole budget of an attempt */
	return strcmp(server, answering) ? -1 : 0;
}

/* IMPLEMENTATION */

static int sync_with(const char *own, const char *up)
{
	setting = own; answering = up; asked[0] = 0; fed = 0;
	return sntp_sync(1);
}

int main(void)
{
	static const char *const good[] = { "", "ntp.example.org", "a", "10.0.0.1", "time-1.lan", "1.pool.ntp.org" };
	static const char *const bad[] = { "a b", "-a", "a-", "a..b", ".a", "a.", "a-.b", "a.-b", "10.0.0", "010.0.0.1", "256.1.1.1", "1234",
		"host:123", "http://x", "a_b", "x;y", "abcdefghijabcdefghijabcdefghijabcdefghijabcdefghijabcdefghij.abc" };
	unsigned i;

	for (i = 0; i < sizeof good / sizeof good[0]; i++)
		assert(time_server_ok(good[i]));
	for (i = 0; i < sizeof bad / sizeof bad[0]; i++)
		assert(!time_server_ok(bad[i]));
	/* empty: the built-in servers only */
	assert(!sync_with("", "pool.ntp.org") && !strcmp(asked, "pool.ntp.org ") && fed == 1);
	/* the configured server first, and alone when it answers */
	assert(!sync_with("10.0.0.1", "10.0.0.1") && !strcmp(asked, "10.0.0.1 "));
	/* dead: the built-in ones still get their attempt */
	assert(!sync_with("10.0.0.1", "pool.ntp.org") && !strcmp(asked, "10.0.0.1 pool.ntp.org ") && fed == 2);
	assert(sync_with("10.0.0.1", "") && !strcmp(asked, "10.0.0.1 pool.ntp.org ") && fed == 2);
	puts("PASS time server: validation, asked first, built-in ones as a fallback");
	return 0;
}
