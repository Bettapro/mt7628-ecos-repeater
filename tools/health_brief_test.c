/* Host test for health_event_amend (init/health.c): the "joined" line of a client that left again
 * within a round or two is rewritten to "seen briefly" instead of adding a "left" line. The event
 * table definitions and the function are cut from the source by tools/test_wifi_ui.py and pasted
 * at IMPLEMENTATION; EV_TEXT_MAX is passed with -D from the source. The event functions
 * ("Started" first) and health_clock are pasted at STARTED, health_client_brief (the text of the
 * "seen briefly" line) at BRIEF. */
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
static const char *lease_name = "";
static int dhcp_snoop_lookup(const unsigned char *mac, unsigned int *ip, char *name, int len)
{
	(void)mac; (void)ip;
	snprintf(name, len, "%s", lease_name);
	return 1;
}

/* STARTED */

/* BRIEF */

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

/* the line written for a client that had a "joined" line, and the same without one */
static void brief(const char *name, int network, unsigned long secs, const char *why, const char *want)
{
	static const unsigned char mac[6] = { 0x34, 0x17, 0x36, 0x34, 0x38, 0xaa };

	lease_name = name;
	started_reset();
	health_event("Client joined: %s%s34:17:36:34:38:aa (-60 dBm)", name, name[0] ? " " : "");
	health_client_brief(mac, network, secs, why);
	assert(ev_count == 2 && !strcmp(oldest(1)->text, want));	/* "Started", then the rewritten line */
	started_reset();
	health_client_brief(mac, network, secs, why);
	assert(ev_count == 2 && !strcmp(oldest(1)->text, want));
}

static void test_brief(void)
{
	const char *longest = "abcdefghijklmnopqrstuvwxyz012345";
	char want[200];

	brief("phone", 1, 18, "deauth by client", "Client seen briefly: phone 34:17:36:34:38:aa (network 1, 18 s, deauth by client)");
	brief("phone", 1, 18, "deauth by repeater", "Client seen briefly: phone 34:17:36:34:38:aa (network 1, 18 s, deauth by repeater)");
	brief("", 3, 7, "disassoc by client", "Client seen briefly: 34:17:36:34:38:aa (network 3, 7 s, disassoc by client)");
	brief("", 3, 7, "disassoc by repeater", "Client seen briefly: 34:17:36:34:38:aa (network 3, 7 s, disassoc by repeater)");
	brief("phone", 0, 29, "timeout", "Client seen briefly: phone 34:17:36:34:38:aa (29 s, timeout)");
	/* the longest line holds a 32-character name whole */
	snprintf(want, sizeof(want), "Client seen briefly: %s 34:17:36:34:38:aa (network 8, 34 s, disassoc by repeater)", longest);
	assert(strlen(want) == HEALTH_EVENT_TEXT_MAX - 1);
	brief(longest, 8, 34, "disassoc by repeater", want);
	/* longer than that: the name is shortened, the MAC and the suffix stay whole */
	snprintf(want, sizeof(want), "Client seen briefly: %.31s 34:17:36:34:38:aa (network 8, 100 s, disassoc by repeater)", longest);
	assert(strlen(want) == HEALTH_EVENT_TEXT_MAX - 1);
	brief(longest, 8, 100, "disassoc by repeater", want);
	snprintf(want, sizeof(want), "Client seen briefly: %.24s 34:17:36:34:38:aa (network 8, 4294967295 s, disassoc by repeater)", longest);
	assert(strlen(want) == HEALTH_EVENT_TEXT_MAX - 1);
	brief(longest, 8, 4294967295UL, "disassoc by repeater", want);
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
	test_brief();
	/* after a crash the "Started" event carries the registers and still fits */
	ev_count = ev_next = ev_started = 0;
	crashed = 1;
	health_started();
	assert(!strcmp(oldest(0)->text, "Started (power_on), crash 31: pc 80001234 ra 80005678 cause 10000010 addr fffffffc"));
	puts("PASS: \"Started\" is the first event, dated at the start");
	return 0;
}
