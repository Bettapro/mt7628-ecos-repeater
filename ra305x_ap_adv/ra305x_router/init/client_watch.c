/*
 * Wi-Fi client events. The driver hook (RTMPSendWirelessEvent, rtmp_def.h) calls
 * lvwr_client_event() from the MLME, DSR and aging paths: it only queues the MAC and the
 * kind in a ring of CW_RING entries (no lock other than the scheduler lock, no allocation,
 * no printing). The client_watch thread turns the queued events into the lines of the
 * recent events; nothing else reports a client:
 *
 * - association event: the MAC waits CW_SETTLE_S seconds; if no leave event came meanwhile
 *   and the MAC is in the client list, "Client joined" (with the signal) is reported. A station
 *   that associates and is thrown out within that time (wrong password) gives no client line;
 *   the "Wi-Fi handshake failed" line comes from init/wpa_fail.c;
 * - leave event of a reported client: "Client left" with the reason (timeout, or deauth/disassoc
 *   by client or by repeater), or "Client seen briefly"
 *   when it had joined less than CW_BRIEF_S seconds before (with the network, the seconds since
 *   the association and the reason);
 * - handshake completed (keys set): not queued, only drops the waiting "handshake failed"
 *   report of that MAC (init/wpa_fail.c);
 * - refusal by the device access list: "Client refused", at most one per MAC every CW_REFUSE_HOLD ticks;
 * - the list is read every CW_RECON_S seconds (and earlier when the ring lost events) only to
 *   correct the state of this thread in silence: a listed client that was never reported joined, or
 *   a reported one that is gone (aged out without an event), is fixed without client lines; at most
 *   one summary line "Client events reconciled: N" per CW_RECON_S;
 * - a full ring drops the new event and counts it ("Client events dropped");
 * - at most CW_BURST client lines per CW_WINDOW_S seconds, then one summary line.
 */
#include <string.h>
#include <stdio.h>
#include <client_events.h>
#include <wifi_clients.h>

#define CW_RING		16
#define CW_POLL_TICKS	100	/* 1 s: wait while a join is settling */
#define CW_REFUSE_HOLD	1000u	/* 10 s */
#define CW_REFUSE_MACS	8
#define CW_PEND		8	/* associations waiting to settle */
#define CW_SETTLE_S	5
#define CW_RECON_S	300	/* 5 minutes */
#define CW_BRIEF_S	30	/* a client gone within this time of joining: "seen briefly" */
#define CW_BURST	16
#define CW_WINDOW_S	60
#define CW_DROP_HOLD_S	60
#define CW_BY_CLIENT	0x00010000u	/* LVWR_EVENT_BY_CLIENT of the driver (include/rtmp_def.h) */

#ifdef CLIENT_WATCH_HOST_TEST
static int cw_host_lock;
#define CW_LOCK()	(cw_host_lock++)
#define CW_UNLOCK()	(cw_host_lock--)
#else
#include <cyg/kernel/kapi.h>
#include <cyg/infra/diag.h>
#define CW_LOCK()	cyg_scheduler_lock()
#define CW_UNLOCK()	cyg_scheduler_unlock()
#endif

extern void health_event(const char *fmt, ...);			/* init/health.c */
extern void health_client_seen_briefly(const unsigned char *mac, int network,
	unsigned long secs, const char *why);			/* init/health.c */
extern void *health_wifi_dev(void);				/* init/health.c */
extern void wpa_fail_forget(const unsigned char *mac);		/* init/wpa_fail.c */

/* ---------------- ring, filled by the driver ---------------- */

struct cw_evt {
	unsigned char mac[6];
	unsigned char kind;
	unsigned char bss;	/* 0xFF = unknown */
	unsigned char by_client;	/* a leave asked by a frame of the client */
	unsigned int tick;
};

static struct cw_evt cw_ring[CW_RING];
static unsigned char cw_head, cw_tail;	/* free-running, 256 is a multiple of CW_RING */
static unsigned int cw_dropped;

struct cw_ref {
	unsigned char mac[6];
	unsigned char used;
	unsigned int last;
};
static struct cw_ref cw_ref_tab[CW_REFUSE_MACS];

