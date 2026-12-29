/*
 * Host test of init/client_watch.c: the ring filled by the driver hook (full ring, order, counted
 * loss, wrap-around), the refusal limiter and the comparison of the client list that gives the
 * joined / left / refused lines. Built by tools/test_wifi_ui.py with
 * -DCLIENT_WATCH_HOST_TEST -I<router>/include.
 */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "../ra305x_ap_adv/ra305x_router/include/wifi_clients.h"

/* ---- stubs of the router and driver functions ---- */
static char ev[64][120];
static int nev;
static unsigned char brief_mac[6];
static int nbrief;
static int brief_net;
static unsigned long brief_secs;
static char brief_why[32];
static const char *stub_name = "";
static struct wifi_ui_client stub_cl[WIFI_UI_MAX_CLIENTS];
static int stub_n;

void health_event(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(ev[nev < 64 ? nev : 63], sizeof(ev[0]), fmt, ap);
	va_end(ap);
	nev++;
}
void health_client_seen_briefly(const unsigned char *mac, int network, unsigned long secs, const char *why)
{
	memcpy(brief_mac, mac, 6);
	brief_net = network;
	brief_secs = secs;
	snprintf(brief_why, sizeof(brief_why), "%s", why ? why : "");
	nbrief++;
}
void *health_wifi_dev(void) { return (void *)1; }
static unsigned char forgot_mac[6];
static int nforgot;
void wpa_fail_forget(const unsigned char *mac) { memcpy(forgot_mac, mac, 6); nforgot++; }
int wifi_ui_get_clients(void *dev, struct wifi_ui_client *out, int max)
{
	(void)dev;
	memcpy(out, stub_cl, sizeof(stub_cl[0]) * stub_n);
	return stub_n < max ? stub_n : max;
}
int dhcp_snoop_lookup(const unsigned char *mac, unsigned int *ip, char *name, int len)
{
	(void)mac; (void)ip;
	snprintf(name, len, "%s", stub_name);
	return 1;
}

#include "../ra305x_ap_adv/ra305x_router/init/client_watch.c"

#define F_JOIN		0x0200
#define F_DISASSOC	0x0201
#define F_DEAUTH	0x0202
#define F_AGEOUT	0x0203
#define F_REFUSE	0x0215
#define F_CLIENT	0x00010000	/* LVWR_EVENT_BY_CLIENT: the client sent the frame */
#define F_OTHER		0x0209	/* IW_MIC_ERROR_EVENT_FLAG */

static unsigned char M(int n)
{
	return (unsigned char)n;
}
static void mac(unsigned char *m, int n)
{
	memset(m, 0xaa, 5);
	m[5] = M(n);
}
static void hook(unsigned int flag, int n, int bss, unsigned int now)
{
	unsigned char m[6];

	mac(m, n);
	cw_queue(flag, m, bss, now);
}
static void set_list(int count, const int *ids, unsigned int connected)
{
	int i;

	stub_n = count;
	memset(stub_cl, 0, sizeof(stub_cl));
	for (i = 0; i < count; i++) {
		mac(stub_cl[i].mac, ids[i]);
		stub_cl[i].rssi = -55;
		stub_cl[i].connected = connected;
	}
}
/* what the thread does for one wake-up */
static void step(unsigned long now)
{
	cw_step(now);
}
static int ring_count(void)
{
	return (unsigned char)(cw_head - cw_tail);
}

