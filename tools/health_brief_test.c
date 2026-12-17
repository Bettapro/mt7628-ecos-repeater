/* Host test for health_event_amend (init/health.c): the "joined" line of a client that left again
 * within a round or two is rewritten to "seen briefly" instead of adding a "left" line. The event
 * table definitions and the function are cut from the source by tools/test_wifi_ui.py and pasted
 * at IMPLEMENTATION; EV_TEXT_MAX is passed with -D from the source. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

/* IMPLEMENTATION */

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
	return 0;
}