/* 1 if a refusal of this MAC may be queued now (called with the lock held) */
static int cw_refuse_ok(const unsigned char *mac, unsigned int now)
{
	int i, slot = -1, oldest = 0;

	for (i = 0; i < CW_REFUSE_MACS; i++)
		if (cw_ref_tab[i].used && !memcmp(cw_ref_tab[i].mac, mac, 6)) {
			slot = i;
			break;
		}
	if (slot >= 0 && now - cw_ref_tab[slot].last < CW_REFUSE_HOLD)
		return 0;
	if (slot < 0) {
		for (i = 0; i < CW_REFUSE_MACS; i++) {
			if (!cw_ref_tab[i].used) {
				oldest = i;
				break;
			}
			if (now - cw_ref_tab[i].last > now - cw_ref_tab[oldest].last)
				oldest = i;
		}
		slot = oldest;
		memcpy(cw_ref_tab[slot].mac, mac, 6);
		cw_ref_tab[slot].used = 1;
	}
	cw_ref_tab[slot].last = now;
	return 1;
}

/* 1 if queued; 0 if filtered, repeated, limited or the ring is full (then counted) */
static int cw_queue(unsigned int flag, const unsigned char *addr, int bss, unsigned int now)
{
	unsigned char kind, i, by_client;
	int queued = 0;

	by_client = (flag & CW_BY_CLIENT) != 0;
	flag &= ~CW_BY_CLIENT;

	if (flag == 0x020D || flag == 0x020E) {	/* IW_SET_KEY_DONE_WPA1/WPA2_EVENT_FLAG */
		if (addr)
			wpa_fail_forget(addr);
		return 0;	/* not in the ring: a group rekey would fill it */
	}
	switch (flag) {	/* IW_*_EVENT_FLAG of the driver (include/rtmp_def.h) */
	case 0x0200: kind = CW_JOIN; break;		/* IW_ASSOC_EVENT_FLAG */
	case 0x0201: kind = CW_LEAVE_DISASSOC; break;	/* IW_DISASSOC_EVENT_FLAG */
	case 0x0202: kind = CW_LEAVE_DEAUTH; break;	/* IW_DEAUTH_EVENT_FLAG */
	case 0x0203: kind = CW_LEAVE_AGEOUT; break;	/* IW_AGEOUT_EVENT_FLAG */
	case 0x0215: kind = CW_REFUSED; break;		/* IW_MAC_FILTER_LIST_EVENT_FLAG */
	default: return 0;
	}
	if (!addr)
		return 0;
	CW_LOCK();
	if (kind == CW_REFUSED && !cw_refuse_ok(addr, now))
		goto out;
	/* the newest waiting event of this MAC is the same: nothing new to tell */
	for (i = cw_head; i != cw_tail; ) {
		i--;
		if (!memcmp(cw_ring[i % CW_RING].mac, addr, 6)) {
			if (cw_ring[i % CW_RING].kind == kind)
				goto out;
			break;
		}
	}
	if ((unsigned char)(cw_head - cw_tail) >= CW_RING) {
		cw_dropped++;
		goto out;
	}
	memcpy(cw_ring[cw_head % CW_RING].mac, addr, 6);
	cw_ring[cw_head % CW_RING].kind = kind;
	cw_ring[cw_head % CW_RING].bss = (bss >= 0 && bss < 0xFF) ? (unsigned char)bss : 0xFF;
	cw_ring[cw_head % CW_RING].by_client = by_client;
	cw_ring[cw_head % CW_RING].tick = now;
	cw_head++;
	queued = 1;
out:
	CW_UNLOCK();
	return queued;
}

static int cw_pop(struct cw_evt *e)
{
	int got = 0;

	CW_LOCK();
	if (cw_head != cw_tail) {
		*e = cw_ring[cw_tail % CW_RING];
		cw_tail++;
		got = 1;
	}
	CW_UNLOCK();
	return got;
}

/* ---------------- thread side: events to lines, silent reconciliation ---------------- */

