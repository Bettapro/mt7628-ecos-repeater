/* Host test for the event text size and the "Wrong Wi-Fi password" rate limit (init/health.c).
 * health_client_event and the Wrong Wi-Fi password limiter (WPSK_QUIET_S to health_wrong_psk) are cut from the source by tools/test_wifi_ui.py and
 * pasted at IMPLEMENTATION; EV_TEXT_MAX and WPSK_QUIET_S are passed with -D from the source. */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static char last_event[EV_TEXT_MAX];

/* same bounded formatting as health_event() */
static void health_event(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(last_event, sizeof(last_event), fmt, ap);
	va_end(ap);
}

static int dhcp_snoop_lookup(const unsigned char *mac, unsigned int *ip, char *name, int len)
{
	(void)mac;
	(void)ip;
	snprintf(name, len, "%s", "0123456789abcdef0123456789abcdef");	/* 32 characters: the longest name */
	return 0;
}

/* IMPLEMENTATION */

int main(void)
{
	static const unsigned char mac[6] = { 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff };
	static const unsigned char mac2[6] = { 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0x01 };
	struct wpsk_ent tab[WPSK_TAB];
	unsigned int report = 99;
	unsigned char m[6];
	int i;

	/* an event with the longest name and signal is not cut: it still ends with "dBm)" */
	health_client_event("joined", mac, -100);
	assert(strlen(last_event) < EV_TEXT_MAX - 1);
	assert(!strcmp(last_event + strlen(last_event) - 4, "dBm)"));
	assert(strstr(last_event, "0123456789abcdef0123456789abcdef aa:bb:cc:dd:ee:ff (-100 dBm)"));
	health_client_event("left", mac, 0);
	assert(!strcmp(last_event + strlen(last_event) - 17, "aa:bb:cc:dd:ee:ff"));

	memset(tab, 0, sizeof tab);
	/* first report of a MAC at once, none held back */
	assert(health_wpsk_allow(tab, WPSK_TAB, mac, 1000, &report) && report == 0);
	/* the following ones in the quiet time are only counted */
	assert(!health_wpsk_allow(tab, WPSK_TAB, mac, 1000, &report));
	assert(!health_wpsk_allow(tab, WPSK_TAB, mac, 1030, &report));
	assert(!health_wpsk_allow(tab, WPSK_TAB, mac, 1299, &report));
	/* another MAC is not silenced by the first one */
	assert(health_wpsk_allow(tab, WPSK_TAB, mac2, 1100, &report) && report == 0);
	assert(!health_wpsk_allow(tab, WPSK_TAB, mac2, 1101, &report));
	/* after the quiet time the next report of the MAC goes out with its own count */
	assert(health_wpsk_allow(tab, WPSK_TAB, mac, 1300, &report) && report == 3);
	assert(!health_wpsk_allow(tab, WPSK_TAB, mac, 1301, &report));
	assert(health_wpsk_allow(tab, WPSK_TAB, mac2, 1400, &report) && report == 1);
	assert(health_wpsk_allow(tab, WPSK_TAB, mac, 1601, &report) && report == 1);
	/* nothing held back: the next event has no count */
	assert(health_wpsk_allow(tab, WPSK_TAB, mac, 2000, &report) && report == 0);

	/* full table: more MACs than entries, the one untouched for the longest time goes */
	memset(tab, 0, sizeof tab);
	memcpy(m, mac, 6);
	for (i = 0; i < WPSK_TAB; i++) {
		m[5] = (unsigned char)i;
		assert(health_wpsk_allow(tab, WPSK_TAB, m, 5000 + i, &report) && report == 0);
	}
	m[5] = 0;	/* the oldest, still in the quiet time: touched again */
	assert(!health_wpsk_allow(tab, WPSK_TAB, m, 5100, &report));
	m[5] = 100;	/* a new MAC: replaces entry 1, now the oldest */
	assert(health_wpsk_allow(tab, WPSK_TAB, m, 5101, &report) && report == 0);
	m[5] = 0;	/* entry 0 was kept: still quiet */
	assert(!health_wpsk_allow(tab, WPSK_TAB, m, 5102, &report));
	m[5] = 1;	/* entry 1 was replaced: it is a new device again, reported at once */
	assert(health_wpsk_allow(tab, WPSK_TAB, m, 5103, &report) && report == 0);

	/* B2: the count of a device that stopped retrying is flushed once the quiet period is over */
	memset(tab, 0, sizeof tab);
	assert(health_wpsk_allow(tab, WPSK_TAB, mac, 1000, &report) && report == 0);
	for (i = 0; i < 19; i++)
		assert(!health_wpsk_allow(tab, WPSK_TAB, mac, 1001 + i, &report));
	assert(!health_wpsk_flush(tab, WPSK_TAB, 1100, m, &report));	/* still quiet */
	assert(!health_wpsk_flush(tab, WPSK_TAB, 1299, m, &report));
	assert(health_wpsk_flush(tab, WPSK_TAB, 1300, m, &report) && report == 19 && !memcmp(m, mac, 6));
	assert(!health_wpsk_flush(tab, WPSK_TAB, 1301, m, &report));	/* nothing is reported twice */
	/* nothing held back: nothing to flush */
	assert(health_wpsk_allow(tab, WPSK_TAB, mac2, 1400, &report) && report == 0);
	assert(!health_wpsk_flush(tab, WPSK_TAB, 5000, m, &report));
	/* a new report after the flush starts from zero */
	assert(health_wpsk_allow(tab, WPSK_TAB, mac, 5000, &report) && report == 0);

	/* B3: at most WPSK_GLOBAL_MAX events per WPSK_GLOBAL_S seconds, the window restarts after it */
	{
		struct wpsk_glob g;

		memset(&g, 0, sizeof g);
		for (i = 0; i < WPSK_GLOBAL_MAX; i++)
			assert(health_wpsk_global(&g, 100 + i, 1));
		assert(!health_wpsk_global(&g, 150, 1));
		assert(!health_wpsk_global(&g, 100 + WPSK_GLOBAL_S - 1, 0));
		assert(health_wpsk_global(&g, 100 + WPSK_GLOBAL_S, 0));	/* asking does not take a slot */
		assert(health_wpsk_global(&g, 100 + WPSK_GLOBAL_S, 1));
		assert(health_wpsk_global(&g, 100 + WPSK_GLOBAL_S + 1, 1));
		assert(health_wpsk_global(&g, 100 + WPSK_GLOBAL_S + 2, 1));
		assert(!health_wpsk_global(&g, 100 + WPSK_GLOBAL_S + 3, 1));
	}
	puts("PASS: event text size and Wrong Wi-Fi password rate limit");
	return 0;
}
