/*
 * Repeater supervision, called every 30 s by the sched thread (health_tick):
 * - liveness checks for the watchdog (sched itself, the mon thread, the "Network alarm" thread);
 * - Wi-Fi uplink check: without a link for SYS_UPLINK_WD minutes it restarts
 *   (at most once an hour: never in the first hour after start); a RAM trial that never
 *   finds the uplink restarts into the flash firmware after RAM_TRIAL_S;
 * - memory, thread stacks and network buffers: a log line and an event when
 *   they cross a threshold and when they recover; the network buffer use also goes
 *   to the log once an hour;
 * - sockets of the stack and radio resets: log lines and events; with no free socket for
 *   5 minutes it restarts;
 * - recent events (uplink, clients, warnings) and uplink history for the status page;
 * - clock for the time on log lines.
 */
#include <cyg/kernel/kapi.h>
#include <cyg/infra/diag.h>
#include <network.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <cyg/io/eth/eth_drv.h>
#include <cyg/io/eth/netdev.h>
#include <cfg_def.h>
#include <cfg_id.h>
#include <health.h>
#include <wifi_clients.h>
#include <lvwr_bufsnap.h>
#include "sched.h"
#include <restart_reason.h>
#include <cyg/io/flash.h>
#include <flash_policy.h>

extern int CFG_get_str(int id, char *val);
extern int mon_snd_cmd(int cmd);
extern void LAN_dhcp_watch(void);
extern unsigned long wg_ecos_unix_time(int sync);
extern void logbuf_set_clock(long local_base);
extern void net_buf_stats(unsigned int *mb_total, unsigned int *mb_used, unsigned int *mb_peak,
	unsigned int *cl_total, unsigned int *cl_used, unsigned int *cl_peak, unsigned long *drops, unsigned long *cl_drops);
extern void net_sock_stats(unsigned int *total, unsigned int *free_now, unsigned int *fails,
	unsigned long *listen_drops);

extern int wpa_fail_take(unsigned char *mac, int *bss);	/* init/wpa_fail.c */
extern unsigned long fr_lstate_full;	/* ipfilter/ip_state.c */
extern void nat_usage(unsigned long *inuse, unsigned long *maxuse, unsigned long *refused);	/* ipfilter/ip_nat.c */
extern const unsigned int sys_build_time;	/* init/version.c */

static unsigned long uptime_s(void)
{
	return (unsigned long)(cyg_current_time() / 100);
}

/* ---------------- recent events ---------------- */

#define EV_MAX	24
#define EV_TEXT_MAX	HEALTH_EVENT_TEXT_MAX	/* 112: longest is "Client seen briefly: " + 32-character name + MAC + " (network 8, 29 s, disassoc by repeater)" = 111 */
static struct health_event {
	unsigned long up;	/* uptime in seconds */
	unsigned long when;	/* UTC time (0 if unknown) */
	char text[EV_TEXT_MAX];
} ev_tab[EV_MAX];
static int ev_next, ev_count;
static int ev_started;	/* "Started" is in the table */

/* store a complete entry in the next slot (scheduler locked) */
static void health_event_store(const struct health_event *ev)
{
	ev_tab[ev_next] = *ev;
	ev_next = (ev_next + 1) % EV_MAX;
	if (ev_count < EV_MAX)
		ev_count++;
}

/* "Started" must be the oldest event of this run: clients join before the first health round, so
 * whichever comes first, an event or the round, records it. It is dated at the start (uptime 0);
 * without a clock yet, health_clock() fills in the time later */
static void health_started(void)
{
	struct health_event ev;
	unsigned long now;
	int stored = 0;

	if (ev_started)
		return;
	ev.up = 0;
	now = wg_ecos_unix_time(0);
	ev.when = now ? now - uptime_s() : 0;
	{
		struct restart_crash c;

		if (restart_crash_last(&c))
			snprintf(ev.text, sizeof(ev.text), "Started (%s), crash %u: pc %08x ra %08x cause %08x addr %08x",
				restart_reason_text(restart_reason_last(0)), c.except, c.pc, c.ra, c.cause, c.badvaddr);
		else
			snprintf(ev.text, sizeof(ev.text), "Started (%s)", restart_reason_text(restart_reason_last(0)));
	}
	cyg_scheduler_lock();
	if (!ev_started) {	/* another thread may have been faster */
		ev_started = stored = 1;
		health_event_store(&ev);
	}
	cyg_scheduler_unlock();
	if (stored)
		diag_printf("event: %s\n", ev.text);
}

void health_event(const char *fmt, ...)
{
	struct health_event ev;
	va_list ap;

	/* the entry is filled first and stored in its slot under the lock: a reader
	 * (health_event_get, the clock back-fill) never sees a half-written entry */
	ev.up = uptime_s();
	ev.when = wg_ecos_unix_time(0);
	va_start(ap, fmt);
	vsnprintf(ev.text, sizeof(ev.text), fmt, ap);
	va_end(ap);
	health_started();
	cyg_scheduler_lock();
	health_event_store(&ev);
	cyg_scheduler_unlock();
	diag_printf("event: %s\n", ev.text);
}

/* i-th event from the newest (0); returns 0 if it exists */
int health_event_get(int i, unsigned long *up, unsigned long *when, char *text, int len)
{
	struct health_event ev;

	cyg_scheduler_lock();
	if (i < 0 || i >= ev_count) {
		cyg_scheduler_unlock();
		return -1;
	}
	ev = ev_tab[(ev_next - 1 - i + EV_MAX) % EV_MAX];
	cyg_scheduler_unlock();
	*up = ev.up;
	*when = ev.when;
	strncpy(text, ev.text, len - 1);
	text[len - 1] = 0;
	return 0;
}