struct cw_cli {
	unsigned char mac[6];
	unsigned char used;
	unsigned char apidx;	/* the network is kept: at leave time the list no longer has the client */
	unsigned long join_s;	/* uptime of the "joined" line (or of the association for a client already there) */
	unsigned long assoc_s;	/* uptime of the association, for the duration in "seen briefly" */
};
struct cw_pend {
	unsigned char mac[6];
	unsigned char used;
	unsigned long at_s;	/* uptime of the association event */
};
static struct cw_cli cw_cache[WIFI_UI_MAX_CLIENTS];
static struct cw_pend cw_pend_tab[CW_PEND];
static struct wifi_ui_client cw_cur[WIFI_UI_MAX_CLIENTS];
static int cw_inited;
static int cw_need_recon;
static unsigned long cw_next_recon_s, cw_recon_log_s;
static int cw_recon_logged;
static unsigned long cw_win_s, cw_win_n, cw_held;
static unsigned int cw_dropped_seen, cw_dropped_recon;
static unsigned long cw_drop_s;
static int cw_drop_used;

static const char *cw_reason(unsigned char kind, unsigned char by_client)
{
	switch (kind) {
	case CW_LEAVE_DISASSOC: return by_client ? "disassoc by client" : "disassoc by repeater";
	case CW_LEAVE_DEAUTH: return by_client ? "deauth by client" : "deauth by repeater";
	case CW_LEAVE_AGEOUT: return "timeout";
	}
	return NULL;
}

/* closes the window of client lines when it is over: the lines held back are summed up in one */
static void cw_window(unsigned long now_s)
{
	if ((cw_win_n || cw_held) && now_s - cw_win_s >= CW_WINDOW_S) {
		if (cw_held)
			health_event("Client events: %lu more not listed", cw_held);
		cw_win_n = cw_held = 0;
	}
}

/* 1 if another client line fits in the current window */
static int cw_allow(unsigned long now_s)
{
	cw_window(now_s);
	if (!cw_win_n)
		cw_win_s = now_s;
	if (cw_win_n >= CW_BURST) {
		cw_held++;
		return 0;
	}
	cw_win_n++;
	return 1;
}

static void cw_line(const char *what, const unsigned char *mac, int rssi, const char *why, unsigned long now_s)
{
	char name[33], tail[32];
	unsigned int ip = 0;

	if (!cw_allow(now_s))
		return;
	name[0] = 0;
	dhcp_snoop_lookup(mac, &ip, name, sizeof(name));
	tail[0] = 0;
	if (rssi && why)
		snprintf(tail, sizeof(tail), " (%d dBm, %s)", rssi, why);
	else if (rssi)
		snprintf(tail, sizeof(tail), " (%d dBm)", rssi);
	else if (why)
		snprintf(tail, sizeof(tail), " (%s)", why);
	health_event("Client %s: %s%s%02x:%02x:%02x:%02x:%02x:%02x%s",
		what, name, name[0] ? " " : "", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5], tail);
}

static int cw_cache_find(const unsigned char *mac)
{
	int i;

	for (i = 0; i < WIFI_UI_MAX_CLIENTS; i++)
		if (cw_cache[i].used && !memcmp(cw_cache[i].mac, mac, 6))
			return i;
	return -1;
}

static void cw_cache_add(const unsigned char *mac, int apidx, unsigned long join_s, unsigned long assoc_s)
{
	int i;

	for (i = 0; i < WIFI_UI_MAX_CLIENTS; i++)
		if (!cw_cache[i].used) {
			memcpy(cw_cache[i].mac, mac, 6);
			cw_cache[i].used = 1;
			cw_cache[i].apidx = (unsigned char)apidx;
			cw_cache[i].join_s = join_s;
			cw_cache[i].assoc_s = assoc_s;
			return;
		}
}

static int cw_pend_find(const unsigned char *mac)
{
	int i;

	for (i = 0; i < CW_PEND; i++)
		if (cw_pend_tab[i].used && !memcmp(cw_pend_tab[i].mac, mac, 6))
			return i;
	return -1;
}

static int cw_pend_any(void)
{
	int i;

	for (i = 0; i < CW_PEND; i++)
		if (cw_pend_tab[i].used)
			return 1;
	return 0;
}

