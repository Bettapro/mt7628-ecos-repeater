/* Host test for the event flows of init/health.c: health_wrong_psk (per-MAC limit, global cap,
 * flush of held-back counts) and health_clients (joined, left, seen briefly). The functions are
 * cut from the source by tools/test_wifi_ui.py and pasted at EVENTS (event table and amend) and
 * IMPLEMENTATION; the kernel, driver and DHCP calls are stubs. EV_TEXT_MAX is passed with -D and
 * EV_MAX is defined from the source. */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* EVENTS */

#define WIFI_UI_MAX_CLIENTS	8
struct wifi_ui_client {
	unsigned char mac[6];
	signed char rssi;
	unsigned int connected;
};

static unsigned long clock_s;
static int led_clients;
static int diag_calls;
static char diag_last[200];
static struct wifi_ui_client stub_cl[WIFI_UI_MAX_CLIENTS];
static int stub_ncl;
static unsigned char psk_q[16][6];
static int psk_n, psk_pos;

static unsigned long uptime_s(void) { return clock_s; }
static void cyg_scheduler_lock(void) { }
static void cyg_scheduler_unlock(void) { }

static void diag_printf(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(diag_last, sizeof(diag_last), fmt, ap);
	va_end(ap);
	diag_calls++;
}

/* same storage as health_event() */
static void health_event(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(ev_tab[ev_next].text, sizeof(ev_tab[ev_next].text), fmt, ap);
	va_end(ap);
	ev_next = (ev_next + 1) % EV_MAX;
	if (ev_count < EV_MAX)
		ev_count++;
}

static int dhcp_snoop_lookup(const unsigned char *mac, unsigned int *ip, char *name, int len)
{
	(void)mac; (void)ip; (void)len;
	name[0] = 0;
	return 0;
}

static int wifi_ui_get_clients(void *dev, struct wifi_ui_client *out, int max)
{
	int i;

	(void)dev;
	for (i = 0; i < stub_ncl && i < max; i++)
		out[i] = stub_cl[i];
	return i;
}

static int wpa_fail_take(unsigned char *mac, int *bss)
{
	if (psk_pos >= psk_n)
		return 0;
	memcpy(mac, psk_q[psk_pos++], 6);
	*bss = 0;
	return 1;
}

/* IMPLEMENTATION */

static const char *last_ev(void)
{
	return ev_tab[(ev_next - 1 + EV_MAX) % EV_MAX].text;
}

static void psk_round(unsigned long t, int n, const unsigned char (*macs)[6])
{
	int i;

	clock_s = t;
	for (i = 0; i < n; i++)
		memcpy(psk_q[i], macs[i], 6);
	psk_n = n;
	psk_pos = 0;
	health_wrong_psk();
}

static void client_round(unsigned long t, int n, const unsigned char *last_byte, unsigned int connected)
{
	int i;

	clock_s = t;
	stub_ncl = n;
	for (i = 0; i < n; i++) {
		memset(&stub_cl[i], 0, sizeof stub_cl[i]);
		memset(stub_cl[i].mac, 0xcc, 5);
		stub_cl[i].mac[5] = last_byte[i];
		stub_cl[i].rssi = -60;
		stub_cl[i].connected = connected;
	}
	health_clients((void *)1);
}

int main(void)
{
	unsigned char m[4][6];
	unsigned char one[1][6];
	unsigned char b;
	int i, before;

	for (i = 0; i < 4; i++) {
		memset(m[i], 0xaa, 5);
		m[i][5] = (unsigned char)i;
	}

	/* global cap: 3 devices get an event, the 4th only the serial line, and its own window is
	 * not used up, so it is reported once the cap window is over */
	psk_round(1000, 4, (const unsigned char (*)[6])m);
	assert(ev_count == WPSK_GLOBAL_MAX);
	assert(strstr(diag_last, "aa:aa:aa:aa:aa:03") && strstr(diag_last, "too many devices"));
	before = ev_count;
	memcpy(one[0], m[3], 6);
	psk_round(1100, 1, (const unsigned char (*)[6])one);
	assert(ev_count == before);
	psk_round(1000 + WPSK_GLOBAL_S, 1, (const unsigned char (*)[6])one);
	assert(ev_count == before + 1 && strstr(last_ev(), "aa:aa:aa:aa:aa:03") && !strstr(last_ev(), "more"));

	/* flush: held-back reports of a device that stopped come out as "(+N more)" after the quiet
	 * time, and the device is then quiet again for another period */
	memset(one[0], 0xbb, 6);
	psk_round(2000, 1, (const unsigned char (*)[6])one);
	assert(strstr(last_ev(), "bb:bb:bb:bb:bb:bb") && !strstr(last_ev(), "more"));
	for (i = 1; i <= 5; i++)
		psk_round(2000 + i * 10, 1, (const unsigned char (*)[6])one);
	before = ev_count;
	psk_round(2000 + WPSK_QUIET_S - 1, 0, NULL);
	assert(ev_count == before);
	psk_round(2000 + WPSK_QUIET_S, 0, NULL);
	assert(ev_count == before + 1 && strstr(last_ev(), "bb:bb:bb:bb:bb:bb (+5 more)"));
	psk_round(2000 + WPSK_QUIET_S + 1, 1, (const unsigned char (*)[6])one);
	assert(ev_count == before + 1);	/* quiet again: no full event right after the count */
	psk_round(2000 + WPSK_QUIET_S + 2, 0, NULL);
	assert(ev_count == before + 1);	/* the held report is counted again, not flushed early */

	/* clients: joined, then gone in the next round = one "seen briefly" line */
	b = 1;
	client_round(5000, 0, NULL, 0);
	before = ev_count;
	client_round(5030, 1, &b, 5);
	assert(ev_count == before + 1 && strstr(last_ev(), "Client joined: ") && strstr(last_ev(), "cc:cc:cc:cc:cc:01"));
	client_round(5060, 0, NULL, 0);
	assert(ev_count == before + 1 && !strncmp(last_ev(), "Client seen briefly: ", 21) && strstr(last_ev(), "cc:cc:cc:cc:cc:01"));
	/* a client seen in two rounds in a row gets "joined" and later a normal "left" */
	b = 2;
	client_round(5090, 1, &b, 5);
	client_round(5120, 1, &b, 35);
	before = ev_count;
	client_round(5150, 0, NULL, 0);
	assert(ev_count == before + 1 && !strncmp(last_ev(), "Client left: ", 13) && strstr(last_ev(), "cc:cc:cc:cc:cc:02"));
	/* re-association inside a round: "left" and "joined", and gone next round: seen briefly */
	b = 3;
	client_round(5180, 1, &b, 5);
	client_round(5210, 1, &b, 100);	/* still there */
	client_round(5240, 1, &b, 2);	/* flushed and back within the round */
	assert(strstr(last_ev(), "Client joined: "));
	client_round(5270, 0, NULL, 0);
	assert(!strncmp(last_ev(), "Client seen briefly: ", 21) && strstr(last_ev(), "cc:cc:cc:cc:cc:03"));
	puts("PASS: health event flows");
	return 0;
}