/* Rewrite the newest of the last "count" events (next = slot after the newest) whose text starts
 * with prefix and contains key; returns 1 if one was found. Used to turn the "joined" line of a
 * client that left again within a round or two into one "seen briefly" line */
static int health_event_amend(struct health_event *tab, int count, int next, const char *prefix, const char *key, const char *text)
{
	int i;

	for (i = 0; i < count; i++) {
		struct health_event *e = &tab[(next - 1 - i + EV_MAX) % EV_MAX];

		if (!strncmp(e->text, prefix, strlen(prefix)) && strstr(e->text, key)) {
			strncpy(e->text, text, sizeof(e->text) - 1);
			e->text[sizeof(e->text) - 1] = 0;
			return 1;
		}
	}
	return 0;
}

/* ---------------- uplink history ---------------- */

#define HIST_MAX	120	/* one hour at one sample every 30 s */
static signed char hist_rssi[HIST_MAX];		/* dBm, 0 = not connected */
static unsigned short hist_rate[HIST_MAX];	/* Mbps */
static int hist_next, hist_count;

/* i-th sample from the oldest; returns 0 if it exists */
int health_uplink_hist(int i, int *rssi, int *rate)
{
	if (i < 0 || i >= hist_count)
		return -1;
	i = (hist_next - hist_count + i + HIST_MAX) % HIST_MAX;
	*rssi = hist_rssi[i];
	*rate = hist_rate[i];
	return 0;
}

/* ---------------- supervision ---------------- */

static void *ra0_dev(void)
{
	cyg_netdevtab_entry_t *t;

	for (t = &__NETDEVTAB__[0]; t != &__NETDEVTAB_END__; t++) {
		struct eth_drv_sc *sc = (struct eth_drv_sc *)t->device_instance;
		if (sc && !strcmp(sc->dev_name, "ra0"))
			return sc;
	}
	return NULL;
}

/* called by the "Network alarm" thread: proves that it runs its timeouts */
static volatile int alarm_probe_pending;
static void health_alarm_probe(void *arg)
{
	(void)arg;
	alarm_probe_pending = 0;
	wd_alive(WD_NETALARM);
}

/* state for the LED functions (init/led_func.c), from the last round */
static int led_uplink_up, led_rssi, led_clients;
static int grp_rate, grp_channel;	/* uplink rate and channel, for the group (init/group.c) */

void health_led_inputs(int *uplink_up, int *rssi, int *clients)
{
	*uplink_up = led_uplink_up;
	*rssi = led_rssi;
	*clients = led_clients;
}

/* uplink signal, rate and channel (0 without a Wi-Fi uplink) and Wi-Fi clients from the last
 * round, for the group announcement (init/group.c) */
void health_group_inputs(int *rssi, int *rate, int *clients, int *channel)
{
	*rssi = led_rssi;
	*rate = grp_rate;
	*clients = led_clients;
	*channel = grp_channel;
}

/* 1 when this run is a "Test in RAM" (or a RAM boot from U-Boot) and the flash holds a
 * firmware to go back to. The restart reason alone is not enough: its record sits after the
 * BSS, at an address that moves between builds, so a different image does not find it. An
 * image that is not the one in flash was built at another time than the flash uImage header
 * says. Without a valid header (install interrupted, RAM image used to recover) a restart
 * would boot a damaged flash: never then. Nor right after such a restart: an installed image
 * taken for a trial would otherwise restart again and again */
#define RAM_TRIAL_S		600
#define RAM_TRIAL_BUILD_S	600	/* longest time from build_time.h to the uImage header */
int health_ram_trial(void)	/* also "ram_run" of /wifi_state.html */
{
	unsigned char h[12];
	cyg_flashaddr_t err;
	unsigned int made;

	if (cyg_flash_read(TF_FW_FIRST, h, sizeof(h), &err) ||
	    h[0] != 0x27 || h[1] != 0x05 || h[2] != 0x19 || h[3] != 0x56)
		return 0;
	if (restart_reason_last(0) == RR_RAM_TRIAL)
		return 0;
	if (restart_reason_last(0) == RR_RAM_TEST)
		return 1;
	made = ((unsigned int)h[8] << 24) | (h[9] << 16) | (h[10] << 8) | h[11];
	return made - sys_build_time > RAM_TRIAL_BUILD_S;
}