/* one event taken from the ring */
static void cw_note(const struct cw_evt *e, unsigned long now_s)
{
	int i, j;

	if (e->kind == CW_REFUSED) {
		char net[16];

		net[0] = 0;
		if (e->bss < 8)
			snprintf(net, sizeof(net), " (network %d)", e->bss + 1);
		if (cw_allow(now_s))
			health_event("Client refused: %02x:%02x:%02x:%02x:%02x:%02x%s",
				e->mac[0], e->mac[1], e->mac[2], e->mac[3], e->mac[4], e->mac[5], net);
		return;
	}
	if (e->kind == CW_JOIN) {
		if (cw_cache_find(e->mac) >= 0 || cw_pend_find(e->mac) >= 0)
			return;		/* re-association of a client already known */
		for (i = 0; i < CW_PEND && cw_pend_tab[i].used; i++)
			;
		if (i == CW_PEND) {
			cw_need_recon = 1;	/* the reconciliation finds it */
			return;
		}
		memcpy(cw_pend_tab[i].mac, e->mac, 6);
		cw_pend_tab[i].used = 1;
		cw_pend_tab[i].at_s = now_s;
		return;
	}
	/* a leave */
	i = cw_pend_find(e->mac);
	if (i >= 0) {
		cw_pend_tab[i].used = 0;	/* never settled: not a client line (wrong password) */
		return;
	}
	j = cw_cache_find(e->mac);
	if (j < 0)
		return;
	if (now_s - cw_cache[j].join_s < CW_BRIEF_S)
		health_client_seen_briefly(e->mac, cw_cache[j].apidx < 8 ? cw_cache[j].apidx + 1 : 0,
			now_s - cw_cache[j].assoc_s, cw_reason(e->kind, e->by_client));
	else
		cw_line("left", e->mac, 0, cw_reason(e->kind, e->by_client), now_s);
	cw_cache[j].used = 0;
}

static void cw_drain(unsigned long now_s)
{
	struct cw_evt e;
	unsigned int lost;

	while (cw_pop(&e))
		cw_note(&e, now_s);
	CW_LOCK();
	lost = cw_dropped;
	CW_UNLOCK();
	if (lost != cw_dropped_recon) {
		cw_dropped_recon = lost;
		cw_need_recon = 1;	/* events were lost: look at the list soon */
	}
	if (lost != cw_dropped_seen && (!cw_drop_used || now_s - cw_drop_s >= CW_DROP_HOLD_S)) {
		health_event("Client events dropped: %u", lost - cw_dropped_seen);
		cw_dropped_seen = lost;
		cw_drop_s = now_s;
		cw_drop_used = 1;
	}
}

/* the client list in cw_cur; -1 if the Wi-Fi device is not there */
static int cw_list(void)
{
	void *dev = health_wifi_dev();

	if (!dev)
		return -1;
	return wifi_ui_get_clients(dev, cw_cur, WIFI_UI_MAX_CLIENTS);
}

/* associations that are CW_SETTLE_S old: still in the list, so "joined" */
static void cw_settle(unsigned long now_s)
{
	int i, j, n, due = 0;

	for (i = 0; i < CW_PEND; i++)
		if (cw_pend_tab[i].used && now_s - cw_pend_tab[i].at_s >= CW_SETTLE_S)
			due = 1;
	if (!due)
		return;
	n = cw_list();
	if (n < 0)
		return;
	for (i = 0; i < CW_PEND; i++) {
		if (!cw_pend_tab[i].used || now_s - cw_pend_tab[i].at_s < CW_SETTLE_S)
			continue;
		cw_pend_tab[i].used = 0;
		for (j = 0; j < n && memcmp(cw_pend_tab[i].mac, cw_cur[j].mac, 6); j++)
			;
		if (j == n)
			continue;	/* gone without a leave event: nothing to report */
		cw_line("joined", cw_cur[j].mac, cw_cur[j].rssi, NULL, now_s);
		cw_cache_add(cw_cur[j].mac, cw_cur[j].apidx, now_s, cw_pend_tab[i].at_s);
	}
}