int main(void)
{
	struct cw_evt e;
	int i, k, ids[40];
	unsigned char m[6];

	/* ---- ring: filter, order, full, loss counted, wrap-around ---- */
	hook(F_OTHER, 1, 0, 0);
	cw_queue(F_JOIN, NULL, 0, 0);
	assert(ring_count() == 0 && cw_dropped == 0);
	for (i = 1; i <= 16; i++)
		hook(F_JOIN, i, 0, 100 + i);
	assert(ring_count() == 16 && cw_dropped == 0);
	hook(F_JOIN, 17, 0, 200);
	assert(ring_count() == 16 && cw_dropped == 1);
	for (i = 1; i <= 16; i++) {
		assert(cw_pop(&e) && e.kind == CW_JOIN && e.mac[5] == i && e.tick == (unsigned)(100 + i));
	}
	assert(!cw_pop(&e));
	/* free-running indexes cross 255 several times */
	for (k = 0; k < 700; k++) {
		hook(F_JOIN, k % 7, 0, k);
		hook(F_AGEOUT, k % 7, 0, k);
		assert(cw_pop(&e) && e.kind == CW_JOIN && e.mac[5] == k % 7);
		assert(cw_pop(&e) && e.kind == CW_LEAVE_AGEOUT && e.mac[5] == k % 7);
	}
	assert(ring_count() == 0 && cw_dropped == 1);
	/* the same kind twice in a row for a MAC is queued once; join, leave, join keeps all three */
	hook(F_DEAUTH, 3, 0, 0);
	hook(F_DEAUTH, 3, 0, 0);
	assert(ring_count() == 1);
	hook(F_JOIN, 3, 0, 0);
	hook(F_DEAUTH, 3, 0, 0);
	hook(F_JOIN, 3, 0, 0);
	assert(ring_count() == 4);
	while (cw_pop(&e))
		;
	/* who closed is kept apart from the kind; a repeated leave keeps the first one */
	hook(F_DEAUTH | F_CLIENT, 3, 0, 0);
	hook(F_DEAUTH | F_CLIENT, 3, 0, 0);
	hook(F_DEAUTH, 3, 0, 0);
	hook(F_DISASSOC, 4, 0, 0);
	hook(F_DISASSOC | F_CLIENT, 4, 0, 0);
	assert(ring_count() == 2);
	assert(cw_pop(&e) && e.kind == CW_LEAVE_DEAUTH && e.by_client == 1);
	assert(cw_pop(&e) && e.kind == CW_LEAVE_DISASSOC && e.by_client == 0);
	/* bss: known value kept, bad value becomes 0xFF */
	hook(F_REFUSE, 9, 2, 5000);
	hook(F_JOIN, 9, -1, 5000);
	assert(cw_pop(&e) && e.kind == CW_REFUSED && e.bss == 2);
	assert(cw_pop(&e) && e.bss == 0xFF);
	/* the hook takes no lock beyond its own critical section */
	assert(cw_host_lock == 0);

	/* ---- refusal limiter: one per MAC every 10 s (1000 ticks) ---- */
	memset(cw_ref_tab, 0, sizeof(cw_ref_tab));
	for (k = 0; k < 10; k++) {
		hook(F_REFUSE, 40, 0, 100000 + k * 100);	/* 1 s of retries, the thread keeps up */
		if (k == 5)
			assert(cw_pop(&e) && ring_count() == 0);
	}
	assert(ring_count() == 0);
	hook(F_REFUSE, 40, 0, 100000 + 999);
	assert(ring_count() == 0);	/* the thread already took it: the limiter holds this one back */
	hook(F_REFUSE, 40, 0, 100000 + 1000);
	assert(ring_count() == 1);
	hook(F_REFUSE, 41, 0, 100000 + 1000);	/* another MAC is not held back */
	assert(ring_count() == 2);
	hook(F_REFUSE, 40, 0, 100000 + 1500);
	assert(ring_count() == 2);
	while (cw_pop(&e))
		;
	/* more MACs than table entries: the oldest entry is replaced, nothing breaks */
	for (i = 0; i < 12; i++)
		hook(F_REFUSE, 50 + i, 0, 200000 + i);
	assert(ring_count() == 12);
	while (cw_pop(&e))
		;

	/* ---- events to lines; the list is only read to settle a join and to reconcile ---- */
	cw_inited = 0;
	cw_dropped = 0; cw_dropped_seen = 0; cw_dropped_recon = 0; cw_drop_used = 0;
	cw_need_recon = 0; cw_recon_logged = 0;
	memset(cw_cache, 0, sizeof(cw_cache));
	memset(cw_pend_tab, 0, sizeof(cw_pend_tab));
	nev = 0;
	ids[0] = 1; ids[1] = 2;
	set_list(2, ids, 4000);
	step(1000);			/* first step: the clients already there are not reported */
	assert(nev == 0 && cw_cache_find((mac(m, 1), m)) >= 0 && cw_cache_find((mac(m, 2), m)) >= 0);
	assert(cw_wait_ticks(1000) == 30000);	/* nothing to settle: next wake-up is the 5 minute reconciliation */
	cw_next_recon_s = 1000000;	/* the scenarios below do not want it before their time */

	/* a join: reported after the settle time, not at the first look */
	ids[2] = 3;
	set_list(3, ids, 4000);
	stub_cl[2].connected = 1;
	hook(F_JOIN, 3, 0, 0);
	step(1010);
	assert(nev == 0 && cw_wait_ticks(1010) == CW_POLL_TICKS);
	step(1010 + CW_SETTLE_S - 1);
	assert(nev == 0);
	step(1010 + CW_SETTLE_S);
	assert(nev == 1 && !strcmp(ev[0], "Client joined: aa:aa:aa:aa:aa:03 (-55 dBm)"));
	assert(cw_wait_ticks(1020) > CW_POLL_TICKS);

	/* a leave with its reason */
	nev = 0;
	ids[1] = 3;
	set_list(2, ids, 4000);	/* clients 1, 3 */
	hook(F_AGEOUT, 2, 0, 0);
	step(1100);
	assert(nev == 1 && !strcmp(ev[0], "Client left: aa:aa:aa:aa:aa:02 (timeout)"));
	nev = 0;
	hook(F_DEAUTH, 1, 0, 0);
	set_list(1, ids + 1, 4000);
	step(1110);
	assert(nev == 1 && !strcmp(ev[0], "Client left: aa:aa:aa:aa:aa:01 (deauth by repeater)"));
	nev = 0;
	hook(F_DISASSOC, 3, 0, 0);
	set_list(0, ids, 0);
	step(1120);
	assert(nev == 1 && !strcmp(ev[0], "Client left: aa:aa:aa:aa:aa:03 (disassoc by repeater)"));
	/* a leave of a MAC never reported: nothing */
	nev = 0;
	hook(F_DEAUTH, 77, 0, 0);
	step(1130);
	assert(nev == 0);

	/* wrong password: the station is in the table during the handshake and thrown out, no client line */
	nev = 0; nbrief = 0;
	ids[0] = 5;
	set_list(1, ids, 1);
	hook(F_JOIN, 5, 0, 2000);
	step(2000);
	step(2001);	/* in the table, not reported */
	hook(F_DEAUTH, 5, 0, 2002);
	set_list(0, ids, 0);
	step(2002);
	step(2010);
	assert(nev == 0 && nbrief == 0 && !cw_pend_any() && cw_cache_find((mac(m, 5), m)) < 0);
	/* a station in the table with no association event (list only) is no event either, polls included */
	ids[0] = 6;
	set_list(1, ids, 1);
	cw_next_recon_s = 2100 + 300;
	for (i = 0; i < 20; i++)
		step(2100 + i * 10);
	assert(nev == 0 && cw_cache_find((mac(m, 6), m)) < 0);
	set_list(0, ids, 0);
	cw_next_recon_s = 1000000;

	/* joined and gone within 30 s: "seen briefly" instead of joined + left */
	nev = 0; nbrief = 0;
	ids[0] = 8;
	set_list(1, ids, 1);
	hook(F_JOIN, 8, 0, 0);
	step(2500);
	step(2500 + CW_SETTLE_S);
	assert(nev == 1 && !strncmp(ev[0], "Client joined: aa:aa:aa:aa:aa:08", 32));
	nev = 0;
	hook(F_DEAUTH, 8, 0, 0);
	set_list(0, ids, 0);
	step(2510);
	assert(nev == 0 && nbrief == 1 && brief_mac[5] == 8);
	assert(brief_net == 1 && brief_secs == 10 && !strcmp(brief_why, "deauth by repeater"));
	/* each leave reason; the network is the one of the list while the client was there, not the
	 * bss of the event; the duration starts at the association, not at the "joined" line */
	{
		static const unsigned int flag[5] = { F_DEAUTH, F_DISASSOC, F_AGEOUT,
			F_DEAUTH | F_CLIENT, F_DISASSOC | F_CLIENT };
		static const char *why[5] = { "deauth by repeater", "disassoc by repeater", "timeout",
			"deauth by client", "disassoc by client" };
		static const unsigned char apidx[5] = { 2, 1, 0xFF, 0, 7 };
		static const int net[5] = { 3, 2, 0, 1, 8 };	/* 0: unknown */

		for (k = 0; k < 5; k++) {
			unsigned long t0 = 2520 + k * 14;

			nbrief = 0;
			ids[0] = 30 + k;
			set_list(1, ids, 1);
			stub_cl[0].apidx = apidx[k];
			hook(F_JOIN, ids[0], 0, 0);
			step(t0);
			step(t0 + CW_SETTLE_S);
			set_list(0, ids, 0);
			hook(flag[k], ids[0], 0, 0);
			step(t0 + 13);
			assert(nbrief == 1 && brief_mac[5] == 30 + k);
			assert(brief_net == net[k] && brief_secs == 13 && !strcmp(brief_why, why[k]));
		}
		/* a client already there at the reconciliation: duration from its association */
		nbrief = 0;
		ids[0] = 33;
		set_list(1, ids, 7);
		stub_cl[0].apidx = 1;
		cw_need_recon = 1;
		step(2590);
		set_list(0, ids, 0);
		hook(F_DEAUTH, 33, 0, 0);
		step(2595);
		assert(nbrief == 1 && brief_net == 2 && brief_secs == 12);
		cw_next_recon_s = 1000000;
	}
	/* gone only after 30 s: a normal "left" */
	nev = 0; nbrief = 0;
	ids[0] = 9;
	set_list(1, ids, 1);
	hook(F_JOIN, 9, 0, 0);
	step(2600);
	step(2600 + CW_SETTLE_S);
	nev = 0;
	hook(F_DEAUTH, 9, 0, 0);
	step(2600 + CW_SETTLE_S + CW_BRIEF_S);
	assert(nev == 1 && nbrief == 0 && !strcmp(ev[0], "Client left: aa:aa:aa:aa:aa:09 (deauth by repeater)"));

	/* "left" with each reason and a 32-character name, the longest "left" line; a second
	 * leave of the same client adds nothing: the first one counts */
	{
		static const unsigned int flag[5] = { F_DEAUTH, F_DISASSOC, F_AGEOUT,
			F_DEAUTH | F_CLIENT, F_DISASSOC | F_CLIENT };
		static const unsigned int second[5] = { F_DEAUTH | F_CLIENT, F_DEAUTH, F_DEAUTH,
			F_DISASSOC, F_DEAUTH };
		static const char *why[5] = { "deauth by repeater", "disassoc by repeater", "timeout",
			"deauth by client", "disassoc by client" };
		char want[200];

		stub_name = "abcdefghijklmnopqrstuvwxyz012345";
		for (k = 0; k < 5; k++) {
			unsigned long t0 = 2640 + k * 10;	/* over 30 s before the leave */

			ids[0] = 40 + k;
			set_list(1, ids, 1);
			hook(F_JOIN, ids[0], 0, 0);
			step(t0 - 40);
			step(t0 - 40 + CW_SETTLE_S);
			set_list(0, ids, 0);
			nev = 0; nbrief = 0;
			hook(flag[k], ids[0], 0, 0);
			hook(second[k], ids[0], 0, 0);
			step(t0);
			snprintf(want, sizeof(want), "Client left: %s aa:aa:aa:aa:aa:%02x (%s)", stub_name, ids[0], why[k]);
			assert(nev == 1 && nbrief == 0 && !strcmp(ev[0], want));
		}
		stub_name = "";
	}

	/* left and joined again quickly: "left" at once, "joined" after the settle time */
	nev = 0;
	ids[0] = 10;
	set_list(1, ids, 1);
	hook(F_JOIN, 10, 0, 0);
	step(2700);
	step(2700 + CW_SETTLE_S);
	step(2800);
	nev = 0;
	hook(F_DEAUTH, 10, 0, 0);
	hook(F_JOIN, 10, 0, 0);
	step(2801);
	assert(nev == 1);
	assert(!strncmp(ev[0], "Client left: aa:aa:aa:aa:aa:0a", 30));
	step(2801 + CW_SETTLE_S);
	assert(nev == 2 && !strncmp(ev[1], "Client joined: aa:aa:aa:aa:aa:0a", 32));
	/* a second association event of a known client changes nothing */
	hook(F_JOIN, 10, 0, 0);
	step(2820);
	assert(nev == 2 && !cw_pend_any());
	set_list(0, ids, 0);
	hook(F_DEAUTH, 10, 0, 0);
	step(2830);
	nev = 0;

	/* reconciliation: lost events are corrected without client lines, one summary line */
	ids[0] = 20; ids[1] = 21;
	set_list(2, ids, 4000);	/* 20 and 21 are listed, never reported joined (lost event) */
	cw_cache_add((mac(m, 22), m), 0, 100, 100);	/* 22 is reported joined but is not listed (aged out without an event) */
	cw_next_recon_s = 3300;
	step(3000);
	assert(nev == 0 && cw_cache_find((mac(m, 20), m)) < 0);	/* not yet: the next reconciliation is later */
	step(cw_next_recon_s);
	assert(nev == 1 && !strcmp(ev[0], "Client events reconciled: 3"));
	assert(cw_cache_find((mac(m, 20), m)) >= 0 && cw_cache_find((mac(m, 21), m)) >= 0 && cw_cache_find((mac(m, 22), m)) < 0);
	/* the poll is every 5 minutes, not before */
	assert(cw_wait_ticks(cw_next_recon_s - 300) == 30000);
	/* at most one summary per 5 minutes: an earlier reconciliation still corrects, silently */
	cw_cache_add((mac(m, 23), m), 0, 100, 100);
	cw_need_recon = 1;
	step(cw_next_recon_s - 250);
	assert(nev == 1 && cw_cache_find((mac(m, 23), m)) < 0);
	/* lost events reported by the ring bring the reconciliation forward */
	nev = 0;
	ids[2] = 24;
	set_list(3, ids, 4000);
	cw_dropped += 2;
	step(cw_next_recon_s - 200);
	assert(cw_cache_find((mac(m, 24), m)) >= 0);
	assert(nev == 1 && !strcmp(ev[0], "Client events dropped: 2"));
	/* a station younger than 3 s may still have its event on the way: left alone */
	nev = 0;
	ids[3] = 25;
	set_list(4, ids, 4000);
	stub_cl[3].connected = 1;
	cw_need_recon = 1;
	step(cw_next_recon_s - 100);
	assert(cw_cache_find((mac(m, 25), m)) < 0);
	/* a full table of waiting joins: the reconciliation is asked for, nothing breaks */
	nev = 0;
	memset(cw_pend_tab, 0, sizeof(cw_pend_tab));
	for (i = 0; i < CW_PEND + 1; i++)
		hook(F_JOIN, 60 + i, 0, 0);
	cw_drain(9000);
	assert(cw_need_recon == 1 && cw_pend_find((mac(m, 60), m)) >= 0);
	memset(cw_pend_tab, 0, sizeof(cw_pend_tab));
	cw_need_recon = 0;
	/* refusal line */
	nev = 0;
	hook(F_REFUSE, 90, 1, 100000);
	cw_drain(9100);
	assert(nev == 1 && !strcmp(ev[0], "Client refused: aa:aa:aa:aa:aa:5a (network 2)"));

	/* a flood of client lines: at most CW_BURST, then one summary when the window is over */
	nev = 0;
	cw_win_n = cw_held = 0;
	for (i = 0; i < 30; i++) {
		mac(m, 100 + i);
		cw_line("left", m, 0, NULL, 4000);
	}
	assert(nev == CW_BURST && cw_held == 14);
	step(4070);	/* window over */
	assert(nev == CW_BURST + 1 && !strcmp(ev[CW_BURST], "Client events: 14 more not listed"));

	/* cache full: more clients than entries never overwrites memory */
	cw_inited = 0;
	memset(cw_cache, 0, sizeof(cw_cache));
	for (i = 0; i < WIFI_UI_MAX_CLIENTS; i++)
		ids[i] = 200 + i;
	set_list(WIFI_UI_MAX_CLIENTS, ids, 5000);
	step(5000);
	mac(m, 231);
	assert(cw_cache_find(m) >= 0);

	/* handshake completed (WPA1, WPA2): the failed report is dropped, nothing goes in the ring */
	mac(m, 40);
	assert(cw_queue(0x020D, m, 0, 1) == 0 && cw_queue(0x020E, m, 0, 2) == 0 && cw_queue(0x020E, NULL, 0, 3) == 0);
	assert(nforgot == 2 && !memcmp(forgot_mac, m, 6) && cw_head == cw_tail);
	assert(cw_queue(F_OTHER, m, 0, 4) == 0 && nforgot == 2);

	puts("client_watch_test: PASS");
	return 0;
}