static void health_uplink(void *dev, unsigned long up)
{
	static int was_up = -1;
	static unsigned long down_since;
	static int trial_over;		/* uplink seen since the start, or the trial already judged */
	static unsigned char was_bssid[6];	/* router of the last round with a link */
	struct wifi_ui_uplink u;
	char v[CFG_STR_MAX_SZ + 1];
	int linked, minutes;

	v[0] = 0;
	CFG_get_str(CFG_WLN_ApCliEnable, v);
	if (atoi(v) == 0) {		/* no Wi-Fi uplink (cable): nothing to watch */
		was_up = -1;
		led_uplink_up = led_rssi = grp_rate = grp_channel = 0;
		return;
	}
	linked = dev ? wifi_ui_get_uplink(dev, &u) : 0;
	led_uplink_up = linked;
	led_rssi = linked ? u.rssi : 0;
	grp_rate = linked ? (int)u.rate_mbps : 0;
	grp_channel = linked ? u.channel : 0;
	hist_rssi[hist_next] = linked ? u.rssi : 0;
	hist_rate[hist_next] = linked ? (unsigned short)u.rate_mbps : 0;
	hist_next = (hist_next + 1) % HIST_MAX;
	if (hist_count < HIST_MAX)
		hist_count++;

	if (linked != was_up) {
		if (was_up >= 0 || linked)
			health_event(linked ? "Main router connected (%d dBm, %u Mbps)" : "Main router connection lost",
				linked ? u.rssi : 0, linked ? u.rate_mbps : 0);
		if (linked && was_up == 0) {	/* the uplink came back */
			extern void DHCPC_uplink_up(void);
			DHCPC_uplink_up();
		}
		was_up = linked;
		down_since = linked ? 0 : up;
	} else if (linked && memcmp(was_bssid, u.bssid, sizeof(was_bssid))) {
		/* moved to another router with no round without a link in between: maybe
		 * another network. The same network (repeaters with one name) answers with
		 * what is applied, and nothing is restarted */
		extern void DHCPC_uplink_up(void);
		DHCPC_uplink_up();
	}
	if (linked) {
		memcpy(was_bssid, u.bssid, sizeof(was_bssid));
		trial_over = 1;
		return;
	}

	/* independent of SYS_UPLINK_WD and of the first-hour guard: a trial image that cannot
	 * reach the main router may leave nobody able to reach the unit */
	if (!trial_over && up >= RAM_TRIAL_S) {
		trial_over = 1;
		if (health_ram_trial()) {
			health_event("Restarting: RAM trial, no main router for 10 min, back to the flash firmware");
			restart_reason_set(RR_RAM_TRIAL, 0);
			mon_snd_cmd(MON_CMD_REBOOT);
			return;
		}
	}

	/* SYS_UPLINK_WD: minutes without uplink before the restart; empty = 10, "0" = never */
	v[0] = 0;
	CFG_get_str(CFG_SYS_UPLINK_WD, v);
	minutes = v[0] ? atoi(v) : 10;
	if (minutes <= 0 || up - down_since < (unsigned long)minutes * 60 || up < 3600)
		return;
	{
		char d[40];
		snprintf(d, sizeof(d), "no main router for %d min", minutes);
		health_event("Restarting: %s", d);
		restart_reason_set(RR_UPLINK, 0);
		mon_snd_cmd(MON_CMD_REBOOT);
		down_since = up;	/* do not repeat while the restart is in progress */
	}
}

/* A client that joined in the previous round and is already gone: one "seen briefly" line instead
 * of "joined" followed by "left" (a device that shows up for 30 s every hour filled the list) */