/* Silent correction of the state of this thread from the client list. The first call (the
 * clients already there at start) takes the list as it is. Returns the number of corrections. */
static int cw_reconcile(unsigned long now_s)
{
	int i, j, n, fixed = 0;

	n = cw_list();
	if (n < 0)
		return 0;
	cw_drain(now_s);	/* events queued while the list was read are handled first */
	for (j = 0; j < WIFI_UI_MAX_CLIENTS; j++) {
		if (!cw_cache[j].used)
			continue;
		for (i = 0; i < n && memcmp(cw_cache[j].mac, cw_cur[i].mac, 6); i++)
			;
		if (i == n) {
			cw_cache[j].used = 0;	/* gone without a leave event (inactivity) */
			fixed++;
		}
	}
	for (i = 0; i < n; i++) {
		if (cw_cache_find(cw_cur[i].mac) >= 0 || cw_pend_find(cw_cur[i].mac) >= 0)
			continue;
		/* a station that just joined may not have its event yet: leave the young ones */
		if (cw_inited && cw_cur[i].connected < 3)
			continue;
		cw_cache_add(cw_cur[i].mac, cw_cur[i].apidx, now_s - cw_cur[i].connected,
			now_s - cw_cur[i].connected);
		fixed++;
	}
	return fixed;
}

/* what the thread does at each wake-up */
static void cw_step(unsigned long now_s)
{
	int fixed;

	if (!cw_inited) {
		cw_reconcile(now_s);	/* the clients already there are not "joined" */
		cw_inited = 1;
		cw_next_recon_s = now_s + CW_RECON_S;
		return;
	}
	cw_window(now_s);
	cw_drain(now_s);
	cw_settle(now_s);
	if (cw_need_recon || now_s >= cw_next_recon_s) {
		cw_need_recon = 0;
		cw_next_recon_s = now_s + CW_RECON_S;
		fixed = cw_reconcile(now_s);
		if (fixed && (!cw_recon_logged || now_s - cw_recon_log_s >= CW_RECON_S)) {
			health_event("Client events reconciled: %d", fixed);
			cw_recon_log_s = now_s;
			cw_recon_logged = 1;
		}
	}
}

/* ticks the thread may sleep: 1 s while a join settles, otherwise until the next reconciliation */
static unsigned long cw_wait_ticks(unsigned long now_s)
{
	if (cw_pend_any() || cw_need_recon || now_s >= cw_next_recon_s)
		return CW_POLL_TICKS;
	return (cw_next_recon_s - now_s) * 100;
}

#ifndef CLIENT_WATCH_HOST_TEST

static cyg_sem_t cw_sem;
static volatile int cw_started;
static char cw_stack[8192];
static cyg_handle_t cw_handle;
static cyg_thread cw_obj;

static unsigned long cw_uptime(void)
{
	return (unsigned long)(cyg_current_time() / 100);
}

/* Called by the Wi-Fi driver (rtmp_def.h, RTMPSendWirelessEvent) for every driver event, from
 * the MLME thread, DSRs and the aging code: queue and post only. */
void lvwr_client_event(unsigned int flag, const unsigned char *addr, int bss)
{
	if (cw_queue(flag, addr, bss, (unsigned int)cyg_current_time()) && cw_started)
		cyg_semaphore_post(&cw_sem);
}

static void cw_thread(cyg_addrword_t arg)
{
	(void)arg;
	cw_step(cw_uptime());
	for (;;) {
		if (cyg_semaphore_timed_wait(&cw_sem, cyg_current_time() + cw_wait_ticks(cw_uptime()))) {
			while (cyg_semaphore_trywait(&cw_sem))
				;
		}
		cw_step(cw_uptime());
	}
}

void client_watch_start(void)
{
	cyg_semaphore_init(&cw_sem, 0);
	cyg_thread_create(15, cw_thread, 0, "client_watch", cw_stack, sizeof cw_stack, &cw_handle, &cw_obj);
	cyg_thread_resume(cw_handle);
	cw_started = 1;
}

#endif /* !CLIENT_WATCH_HOST_TEST */
