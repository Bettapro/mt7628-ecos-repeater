/* Host test for health_event_amend (init/health.c): the "joined" line of a client that left again
 * within a round or two is rewritten to "seen briefly" instead of adding a "left" line. The event
 * table definitions and the function are cut from the source by tools/test_wifi_ui.py and pasted
 * at IMPLEMENTATION; EV_TEXT_MAX is passed with -D from the source. The event functions
 * ("Started" first) and health_clock are pasted at STARTED. */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* IMPLEMENTATION */

static unsigned long test_up, test_unix;	/* uptime; UTC (0: clock unknown) */
static unsigned long uptime_s(void) { return test_up; }
static unsigned long wg_ecos_unix_time(int sync) { (void)sync; return test_unix; }
static int restart_reason_last(int *detail) { (void)detail; return 0; }
static const char *restart_reason_text(int reason) { (void)reason; return "power_on"; }
struct restart_crash { unsigned int except, pc, ra, cause, badvaddr; };
static int crashed;
static int restart_crash_last(struct restart_crash *c)
{
	struct restart_crash test = { 31, 0x80001234U, 0x80005678U, 0x10000010U, 0xfffffffcU };

	*c = test;
	return crashed;
}
static void logbuf_set_clock(long base) { (void)base; }
static int sched_tz(void) { return 0; }
static void cyg_scheduler_lock(void) {}
static void cyg_scheduler_unlock(void) {}
static int diag_printf(const char *fmt, ...) { (void)fmt; return 0; }

/* STARTED */

static void started_reset(void)
{
	memset(ev_tab, 0, sizeof ev_tab);
	ev_next = ev_count = ev_started = 0;
}

/* i-th event from the oldest */
static struct health_event *oldest(int i)
{
	return &ev_tab[(ev_next - ev_count + i + EV_MAX) % EV_MAX];
}

static void test_started(void)
{
	/* a client joins before the first health round, without a clock */
	started_reset();
	test_up = 7;
	test_unix = 0;
	health_event("Client joined: %s", "a");
	health_event("Client joined: %s", "b");
	health_started();	/* the first round: nothing more to record */
	assert(ev_count == 3);
	assert(!strcmp(oldest(0)->text, "Started (power_on)") && oldest(0)->up == 0 && oldest(0)->when == 0);
	assert(!strcmp(oldest(1)->text, "Client joined: a") && oldest(1)->up == 7);
	/* the clock arrives: each event gets the time of its uptime */
	test_up = 40;
	test_unix = 100040;
	health_clock();
	assert(oldest(0)->when == 100000 && oldest(1)->when == 100007);
	assert(ev_count == 4 && !strcmp(oldest(3)->text, "Clock synchronized"));
	/* clock already known when "Started" is recorded: the time of the start, not of now */
	started_reset();
	test_up = 12;
	test_unix = 200012;
	health_started();
	health_started();
	assert(ev_count == 1 && oldest(0)->when == 200000);
}

static void add(const char *text)
{
	snprintf(ev_tab[ev_next].text, sizeof(ev_tab[ev_next].text), "%s", text);
	ev_next = (ev_next + 1) % EV_MAX;
	if (ev_count < EV_MAX)
		ev_count++;
}

int main(void)
{
	const char *key = "aa:bb:cc:dd:ee:ff";

	add("Client joined: phone aa:bb:cc:dd:ee:ff (-60 dBm)");
	add("Client joined: other 11:22:33:44:55:66 (-50 dBm)");
	add("Client left: other 11:22:33:44:55:66");
	assert(health_event_amend(ev_tab, ev_count, ev_next, "Client joined: ", key, "Client seen briefly: phone aa:bb:cc:dd:ee:ff"));
	assert(!strcmp(ev_tab[0].text, "Client seen briefly: phone aa:bb:cc:dd:ee:ff"));
	assert(!strcmp(ev_tab[1].text, "Client joined: other 11:22:33:44:55:66 (-50 dBm)"));	/* others untouched */
	/* already rewritten: no second match; another MAC is not touched */
	assert(!health_event_amend(ev_tab, ev_count, ev_next, "Client joined: ", key, "x"));
	assert(!health_event_amend(ev_tab, ev_count, ev_next, "Client joined: ", "aa:bb:cc:dd:ee:00", "x"));
	/* only a "joined" line matches, not a "left" line of the same MAC */
	add("Client left: aa:bb:cc:dd:ee:ff");
	assert(!health_event_amend(ev_tab, ev_count, ev_next, "Client joined: ", key, "x"));
	/* the newest matching line wins, also across the wrap of the table */
	{
		int i;
		for (i = 0; i < EV_MAX; i++)
			add("Client joined: n 01:01:01:01:01:01");
		add("Client joined: a aa:bb:cc:dd:ee:ff (-70 dBm)");
		assert(health_event_amend(ev_tab, ev_count, ev_next, "Client joined: ", key, "Client seen briefly: a aa:bb:cc:dd:ee:ff"));
		assert(!strcmp(ev_tab[(ev_next - 1 + EV_MAX) % EV_MAX].text, "Client seen briefly: a aa:bb:cc:dd:ee:ff"));
	}
	puts("PASS: seen briefly amends the joined event");
	test_started();
	/* after a crash the "Started" event carries the registers and still fits */
	ev_count = ev_next = ev_started = 0;
	crashed = 1;
	health_started();
	assert(!strcmp(oldest(0)->text, "Started (power_on), crash 31: pc 80001234 ra 80005678 cause 10000010 addr fffffffc"));
	puts("PASS: \"Started\" is the first event, dated at the start");
	return 0;
}