static void health_client_brief(const unsigned char *mac, int network, unsigned long secs, const char *why)
{
	char name[33], key[18], tail[56], net[16], text[EV_TEXT_MAX];
	unsigned int ip = 0;
	int found, room;

	name[0] = 0;
	dhcp_snoop_lookup(mac, &ip, name, sizeof(name));
	snprintf(key, sizeof(key), "%02x:%02x:%02x:%02x:%02x:%02x", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
	net[0] = 0;
	if (network)
		snprintf(net, sizeof(net), "network %d, ", network);
	snprintf(tail, sizeof(tail), " (%s%lu s%s%s)", net, secs, why ? ", " : "", why ? why : "");
	/* a long name is cut so that the MAC and what follows it always fit */
	room = (int)(sizeof(text) - sizeof("Client seen briefly: ") - 1 - strlen(key) - strlen(tail));
	snprintf(text, sizeof(text), "Client seen briefly: %.*s%s%s%s", room, name, name[0] ? " " : "", key, tail);
	cyg_scheduler_lock();
	found = health_event_amend(ev_tab, ev_count, ev_next, "Client joined: ", key, text);
	cyg_scheduler_unlock();
	if (found)
		diag_printf("event: %s\n", text);
	else
		health_event("%s", text);
}

/* for init/client_watch.c: the same "seen briefly" rewrite, and the Wi-Fi device of the client list */
void health_client_seen_briefly(const unsigned char *mac, int network, unsigned long secs, const char *why)
{
	health_client_brief(mac, network, secs, why);
}

void *health_wifi_dev(void)
{
	return ra0_dev();
}

/* The client list of this round only feeds the LED. Joined / left / seen briefly / refused events
 * come from the Wi-Fi driver events (init/client_watch.c, which also reconciles its state with the
 * list every 5 minutes): the list read here must not report anything, or a station seen during a
 * failed authentication would show up as a client. */
static void health_clients(void *dev)
{
	static struct wifi_ui_client cur[WIFI_UI_MAX_CLIENTS];

	led_clients = dev ? wifi_ui_get_clients(dev, cur, WIFI_UI_MAX_CLIENTS) : 0;
}

/* ---------------- holders of the network buffers (lvwr_bufsnap.h) ---------------- */

extern void lvwr_bufsnap_start(void (*take)(unsigned int, unsigned int, unsigned int));
extern unsigned int net_ipq_len(void);
extern void lvwr_eth_get_bufhold(unsigned int *rx_ring, unsigned int *tx_busy, unsigned int *snd0,
	unsigned int *snd1);

static struct lvwr_bufsnap snap_kept;
static unsigned int snap_printed;	/* episode of the last line */
static void *snap_dev;				/* ra0, looked up by the supervision thread */

/* called inside a cluster allocation with the scheduler locked: copies counters, nothing else */
static void health_bufsnap_take(unsigned int cl, unsigned int mb, unsigned int episode)
{
	static struct wifi_ui_bufhold w;	/* not on the stack of the allocating thread */
	unsigned int rx = 0;
	int i;

	if (!lvwr_snap_keep(&snap_kept, cl, episode, snap_printed))
		return;
	if (!wifi_ui_get_bufhold(snap_dev, &w))
		memset(&w, 0, sizeof(w));
	lvwr_eth_get_bufhold(&rx, &snap_kept.eth_ring, &snap_kept.eth_snd[0], &snap_kept.eth_snd[1]);
	snap_kept.valid = 1;
	snap_kept.episode = episode;
	snap_kept.at = uptime_s();
	snap_kept.cl = cl;
	snap_kept.mb = mb;
	snap_kept.rx = w.rx_ring + rx;
	snap_kept.reorder = w.reorder;
	for (i = 0; i < 3; i++)
		snap_kept.group[i] = w.group[i];
	snap_kept.asleep = w.asleep;
	snap_kept.asleep_max = w.asleep_max;
	snap_kept.uplink = w.uplink;
	snap_kept.awake = w.awake;
	snap_kept.radio = w.radio;
	snap_kept.ipq = net_ipq_len();
	for (i = 0; i < 4; i++)
		snap_kept.fifo[i] = w.fifo[i];
}

/* every round: arms the reading at the first one, then prints what an allocation has left */
static void health_bufsnap(void *dev, unsigned long up)
{
	static int armed;
	static unsigned int lines;
	static unsigned long last;
	static struct lvwr_bufsnap s;
	char line[LVWR_SNAP_LINE];

	snap_dev = dev;
	if (!armed) {
		armed = 1;
		lvwr_bufsnap_start(health_bufsnap_take);
	}
	if (!lvwr_snap_due(up, last, lines))
		return;
	cyg_scheduler_lock();	/* the allocations write it */
	s = snap_kept;
	/* the episode may still be climbing: left for a later round, where a higher one replaces it */
	if (s.valid && uptime_s() - s.at < LVWR_SNAP_AGE_S)
		s.valid = 0;
	if (s.valid) {
		snap_kept.valid = 0;
		snap_printed = s.episode;
	}
	cyg_scheduler_unlock();
	if (!s.valid)
		return;
	lines++;
	last = up;
	lvwr_snap_format(line, sizeof(line), &s, uptime_s());
	diag_printf("%s\n", line);
}

/* network buffer peaks and drops since start, which the check of the current use (every 30 s)
 * misses: an event is due when the drop counter grew, or when the peak reaches BUF_PEAK_MIN
 * percent and then every BUF_PEAK_STEP points more; at most one every BUF_PEAK_QUIET rounds */
#define BUF_PEAK_MIN	70
#define BUF_PEAK_STEP	10
#define BUF_PEAK_QUIET	10
struct buf_peak { unsigned long drops; unsigned int next, quiet; };

/* an event carried this peak and drop count: they are not due again */
static void health_buf_reported(struct buf_peak *b, unsigned int peak, unsigned long drops)
{
	b->drops = drops;
	if (peak >= (b->next ? b->next : BUF_PEAK_MIN))
		b->next = peak + BUF_PEAK_STEP;
	b->quiet = BUF_PEAK_QUIET;
}

/* the higher of the two peaks since start, in percent of its pool, and which pool it is:
 * "headers" (mbufs) or "packets" (clusters), the words of the status page */
static unsigned int health_buf_worst(unsigned int mb_total, unsigned int mb_peak,
	unsigned int cl_total, unsigned int cl_peak, const char **pool)
{
	unsigned int mb = mb_total ? mb_peak * 100 / mb_total : 0;
	unsigned int cl = cl_total ? cl_peak * 100 / cl_total : 0;

	*pool = mb > cl ? "headers" : "packets";
	return mb > cl ? mb : cl;
}

static int health_buf_peak(struct buf_peak *b, unsigned int peak, unsigned long drops)
{
	unsigned int next = b->next ? b->next : BUF_PEAK_MIN;

	if (b->quiet)
		b->quiet--;
	if (b->quiet || (drops == b->drops && peak < next))
		return 0;
	health_buf_reported(b, peak, drops);
	return 1;
}

/* one log line every BUF_LOG_ROUNDS rounds (1 hour) with the cluster memory in use, its peak
 * (bytes in, KB out) and the failed allocations since start (mbufs: "times full"; clusters), the group frames the bridge did
 * not repeat (all, and among them the ARP, EAPOL, DHCP and ND ones: "mc held"), the mbuf memory
 * ("headers") in use and its peak, then the Wi-Fi frames waiting in
 * the reordering lists, the blocks left, the frames released by the timeout and whether the
 * uplink aggregates ("-": no uplink), the received frames discarded on ra0 since start, the times
 * the receive FIFO of the radio was full and the
 * stations in the radio table, then a second line with the discarded frames by reason and how busy
 * the channel is, to follow them over time in a downloaded log; no event */
#define BUF_LOG_ROUNDS	120

static void health_buf_log(unsigned int used, unsigned int total, unsigned int peak,
	unsigned int mb_used, unsigned int mb_total, unsigned int mb_peak,
	unsigned long drops, unsigned long cl_drops, const struct wifi_ui_reorder *r)
{
	static unsigned int round;
	unsigned long known = r->rx_dup + r->rx_unknown + r->rx_refused + r->rx_short;
	char busy[32] = "";
	extern unsigned long lvwr_mc_held, lvwr_mc_held_prio;	/* bridge.c */

	if (++round < BUF_LOG_ROUNDS)
		return;
	round = 0;
	diag_printf("health: net buffers %u/%u KB, peak %u KB, %lu times full, %lu cluster failures, %lu/%lu mc held; headers %u/%u KB, peak %u KB; reorder %u held, %u free, %u timed out, uplink BA %s; ra0 rx dropped %lu, radio rx fifo full %lu, %u stations\n",
		used / 1024, total / 1024, peak / 1024, drops, cl_drops, lvwr_mc_held, lvwr_mc_held_prio,
		mb_used / 1024, mb_total / 1024, mb_peak / 1024, r->held, r->free, r->timeout,
		r->uplink_ba < 0 ? "-" : r->uplink_ba ? "yes" : "no",
		r->rx_drops, r->rx_fifo_full, r->entries);
	if (r->chan_busy >= 0)
		snprintf(busy, sizeof(busy), "; channel busy %d%%", r->chan_busy);
	/* the counters are read while the driver updates them: no negative rest */
	diag_printf("health: ra0 rx dropped detail: %lu duplicate, %lu unknown sender, %lu refused, %lu short, %lu other%s\n",
		r->rx_dup, r->rx_unknown, r->rx_refused, r->rx_short,
		r->rx_drops > known ? r->rx_drops - known : 0, busy);
	/* the peaks are zero only before any frame has been queued */
	if (r->tx_peak[0] || r->tx_peak[1] || r->tx_peak[2] || r->tx_peak[3] || r->tx_ring_full)
		diag_printf("health: tx queues BE/BK/VI/VO: full %lu/%lu/%lu/%lu, over quota %lu/%lu/%lu/%lu, peak %u/%u/%u/%u; %lu EAPOL/DHCP/ARP dropped, tx ring full %lu\n",
			r->tx_full[0], r->tx_full[1], r->tx_full[2], r->tx_full[3],
			r->tx_quota[0], r->tx_quota[1], r->tx_quota[2], r->tx_quota[3],
			r->tx_peak[0], r->tx_peak[1], r->tx_peak[2], r->tx_peak[3],
			r->tx_prio, r->tx_ring_full);
}

/* Failed handshake events are rate-limited per device: one device retrying with a wrong
 * password reports every few seconds and would push every other event out of the table, but
 * it must not silence a different device. The first report of a MAC goes out at once, the
 * following ones within WPSK_QUIET_S seconds are only counted, and the next event of that MAC
 * carries the count. A small table keeps the MACs; when it is full the entry untouched for the
 * longest time is replaced. Returns 1 if an event is due; *report is then the number of reports
 * held back for this MAC since its previous event */
#define WPSK_QUIET_S	300
#define WPSK_TAB	8
struct wpsk_ent {
	unsigned char mac[6];
	unsigned char used;
	unsigned long next_ok;	/* uptime from which an event is due again */
	unsigned long touched;	/* uptime of the last report */
	unsigned int skipped;
};

static int health_wpsk_allow(struct wpsk_ent *tab, int n, const unsigned char *mac, unsigned long up, unsigned int *report)
{
	struct wpsk_ent *e = NULL;
	int i;

	for (i = 0; i < n; i++)
		if (tab[i].used && !memcmp(tab[i].mac, mac, 6)) {
			e = &tab[i];
			break;
		}
	if (!e) {
		for (i = 0; i < n; i++)
			if (!tab[i].used) {
				e = &tab[i];
				break;
			}
		if (!e) {
			e = &tab[0];
			for (i = 1; i < n; i++)
				if (tab[i].touched < e->touched)
					e = &tab[i];
		}
		memcpy(e->mac, mac, 6);
		e->used = 1;
		e->next_ok = 0;
		e->skipped = 0;
	}
	e->touched = up;
	if (up < e->next_ok) {
		e->skipped++;
		return 0;
	}
	*report = e->skipped;
	e->skipped = 0;
	e->next_ok = up + WPSK_QUIET_S;
	return 1;
}

/* A MAC whose reports were held back and that has stopped: once its quiet period is over the
 * count is due even if no new report comes. Returns 1 and fills mac and *report (then cleared)
 * for the first such entry */
static int health_wpsk_flush(struct wpsk_ent *tab, int n, unsigned long up, unsigned char *mac, unsigned int *report)
{
	int i;

	for (i = 0; i < n; i++)
		if (tab[i].used && tab[i].skipped && up >= tab[i].next_ok) {
			memcpy(mac, tab[i].mac, 6);
			*report = tab[i].skipped;
			tab[i].skipped = 0;
			tab[i].next_ok = up + WPSK_QUIET_S;	/* the count is an event: the MAC is quiet again */
			return 1;
		}
	return 0;
}

/* Global cap on top of the per-MAC limit: many forged MACs would each be reported once and fill
 * the events list. At most WPSK_GLOBAL_MAX events per WPSK_GLOBAL_S seconds; the others stay on
 * the serial console. take=0 only asks whether one is free. Returns 1 if an event may go out.
 * The window is fixed, not sliding: up to twice the maximum can go out around its boundary */
#define WPSK_GLOBAL_MAX	3
#define WPSK_GLOBAL_S	300
struct wpsk_glob {
	unsigned long start;	/* uptime of the first event of the window */
	unsigned int n;		/* events in the window */
};

static int health_wpsk_global(struct wpsk_glob *g, unsigned long up, int take)
{
	if (g->n && up - g->start >= WPSK_GLOBAL_S)
		g->n = 0;
	if (g->n >= WPSK_GLOBAL_MAX)
		return 0;
	if (take) {
		if (!g->n)
			g->start = up;
		g->n++;
	}
	return 1;
}

/* failed Wi-Fi handshake reports queued by the driver (init/wpa_fail.c) */
static void health_wrong_psk(void)
{
	static struct wpsk_ent tab[WPSK_TAB];
	static struct wpsk_glob glob;
	unsigned char mac[6];
	unsigned int more;
	int bss;

	while (wpa_fail_take(mac, &bss)) {
		/* the global cap is asked first: a denied report must not use up the window of its MAC */
		if (!health_wpsk_global(&glob, uptime_s(), 0)) {
			diag_printf("Wi-Fi handshake failed from %02x:%02x:%02x:%02x:%02x:%02x on network %d (no event, too many devices)\n",
				mac[0], mac[1], mac[2], mac[3], mac[4], mac[5], bss + 1);
			continue;
		}
		if (!health_wpsk_allow(tab, WPSK_TAB, mac, uptime_s(), &more)) {
			diag_printf("Wi-Fi handshake failed from %02x:%02x:%02x:%02x:%02x:%02x on network %d (no event)\n",
				mac[0], mac[1], mac[2], mac[3], mac[4], mac[5], bss + 1);
			continue;
		}
		health_wpsk_global(&glob, uptime_s(), 1);
		if (more)
			health_event("Wi-Fi handshake failed from %02x:%02x:%02x:%02x:%02x:%02x on network %d (+%u more)",
				mac[0], mac[1], mac[2], mac[3], mac[4], mac[5], bss + 1, more);
		else
			health_event("Wi-Fi handshake failed from %02x:%02x:%02x:%02x:%02x:%02x on network %d",
				mac[0], mac[1], mac[2], mac[3], mac[4], mac[5], bss + 1);
	}
	/* held-back counts of devices that stopped retrying; a count blocked by the global cap stays
	 * pending and goes out in a later round */
	while (health_wpsk_global(&glob, uptime_s(), 0) && health_wpsk_flush(tab, WPSK_TAB, uptime_s(), mac, &more)) {
		health_wpsk_global(&glob, uptime_s(), 1);
		health_event("Wi-Fi handshake failed from %02x:%02x:%02x:%02x:%02x:%02x (+%u more)",
			mac[0], mac[1], mac[2], mac[3], mac[4], mac[5], more);
	}
}

static void health_resources(void)
{
	static int mem_low, buf_high;
	static unsigned long lstate_seen;
	static unsigned int lstate_quiet;
	static struct buf_peak buf_peak;
	struct wifi_ui_reorder ro;
	int buf_said = 0;
	static char stack_warned[16][24];
	static unsigned int stack_round;
	struct mallinfo mi = mallinfo();
	unsigned int mt, mu, mp, ct, cu, cp, pct, peak;
	const char *pool;
	unsigned long drops, cl_drops;
	cyg_handle_t th = 0;
	cyg_uint16 tid = 0;
	cyg_bool_t more;

	/* memory: little free space or a small largest free block (fragmentation) */
	if (!mem_low && (mi.maxfree < 64 * 1024 || mi.fordblks * 10 < mi.arena)) {
		mem_low = 1;
		health_event("Low memory: %d KB free, largest block %d KB", mi.fordblks / 1024, mi.maxfree / 1024);
	} else if (mem_low && mi.maxfree >= 128 * 1024 && mi.fordblks * 5 >= mi.arena) {
		mem_low = 0;
		health_event("Memory back to normal: %d KB free", mi.fordblks / 1024);
	}

	/* network buffers in use now (not the maximum since start) */
	net_buf_stats(&mt, &mu, &mp, &ct, &cu, &cp, &drops, &cl_drops);
	if (!wifi_ui_get_reorder(ra0_dev(), &ro)) {
		memset(&ro, 0, sizeof(ro));
		ro.uplink_ba = -1;
		ro.chan_busy = -1;
	}
	health_buf_log(cu, ct, cp, mu, mt, mp, drops, cl_drops, &ro);
	peak = health_buf_worst(mt, mp, ct, cp, &pool);
	pct = mt ? mu * 100 / mt : 0;
	if (ct && cu * 100 / ct > pct)
		pct = cu * 100 / ct;
	if (!buf_high && pct >= 70) {
		buf_high = 1;
		buf_said = 1;
		health_event("Network buffers at %u%% (peak %u%%), %lu times full", pct,
			peak, drops);
	} else if (buf_high && pct < 50) {
		buf_high = 0;
		buf_said = 1;
		health_event("Network buffers back to %u%% (peak %u%%), %lu times full", pct,
			peak, drops);
	}
	pct = peak;
	/* one buffer event a round: the check above, which carries peak and drops, or this one */
	if (buf_said)
		health_buf_reported(&buf_peak, pct, drops);
	else if (health_buf_peak(&buf_peak, pct, drops))
		health_event("Network buffers at %u%% peak since start (%s), %lu times full", pct, pool, drops);

	/* light state table full: entries were replaced since the last round; at most one event
	 * every 10 rounds (5 minutes) */
	if (lstate_quiet)
		lstate_quiet--;
	if (fr_lstate_full != lstate_seen) {
		if (!lstate_quiet) {
			health_event("State table full: %lu entries replaced", fr_lstate_full - lstate_seen);
			lstate_quiet = 10;
			lstate_seen = fr_lstate_full;
		}
	}

	/* stack: one warning per thread when it exceeds 85% (as the "Stack use" tile).
	 * Measuring scans every thread's stack: every 5 minutes (10 rounds), the first
	 * time at the first round */
	if (stack_round++ % 10)
		return;
	do {
		cyg_thread_info ti;
		int k, pctst;
		more = cyg_thread_get_next(&th, &tid);
		if (!th)
			break;
		if (!cyg_thread_get_info(th, tid, &ti) || !ti.stack_size || (ti.state & 16) || !ti.name)
			continue;
		pctst = (int)(ti.stack_used * 100 / ti.stack_size);
		if (pctst < 85)
			continue;
		for (k = 0; k < 16 && stack_warned[k][0] && strncmp(stack_warned[k], ti.name, 23); k++)
			;
		if (k < 16 && !stack_warned[k][0]) {
			strncpy(stack_warned[k], ti.name, 23);
			health_event("Stack of thread %s at %d%% (%u of %u bytes)", ti.name, pctst,
				(unsigned int)ti.stack_used, (unsigned int)ti.stack_size);
		}
	} while (more);
}

/* ---------------- sockets and radio ---------------- */

/* a counter that grew is reported at most once every GROW_QUIET rounds (5 minutes); what grew
 * in between is in the next report. A counter that went back (driver set up again) restarts */
#define GROW_QUIET	10
struct grow { unsigned long seen; unsigned int quiet; };

static int health_grew(struct grow *g, unsigned long count, unsigned long *more)
{
	if (count < g->seen)
		g->seen = 0;
	if (g->quiet)
		g->quiet--;
	if (g->quiet || count == g->seen)
		return 0;
	*more = count - g->seen;
	g->seen = count;
	g->quiet = GROW_QUIET;
	return 1;
}

/* 1: fewer than SOCK_LOW sockets free; -1: more than SOCK_OK free again; 0: no change */
#define SOCK_LOW	32
#define SOCK_OK		64
static int health_sock_low(int *low, unsigned int free_now)
{
	if (!*low && free_now < SOCK_LOW) {
		*low = 1;
		return 1;
	}
	if (*low && free_now > SOCK_OK) {
		*low = 0;
		return -1;
	}
	return 0;
}

/* no socket free for SOCK_OUT_ROUNDS rounds in a row (5 minutes) after the first hour: a
 * restart is due. The count starts again after that, so a refused restart is not repeated
 * at every round */
#define SOCK_OUT_ROUNDS	10
#define SOCK_OUT_MIN_UP	3600
static int health_sock_out(unsigned int *rounds, unsigned int free_now, unsigned long up)
{
	if (free_now) {
		*rounds = 0;
		return 0;
	}
	if (*rounds < SOCK_OUT_ROUNDS)
		(*rounds)++;
	if (*rounds < SOCK_OUT_ROUNDS || up <= SOCK_OUT_MIN_UP)
		return 0;
	*rounds = 0;
	return 1;
}

/* NAT table: a full table, or one host at its limit, makes new connections fail with no other
 * trace. One log line an hour and an event when refusals grow */
static void health_nat(void)
{
	static struct grow refusals;
	static unsigned int log_round;
	unsigned long inuse, maxuse, refused, more;

	nat_usage(&inuse, &maxuse, &refused);
	if (++log_round >= BUF_LOG_ROUNDS) {
		log_round = 0;
		diag_printf("health: NAT sessions %lu in use, %lu max, %lu refused\n", inuse, maxuse, refused);
	}
	if (health_grew(&refusals, refused, &more))
		health_event("NAT sessions refused: %lu (%lu since start), %lu in use", more, refused, inuse);
}

static void health_sockets(unsigned long up)
{
	static int low;
	static unsigned int out_rounds, log_round;
	static struct grow drops;
	unsigned int total, free_now, fails;
	unsigned long listen, more;
	int edge;

	net_sock_stats(&total, &free_now, &fails, &listen);
	if (!total)
		return;
	edge = health_sock_low(&low, free_now);
	if (edge > 0)
		health_event("Only %u of %u sockets free (%u refused)", free_now, total, fails);
	else if (edge < 0)
		health_event("Sockets free again: %u of %u", free_now, total);
	if (++log_round >= BUF_LOG_ROUNDS) {
		log_round = 0;
		diag_printf("health: sockets %u/%u free, %u times none, %lu listen drops\n", free_now, total,
			fails, listen);
	}
	if (health_grew(&drops, listen, &more))
		diag_printf("health: %lu connection requests dropped (%lu since start), sockets %u/%u free\n",
			more, listen, free_now, total);

	if (!health_sock_out(&out_rounds, free_now, up))
		return;
	health_event("Restarting: no free socket for 5 min");
	/* the mon thread applies the rules of every restart (firmware install, settings save) */
	restart_reason_set(RR_SOCKETS, 0);
	mon_snd_cmd(MON_CMD_REBOOT);
}

/* the "radio" member of the status JSON, only when a counter is not zero */
static void health_radio_format(const struct wifi_ui_radio *r, char *out, int len)
{
	unsigned int any = r->pse_resets | r->pse_fails | r->dma_resets | r->dma_fails;
	int i, n;

	out[0] = 0;
	for (i = 0; i < WIFI_UI_RADIO_BSS; i++)
		any |= r->bcn_recovery[i];
	if (!any)
		return;
	n = snprintf(out, len, ",\"radio\":{\"bcn\":[");
	for (i = 0; i < WIFI_UI_RADIO_BSS && n < len; i++)
		n += snprintf(out + n, len - n, "%s%u", i ? "," : "", r->bcn_recovery[i]);
	if (n < len)
		n += snprintf(out + n, len - n, "],\"pse\":%u,\"pse_fail\":%u,\"dma\":%u,\"dma_fail\":%u}",
			r->pse_resets, r->pse_fails, r->dma_resets, r->dma_fails);
	if (n >= len)
		out[0] = 0;	/* never half a member */
}

/* for the status page (CGI) */
void health_radio_json(char *out, int len)
{
	struct wifi_ui_radio r;
	void *dev = ra0_dev();

	out[0] = 0;
	if (dev && wifi_ui_get_radio(dev, &r))
		health_radio_format(&r, out, len);
}

/* the beacons are still blocked after RADIO_STALL_RESETS radio resets: one restart from software,
 * which is known to cure it. Soon after a start (the stall is there from the start and the unit is
 * of little use meanwhile), but at most one every RADIO_RESTART_GAP: in the same run by the time of
 * the last request (refused restarts too), across restarts by the reason of the last one. Only the
 * reason survives a restart, so after any restart nobody asked for (this one included, or a crash
 * or a watchdog that came in between) the whole gap has to pass in the new run: no loop */
#define RADIO_STALL_RESETS	2
#define RADIO_STALL_MIN_UP	240
#define RADIO_RESTART_GAP	7200
struct radio_stall { int asked; unsigned long at; };

/* 1 when the last start was a power on, somebody's doing or the planned daily restart */
static int health_by_hand(int reason)
{
	return reason == RR_POWER_ON || reason == RR_REQUESTED || reason == RR_BUTTON ||
		reason == RR_INSTALL || reason == RR_GROUP || reason == RR_RAM_TEST ||
		reason == RR_SCHEDULED;
}

static int health_radio_stall(struct radio_stall *s, int stalled, unsigned int resets, unsigned long up, int last_reason)
{
	if (!stalled || resets < RADIO_STALL_RESETS)
		return 0;
	if (up < (health_by_hand(last_reason) ? RADIO_STALL_MIN_UP : RADIO_RESTART_GAP))
		return 0;
	if (s->asked && up - s->at < RADIO_RESTART_GAP)
		return 0;
	s->asked = 1;
	s->at = up;
	return 1;
}

/* one event when the driver has reset the radio; the driver itself only counts, since its
 * recovery can run at interrupt time */
/* the driver could not bring a stuck radio back in this many checks in a row (30 s each) */
#define RADIO_FAIL_ROUNDS	4

static void health_radio(unsigned long up)
{
	static struct grow resets, flushes;
	static unsigned long fails_seen;
	static int failing;
	static struct radio_stall stall;
	unsigned long fails;
	struct wifi_ui_radio r;
	void *dev = ra0_dev();
	unsigned long more, bcn = 0;
	int i;

	if (!dev || !wifi_ui_get_radio(dev, &r))
		return;
	for (i = 0; i < WIFI_UI_RADIO_BSS; i++)
		bcn += r.bcn_recovery[i];
	/* beacon queue flushes leave no other trace: a log line only, not to fill the events */
	if (health_grew(&flushes, bcn, &more)) {
		char v[CFG_STR_MAX_SZ + 1], nets[WIFI_UI_RADIO_BSS * 20];
		int bss, n = 0;

		v[0] = 0;
		CFG_get_str(CFG_WLN_BssidNum, v);
		bss = atoi(v);
		nets[0] = 0;
		for (i = 0; i < WIFI_UI_RADIO_BSS; i++)
			if (i < bss || r.bcn_recovery[i])
				n += snprintf(nets + n, sizeof(nets) - n, "net%d %u, ", i + 1, r.bcn_recovery[i]);
		diag_printf("health: beacon flushes +%lu (%stotal %lu)\n", more, nets, bcn);
	}
	/* only a restart is left; never in the first hour, the first two after a restart nobody asked */
	fails = (unsigned long)r.pse_fails + r.dma_fails;
	failing = fails > fails_seen ? failing + 1 : 0;
	fails_seen = fails;
	if (failing >= RADIO_FAIL_ROUNDS &&
		up >= (health_by_hand(restart_reason_last(0)) ? 3600 : RADIO_RESTART_GAP)) {
		failing = 0;
		health_event("Restarting: the Wi-Fi radio reset keeps failing (PSE %u, DMA %u failed)",
			r.pse_fails, r.dma_fails);
		restart_reason_set(RR_RADIO, (int)fails);
		mon_snd_cmd(MON_CMD_REBOOT);
		return;
	}
	if (health_radio_stall(&stall, r.bcn_stall, r.stall_resets, up, restart_reason_last(0))) {
		health_event("Restarting: Wi-Fi beacons still blocked after %u radio resets", r.stall_resets);
		restart_reason_set(RR_RADIO, (int)r.pse_resets);
		mon_snd_cmd(MON_CMD_REBOOT);
		return;
	}
	if (!health_grew(&resets, (unsigned long)r.pse_resets + r.dma_resets, &more))
		return;
	health_event("Wi-Fi radio reset: PSE %u (%u failed), DMA %u (%u failed), beacon flushes %lu",
		r.pse_resets, r.pse_fails, r.dma_resets, r.dma_fails, bcn);
}

/* time for log lines: local time = uptime + base (0 until the time is known) */
static void health_clock(void)
{
	unsigned long t = wg_ecos_unix_time(0);
	static int synced;

	if (!t) {
		logbuf_set_clock(0);
		return;
	}
	logbuf_set_clock((long)(t + (unsigned long)((long)sched_tz() * 60) - uptime_s()));
	if (!synced) {
		int i;
		synced = 1;
		/* events recorded earlier: time derived from their uptime */
		cyg_scheduler_lock();
		for (i = 0; i < EV_MAX; i++)
			if (ev_tab[i].text[0] && !ev_tab[i].when)
				ev_tab[i].when = t - (uptime_s() - ev_tab[i].up);
		cyg_scheduler_unlock();
		health_event("Clock synchronized");
	}
}

/* called by the sched thread right after asking SNTP: log lines get the local time at
 * once instead of at the next 30 s round */
void health_clock_sync(void)
{
	health_clock();
}

void health_tick(void)
{
	unsigned long up = uptime_s();
	void *dev = ra0_dev();

	wd_alive(WD_SCHED);
	mon_snd_cmd(MON_CMD_ALIVE);		/* the mon thread answers with wd_alive(WD_MON) */
	/* one probe at a time: while the previous one has not run, the thread is late
	 * (no new slot, no wd_alive: a stuck thread must reach the watchdog limit instead
	 * of filling the timeout table (32 slots), which used to count as alive). Table full for
	 * other users: no check this time, but no restart either */
	if (!alarm_probe_pending) {
		static int full;	/* rounds in a row with the table full */
		alarm_probe_pending = 1;	/* before: the probe may run before timeout() returns */
		if (!timeout((timeout_fun *)health_alarm_probe, 0, 1)) {
			alarm_probe_pending = 0;
			/* a hung alarm thread never retires its entries, so the table stays full:
			 * full for 10 rounds (5 minutes) in a row counts as not alive */
			if (++full < 10)
				wd_alive(WD_NETALARM);
			else if (full == 10)
				diag_printf("health: timeout table full for 5 minutes\n");
		} else
			full = 0;
	}
	LAN_dhcp_watch();	/* LAN DHCP retries still scheduled */
	health_started();	/* no event yet since the start */
	health_clock();
	health_uplink(dev, up);
	health_clients(dev);
	health_wrong_psk();
	health_resources();
	health_bufsnap(dev, up);
	health_sockets(up);
	health_nat();
	health_radio(up);
	{
		/* 64-bit interface totals (lib/net_stat.c): fold before a 32-bit wrap */
		extern void netif_totals_update(void);
		netif_totals_update();
	}
}
