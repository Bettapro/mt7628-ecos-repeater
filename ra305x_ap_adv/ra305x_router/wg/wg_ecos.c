/* WireGuard client inside the MT7628KN extender firmware: configuration,
 * device key, clock (SNTP), handshake timers and the UDP side of wg0.
 *
 * One peer, initiator only. Settings (SYS_WG_*) are read at boot; the web
 * interface saves and restarts. The device key (SYS_WG_KEY) is generated on
 * the device, erased by a factory reset (a new one is made at the next
 * boot); only the public key is shown. */
#include <cyg/kernel/kapi.h>
#include <network.h>
#include <arpa/inet.h>
#include <sys/select.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <cfg_def.h>
#include <cfg_id.h>
#include <cfg_net.h>
#include "wg_proto.h"
#include "wg_ecos.h"
#include "wg_time.h"
#include "wg_sntp_budget.h"
#include "wg_transport.h"
#include <time_server.h>
#include <health.h>	/* wd_alive */
#include <restart_reason.h>
#include "c25519.h"
#include "util.h" /* dns_resolve, tcp_open, unhex32 */
#include "sys.h"
#include "tls13.h"
#include "ws.h"
#include "crypto_ecos.h"
#include <group.h>	/* group_cfg_lock */

extern int CFG_get_str(int id, char *val);
extern int CFG_set_str(int id, char *val);
extern int CFG_commit(int id);
extern int CFG_save_user(void);
extern int CFG_unsaved_changes(void);
extern long x_getrandom(void *b, size_t n);     /* crypto entropy pool */
extern cyg_bool_t netif_alias_cfg(const char *intf, struct ip_set *setp);
extern void CFG_get_mac(int id, char *dp);

#define REKEY_AFTER     120  /* s: start a new handshake */
#define REJECT_AFTER    180  /* s: stop using a session */
#define REKEY_TIMEOUT   5    /* s: retry an unanswered initiation */
#define SILENCE_REKEY   15  /* s: data sent and nothing back: start a new handshake */
#define SILENCE_RETRY   90  /* s: retried this long, then only the timers above */
#define WSS_SNTP_TRIES  3   /* wss: network time asked this many times before connecting without it */
#define WSS_TIME_RETRY  300 /* s: wss without the time: a new connection asks the server again */

static volatile int state = WG_OFF;
static char status[128] = "Disabled";
static char pub_b64[45];
static int have_key;

static wg_state wg;
static cyg_mutex_t lock;
static cyg_sem_t tx_wake;
static int sock = -1;
static struct sockaddr_in peer_addr;
static unsigned keepalive;
static long sess_time = -1, init_time = -1, last_tx;
/* uptime of the first data sent since the peer was last heard; -1 = nothing waiting */
static long unanswered = -1;
static uint64_t last_tai_ns;
static unsigned long clock_base_unix;
static long clock_base_up; /* unix = base_unix + (uptime - base_up), modulo 2^32 */
static int clock_server; /* the time is the WSS server's: SNTP is still wanted */
extern const unsigned int sys_build_time; /* init/version.c */
static int if_attached; /* wg0 is in the interface list: it cannot be attached again */
static int if_ready; /* wg0 has its address */

static cyg_handle_t rx_handle, tx_handle;
static cyg_thread rx_obj, tx_obj;
#define TX_BUF_LEN 1600
/* Thread stacks and packet buffers, allocated by the boot thread only when
 * the tunnel starts (nothing is taken while WireGuard is disabled) and never
 * freed: the threads run until the next restart. */
struct wg_io {
	/* rx also runs the TLS handshake (X25519, Ed25519, SHA-512) for wss */
	char rx_stack[16384], tx_stack[8192];
	unsigned char rx_buf[1600], rx_plain[1600], tx_plain[1500], tx_buf[TX_BUF_LEN];
};
static struct wg_io *io;

static long uptime(void) { return (long)(cyg_current_time() / 100); }

static char wss_error[160]; /* last WSS problem, kept after a fallback to UDP */
const char *wg_ecos_wss_error(void) { return wss_error; }

/* Watchdog: with SYS_WG_WATCHDOG minutes > 0, restart the device when the
 * tunnel has had no session for that long (counted from start-up or from the
 * last connected moment). A restart retries everything from scratch (uplink,
 * DHCP, DNS, WSS) and needs nobody on site. Never in the first hour after
 * start, like the other watchdogs: a server that stays unreachable must not
 * restart the unit, and cut its clients, every few minutes. */
static long wd_ok;          /* uptime of the last moment with a session */
static int wd_minutes, wd_fired;
static void watchdog_tick(void)
{
	long now = (long)(cyg_current_time() / 100);
	if (!wd_minutes || wd_fired) return;
	if (state == WG_CONNECTED) { wd_ok = now; return; }
	if (now - wd_ok >= (long)wd_minutes * 60 && now >= 3600) {
		wd_fired = 1;
		diag_printf("wg: no session for %d minutes, restarting (watchdog)\n", wd_minutes);
		restart_reason_set(RR_WG, wd_minutes);
		mon_snd_cmd(MON_CMD_REBOOT);
	}
}
int wg_ecos_watchdog_minutes(void) { return wd_minutes; }

static void set_status(int s, const char *m)
{
	if (!strncmp(m, "WSS:", 4)) { strncpy(wss_error, m, sizeof wss_error - 1); wss_error[sizeof wss_error - 1] = 0; }
	state = s;
	strncpy(status, m, sizeof status - 1);
	status[sizeof status - 1] = 0;
	diag_printf("wg: %s\n", status);
}

int wg_ecos_state(void) { return state; }
const char *wg_ecos_status(void) { return status; }
int wg_ecos_public_key(char b64[45]) { if (!have_key) { b64[0] = 0; return -1; } memcpy(b64, pub_b64, 45); return 0; }
long wg_ecos_handshake_age(void) { long t = sess_time; return t < 0 ? -1 : uptime() - t; }
void wg_ecos_counters(unsigned long *rx, unsigned long *tx) { wg_if_counters(rx, tx); }

/* ------------------------------------------------------------ base64 */

static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

int wg_b64_decode32(unsigned char out[32], const char *s)
{
	unsigned long acc = 0;
	int bits = 0, n = 0, i;
	if (!s || strlen(s) != 44 || s[43] != '=') return -1;
	for (i = 0; i < 43; i++) {
		const char *p = strchr(B64, s[i]);
		if (!p || !*p) return -1;
		acc = (acc << 6 | (unsigned long)(p - B64)) & 0xffffff;
		bits += 6;
		if (bits >= 8) {
			bits -= 8;
			if (n == 32) return -1;
			out[n++] = (unsigned char)(acc >> bits);
		}
	}
	return n == 32 ? 0 : -1;
}

void wg_b64_encode32(char out[45], const unsigned char in[32])
{
	int i, o = 0;
	for (i = 0; i < 30; i += 3) {
		unsigned long v = (unsigned long)in[i] << 16 | in[i + 1] << 8 | in[i + 2];
		out[o++] = B64[v >> 18 & 63]; out[o++] = B64[v >> 12 & 63];
		out[o++] = B64[v >> 6 & 63];  out[o++] = B64[v & 63];
	}
	{
		unsigned long v = (unsigned long)in[30] << 16 | in[31] << 8;
		out[o++] = B64[v >> 18 & 63]; out[o++] = B64[v >> 12 & 63];
		out[o++] = B64[v >> 6 & 63];  out[o++] = '=';
	}
	out[o] = 0;
}

/* ------------------------------------------------------------ clock */

/* SNTP (RFC 4330) against pool.ntp.org: transmit timestamp of the reply. */
/* One server: 0 if it answered and the time is set. start: tick count at the start of
 * the attempt; the receive timeout is cut to what is left of WG_SNTP_BUDGET_TICKS. */
static int sntp_ask(const char *server, const char **why, cyg_tick_count_t start)
{
	uint8_t ip[4], pkt[48];
	struct sockaddr_in a;
	struct timeval tv;
	long sec, usec;
	int fd, n;
	unsigned long nu;

	*why = "name not resolved (DNS)";
	if (dns_resolve(server, ip)) return -1;
	/* dns_resolve (crypto/util.c) has its own timeout, up to 3 x 2 s: it cannot be cut here,
	 * so the budget is checked again afterwards */
	if (!wg_sntp_rcv_timeout(wg_sntp_left((unsigned long)start, (unsigned long)cyg_current_time(), WG_SNTP_BUDGET_TICKS), &sec, &usec)) {
		*why = "time budget used up";
		return -1;
	}
	tv.tv_sec = sec;
	tv.tv_usec = usec;
	*why = "no answer";
	fd = socket(AF_INET, SOCK_DGRAM, 0);
	if (fd < 0) return -1;
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
	memset(&a, 0, sizeof a);
	a.sin_len = sizeof a;
	a.sin_family = AF_INET;
	a.sin_port = htons(123);
	memcpy(&a.sin_addr, ip, 4);
	memset(pkt, 0, sizeof pkt);
	pkt[0] = 0x23; /* LI 0, version 4, client */
	sendto(fd, pkt, sizeof pkt, 0, (struct sockaddr *)&a, sizeof a);
	n = recv(fd, pkt, sizeof pkt, 0);
	close(fd);
	if (wg_sntp_parse(pkt, n, &nu))
		return -1;
	{
		/* both values together: other threads compute the time from the pair */
		long nb = uptime(), d;
		unsigned long old = 0;
		if (clock_base_unix)
			old = clock_base_unix + (unsigned long)(nb - clock_base_up);
		cyg_scheduler_lock();
		clock_base_unix = nu;
		clock_base_up = nb;
		clock_server = 0;
		cyg_scheduler_unlock();
		d = wg_time_diff(nu, old);
		if (old && (d > 2 || d < -2))
			diag_printf("time: clock corrected by %ld s\n", d);
	}
	return 0;
}

/* SNTP with fallback servers (a single packet to one server could leave the device
 * without the time for tens of minutes); the first failures are logged with the reason. */
static int sntp_sync(int feed_wd)
{
	static const char *const servers[] = { "pool.ntp.org", "time.google.com", "time.cloudflare.com" };
	static int failures;
	const char *why = "";
	char own[TIME_SERVER_MAX + 1] = "";
	unsigned int i;

	/* The whole attempt is limited to WG_SNTP_BUDGET_TICKS (a server in progress may overrun
	 * it by its DNS time). feed_wd is 1 only when called on the sched thread (via
	 * wg_ecos_unix_time, init/sched.c): that thread feeds WD_SCHED after every server. The
	 * WireGuard thread passes 0: it must not feed the watchdog of a sched thread that may be stuck. */
	cyg_tick_count_t start = cyg_current_time();

	/* the server of the settings first. The built-in ones then get the whole budget again:
	 * a dead server or name in the settings must not leave the device without the time */
	CFG_get_strn(CFG_SYS_NTPSRV, own, sizeof own);
	if (own[0]) {
		int r = sntp_ask(own, &why, start);
		if (feed_wd)
			wd_alive(WD_SCHED);
		if (r == 0)
			return 0;
		start = cyg_current_time();
	}

	for (i = 0; i < sizeof(servers) / sizeof(servers[0]); i++) {
		int r;
		if (wg_sntp_left((unsigned long)start, (unsigned long)cyg_current_time(), WG_SNTP_BUDGET_TICKS) <= 0) {
			why = "time budget used up";
			break;
		}
		r = sntp_ask(servers[i], &why, start);
		if (feed_wd)
			wd_alive(WD_SCHED);
		if (r == 0)
			return 0;
	}
	if (failures++ < 5)
		diag_printf("time: SNTP failed (%s from %s and the others)\n", why, own[0] ? own : servers[0]);
	return -1;
}

static void boot_reap(void);
static void seed_renew(int delayable);

/* the saved seed is renewed once the device has been up for an hour (SEED_RENEW_AFTER s),
 * not at every boot: in a restart loop every boot used to write the settings to flash */
#define SEED_RENEW_AFTER 3600
static volatile int seed_renew_pending;

/* UNIX time from SNTP, unsigned 32 bit, valid until 2106 (0 while unknown); with sync, asks SNTP when unknown.
 * Shared with the network schedule (init/sched.c). */
unsigned long wg_ecos_unix_time(int sync)
{
	/* the tick clock drifts (a few seconds a day): synchronized again every 6 hours,
	 * keeping the current time when SNTP does not answer */
	static long last_sync;
	unsigned long bu;
	long u, bb;
	boot_reap();
	if (sync && seed_renew_pending && uptime() >= SEED_RENEW_AFTER) {
		seed_renew_pending = 0;
		seed_renew(1);
	}
	if (sync && (!clock_base_unix || clock_server || uptime() - last_sync >= 6 * 3600)) {
		int was = clock_base_unix != 0 && !clock_server;
		last_sync = uptime();
		if (sntp_sync(1) == 0 && !was) diag_printf("time: clock synchronized\n");
	}
	cyg_scheduler_lock();
	bu = clock_base_unix;
	bb = clock_base_up;
	cyg_scheduler_unlock();
	u = uptime();
	return bu ? bu + (unsigned long)(u - bb) : 0;
}

/* Strictly increasing TAI64N, as the responder rejects replays. */
static void timestamp(uint8_t out[12])
{
	uint64_t ns = ((uint64_t)(unsigned long)(clock_base_unix + (unsigned long)(uptime() - clock_base_up))) * 1000000000ULL
	              + (uint64_t)(cyg_current_time() % 100) * 10000000ULL;
	if (ns <= last_tai_ns) ns = last_tai_ns + 1;
	last_tai_ns = ns;
	wg_tai64n(out, ns / 1000000000ULL, (uint32_t)(ns % 1000000000ULL));
}

/* A network that lets only TCP 443 out blocks NTP too: the Date header of the WSS server's
 * answer then gives the time. Only call after tls_handshake, which has proved that the server
 * holds the pinned key. SNTP wins: the server's time is used only until SNTP answers. A later
 * correction cannot take the handshake timestamps back (timestamp() above). */
static void server_time(const unsigned char *head, size_t len)
{
	unsigned long t;
	int was = clock_base_unix != 0;

	if (was && !clock_server) return;
	if (wg_http_date(head, len, &t) || !wg_date_plausible(t, sys_build_time)) {
		if (!was) diag_printf("wg: no usable Date from the WSS server (missing, before the build or over 10 years after it)\n");
		return;
	}
	cyg_scheduler_lock();
	if (!clock_base_unix || clock_server) { /* SNTP may have answered meanwhile */
		clock_base_unix = t;
		clock_base_up = uptime();
		clock_server = 1;
	}
	cyg_scheduler_unlock();
	if (!was) diag_printf("wg: clock set from the WSS server\n");
}

/* ------------------------------------------------------------ tunnel */

/* wss transport: each WireGuard datagram is one binary WebSocket frame,
 * TLS 1.3 to the server pinned by its Ed25519 key (wstunnel v10 dialect).
 * Writers hold `lock`; the rx thread reads without it. A KeyUpdate answered
 * inside tls_read could race a write, but the server (rustls) never asks. */
static int wss, wss_fd = -1, wss_fails;
static char wss_host[80], wss_name[80], wss_path[96];
static char peer_host[80];  /* endpoint name, looked up again in UDP mode */
static uint8_t wss_key[32];
static unsigned wss_port;
/* TLS connection and WebSocket buffers: allocated by the boot thread only
 * for the wss transport and kept while UDP stands in for it (writers check
 * wss under the lock), as WSS is tried again later */
struct wss_io {
	tls_conn conn;
	uint8_t rx[4096], out[TX_BUF_LEN + 14];
	char req[640];
};
static struct wss_io *ws;
static size_t wss_rx_len;

static void send_raw(const unsigned char *b, size_t n)
{
	if (wss) {
		if (wss_fd >= 0 && tls_write(&ws->conn, ws->out, ws_frame(ws->out, 2, b, n))) {
			/* broken: the rx thread notices on its next read and reconnects */
			shutdown(wss_fd, SHUT_RDWR);
		}
	} else {
		sendto(sock, b, n, 0, (struct sockaddr *)&peer_addr, sizeof peer_addr);
	}
	last_tx = uptime();
}

/* TCP + TLS + WebSocket upgrade; 0, -1 (status says why) or -2 when the
 * server could not even be tried (name not resolved, no route) */
static int wss_connect(void)
{
	char *req = ws->req;
	char claims[96], m[160];
	uint8_t ip[4];
	struct sockaddr_in a;
	const char *err;
	long n, r;
	size_t i, end = 0;
	int fd, one = 1, recs = 0, ctl = 0;
	const char *why = "failed";
	char first[17];

	if (dns_resolve(wss_host, ip)) { set_status(WG_HANDSHAKE, "WSS: endpoint name not resolved"); return -2; }
	addr4(&a, ip, 443);
	a.sin_len = sizeof a;
	fd = socket(AF_INET, SOCK_STREAM, 0);
	if (fd < 0) {
		snprintf(m, sizeof m, "WSS: no free socket (errno %d)", errno);
		set_status(WG_HANDSHAKE, m);
		return -2;
	}
	{
		struct timeval tv = { 15, 0 };
		setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
		setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
		setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &one, sizeof one);
	}
	if (connect(fd, (struct sockaddr *)&a, sizeof a) < 0) {
		/* no route: the uplink is down, which says nothing about WSS */
		int no_route = errno == ENETUNREACH || errno == EHOSTUNREACH || errno == ENETDOWN || errno == EADDRNOTAVAIL;
		snprintf(m, sizeof m, "WSS: TCP connection to %s:443 failed (errno %d)", inet_ntoa(a.sin_addr), errno);
		set_status(WG_HANDSHAKE, m);
		close(fd);
		return no_route ? -2 : -1;
	}
	setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
	err = tls_handshake(&ws->conn, fd, wss_name, 0, 0, wss_key, x_now() + 30);
	if (err) {
		snprintf(m, sizeof m, "WSS: TLS failed (%s)", err);
		set_status(WG_HANDSHAKE, m);
		close(fd);
		return -1;
	}
	snprintf(claims, sizeof claims, "\",\"p\":{\"Udp\":{\"timeout\":null}},\"r\":\"127.0.0.1\",\"rp\":%u}", wss_port);
	n = ws_request(req, sizeof ws->req, wss_path, wss_name, claims);
	wss_rx_len = 0;
	if (n < 0 || tls_write(&ws->conn, (const uint8_t *)req, (size_t)n)) { why = "sending the request"; goto fail; }
	while (!end) {
		r = tls_read(&ws->conn, ws->rx + wss_rx_len, sizeof ws->rx - wss_rx_len);
		recs++;
		if (r < 0) { why = "no reply (timeout or closed)"; goto fail; }
		if (r == 0) ctl++;
		wss_rx_len += (size_t)r;
		for (i = 0; i + 4 <= wss_rx_len && !end; i++)
			if (!memcmp(ws->rx + i, "\r\n\r\n", 4)) end = i + 4;
		if (!end && wss_rx_len == sizeof ws->rx) { why = "reply too long"; goto fail; }
	}
	if (memcmp(ws->rx, "HTTP/1.1 101", 12)) {
		set_status(WG_HANDSHAKE, "WSS: WebSocket upgrade refused (check the path)");
		close(fd);
		return -1;
	}
	server_time(ws->rx, end);
	wss_rx_len -= end;
	memmove(ws->rx, ws->rx + end, wss_rx_len);
	{
		/* from now on reads wake up every second for the WireGuard timers */
		struct timeval tv = { 1, 0 };
		setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
	}
	memcpy(&peer_addr, &a, sizeof a);
	cyg_mutex_lock(&lock);
	wss_fd = fd;
	cyg_mutex_unlock(&lock);
	return 0;
fail:
	/* what came back, for the state's wss_error */
	for (i = 0; i < 16 && i < wss_rx_len; i++) first[i] = ws->rx[i] >= 32 && ws->rx[i] < 127 ? ws->rx[i] : '.';
	first[i] = 0;
	snprintf(m, sizeof m, "WSS: upgrade %s; %d records (%d control), %u bytes [%s]", why, recs, ctl, (unsigned)wss_rx_len, first);
	set_status(WG_HANDSHAKE, m);
	close(fd);
	return -1;
}

/* WSS did not give a session in time: try UDP, so the device stays
 * reachable through the tunnel. */
static int wss_to_udp(void)
{
	struct timeval tv = { 1, 0 };
	uint8_t ip[4];
	int s;
	if (dns_resolve(wss_host, ip)) return -1;
	s = socket(AF_INET, SOCK_DGRAM, 0);
	if (s < 0) return -1;
	setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
	cyg_mutex_lock(&lock);
	if (wss_fd >= 0) close(wss_fd);
	wss_fd = -1;
	memset(&peer_addr, 0, sizeof peer_addr);
	peer_addr.sin_len = sizeof peer_addr;
	peer_addr.sin_family = AF_INET;
	peer_addr.sin_port = htons((unsigned short)wss_port);
	memcpy(&peer_addr.sin_addr, ip, 4);
	sock = s;
	wss = 0;
	init_time = -1;
	cyg_mutex_unlock(&lock);
	/* wss is 0 for every writer now: wipe the TLS keys */
	memset(&ws->conn, 0, sizeof ws->conn);
	set_status(WG_HANDSHAKE, "No session over WSS in 3 minutes; trying UDP");
	diag_printf("wg: WSS gave up, falling back to UDP\n");
	return 0;
}

/* No session over UDP either: back to WSS, which the settings ask for. */
static void udp_to_wss(void)
{
	cyg_mutex_lock(&lock);
	if (sock >= 0) close(sock);
	sock = -1;
	wss = 1;
	init_time = -1;
	cyg_mutex_unlock(&lock);
	set_status(WG_HANDSHAKE, "No session over UDP in 3 minutes; trying WSS");
}

static void wss_drop(void)
{
	cyg_mutex_lock(&lock);
	if (wss_fd >= 0) close(wss_fd);
	wss_fd = -1;
	cyg_mutex_unlock(&lock);
}

/* next datagram into d: length, 0 after ~1 s without one, -1 if the
 * connection is gone */
static const char *wss_why = ""; /* which step of wss_recv gave up */
static long wss_up;              /* uptime when the WebSocket opened */

static long wss_recv(uint8_t *d, size_t cap)
{
	for (;;) {
		int op;
		size_t off, pl;
		long t = ws_parse(ws->rx, wss_rx_len, sizeof ws->rx, &op, &off, &pl), r;
		if (t < 0) { wss_why = "invalid WebSocket frame"; return -1; }
		if (t > 0) {
			r = -2;
			if (op == 2 && pl <= cap) { memcpy(d, ws->rx + off, pl); r = (long)pl; }
			if (op == 9) {
				cyg_mutex_lock(&lock);
				tls_write(&ws->conn, ws->out, ws_frame(ws->out, 0xA, ws->rx + off, pl));
				cyg_mutex_unlock(&lock);
			}
			if (op == 8) { wss_why = "server closed the WebSocket"; return -1; }
			wss_rx_len -= (size_t)t;
			memmove(ws->rx, ws->rx + t, wss_rx_len);
			if (r >= 0) return r;
			continue;
		}
		/* no select(): on this stack it reported data that was not there and
		 * the read then blocked; the socket has a 1 s receive timeout instead
		 * and an incomplete record is resumed on the next call */
		errno = 0;
		r = tls_read(&ws->conn, ws->rx + wss_rx_len, sizeof ws->rx - wss_rx_len);
		if (r == TLS_AGAIN) return 0;
		if (r < 0) { wss_why = r == TLS_CLOSED ? "server closed the connection" : "TLS read failed"; return -1; }
		wss_rx_len += (size_t)r;
	}
}

/* caller holds lock */
static void send_initiation(void)
{
	uint8_t rnd[32], ts[12], msg[WG_INIT_LEN];
	uint32_t index;
	x_getrandom(rnd, 32);
	x_getrandom(&index, 4);
	timestamp(ts);
	wg_make_initiation(&wg, msg, rnd, index, ts);
	memset(rnd, 0, sizeof rnd);
	send_raw(msg, sizeof msg);
	init_time = uptime();
	if (state != WG_CONNECTED) set_status(WG_HANDSHAKE, "Handshake sent; waiting for the peer");
}

static int session_usable(void)
{
	return wg.have_session && sess_time >= 0 && uptime() - sess_time < REJECT_AFTER;
}

static void tx_thread(cyg_addrword_t arg)
{
	int n;
	size_t m;
	(void)arg;
	for (;;) {
		cyg_semaphore_timed_wait(&tx_wake, cyg_current_time() + 100);
		while ((n = wg_if_dequeue(io->tx_plain, sizeof io->tx_plain)) != 0) {
			if (n < 0) continue;
			cyg_mutex_lock(&lock);
			if (session_usable()) {
				m = wg_encrypt(&wg, io->tx_plain, (size_t)n, io->tx_buf);
				send_raw(io->tx_buf, m);
				if (unanswered < 0) unanswered = uptime();
			}
			cyg_mutex_unlock(&lock);
		}
	}
}

/* UDP: the name may point to another address by now (DDNS). After 60 s without
 * a session it is looked up again, at most once a minute; a failed lookup keeps
 * the address in use. Rx thread only, called without the lock (the lookup
 * takes seconds). */
#define PEER_RESOLVE_AFTER 60
static long peer_ok, peer_tried; /* uptime: last session, last lookup */
static void peer_refresh(long now)
{
	uint8_t ip[4];
	if (wss || session_usable()) { peer_ok = now; return; }
	if (now - peer_ok < PEER_RESOLVE_AFTER || now - peer_tried < PEER_RESOLVE_AFTER) return;
	peer_tried = now;
	if (dns_resolve(peer_host, ip) || !memcmp(&peer_addr.sin_addr, ip, 4)) return;
	cyg_mutex_lock(&lock);
	memcpy(&peer_addr.sin_addr, ip, 4);
	init_time = -1; /* handshake with the new address right away */
	cyg_mutex_unlock(&lock);
	diag_printf("wg: endpoint address changed to %s\n", inet_ntoa(peer_addr.sin_addr));
}

static void rx_thread(cyg_addrword_t arg)
{
	struct timeval tv = { 1, 0 };
	long n, p, now, silent;
	wg_transport tr;
	int reach = 0, expired, r;
	int good = 0; /* a handshake was answered on this WSS connection */
	int new_path = 0; /* WSS just connected, no handshake on it yet */
	long init_sent = -1; /* uptime of the last initiation, answered or not */
	char m[128];
	(void)arg;

	if (!wss) setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
	peer_ok = uptime();
	wg_transport_start(&tr, uptime());
	for (;;) {
		/* first: the WSS branch below skips the rest of the loop while DNS or the server fail */
		watchdog_tick();
		/* ws: the settings ask for WSS, UDP only stands in and the two take turns */
		if (ws) {
			/* without the time only WSS can bring it, and UDP could not send a
			 * handshake: the turns wait for it */
			switch (wg_transport_step(&tr, uptime(), wss, state == WG_CONNECTED, reach && clock_base_unix)) {
			case WG_T_TO_UDP:
				wss_to_udp();
				break;
			case WG_T_TO_WSS:
				udp_to_wss();
				reach = wss_fails = 0;
				break;
			}
		}
		if (wss) {
			if (wss_fd < 0) {
				r = wss_connect();
				reach = r != -2;
				if (r) {
					cyg_thread_delay(wg_wss_wait(&wss_fails) * 100);
					continue;
				}
				good = 0;
				wss_up = uptime();
				/* one handshake even if the session is still good: the server learns the
				 * new path and its answer sets the status back to connected. At once, but
				 * not within REKEY_TIMEOUT of the last one if the connection keeps dropping */
				new_path = 1;
				init_time = init_sent;
				if (!clock_base_unix)
					set_status(WG_CLOCK, "WSS connected, but no usable time from the server; waiting for network time (SNTP)");
			}
			n = wss_recv(io->rx_buf, sizeof io->rx_buf);
			if (n < 0) {
				char why[160];
				snprintf(why, sizeof why, "WSS: connection lost (%s, errno %d, %ld s after opening); reconnecting",
				         wss_why, errno, uptime() - wss_up);
				wss_drop();
				set_status(WG_HANDSHAKE, why);
				if (good || uptime() - wss_up >= WSS_STABLE) {
					wss_fails = 0;
					reach = 0; /* until the next attempt shows otherwise */
				} else	/* a server that accepts and drops: as a failed attempt, also for the turns */
					cyg_thread_delay(wg_wss_wait(&wss_fails) * 100);
				continue;
			}
		} else {
			n = recv(sock, io->rx_buf, sizeof io->rx_buf, 0);
		}
		now = uptime();
		cyg_mutex_lock(&lock);
		wg_expire(&wg, now, REJECT_AFTER);
		if (n > 0) {
			switch (wg_msg_type(io->rx_buf, (size_t)n)) {
			case 2:
				if (!wg_consume_response(&wg, io->rx_buf, (size_t)n)) {
					sess_time = now;
					wg.born = now;
					init_time = -1;
					new_path = 0;
					good = 1;
					unanswered = -1;
					snprintf(m, sizeof m, wss ? "Connected to %s:%u (WSS)" : "Connected to %s:%u", inet_ntoa(peer_addr.sin_addr), ntohs(peer_addr.sin_port));
					set_status(WG_CONNECTED, m);
					/* confirm the session to the responder right away */
					send_raw(io->tx_buf, wg_encrypt(&wg, io->tx_plain, 0, io->tx_buf));
				}
				break;
			case 4:
				p = wg_decrypt(&wg, io->rx_buf, (size_t)n, io->rx_plain);
				if (p >= 0) unanswered = -1; /* a keepalive counts too */
				if (p > 0) {
					cyg_mutex_unlock(&lock);
					wg_if_input(io->rx_plain, (int)p);
					cyg_mutex_lock(&lock);
				}
				break;
			default:
				break; /* initiations and cookie replies are not handled */
			}
		}
		/* timers */
		/* a restarted peer has lost the session and drops our data without a word; its
		 * answer to data is at the latest a keepalive after 10 s */
		silent = unanswered < 0 ? 0 : now - unanswered;
		/* never a handshake without the time: its timestamp must not go back */
		if (clock_base_unix && (new_path || !wg.have_session || now - sess_time >= REKEY_AFTER || (silent >= SILENCE_REKEY && silent < SILENCE_REKEY + SILENCE_RETRY))) {
			if (init_time < 0 || now - init_time >= REKEY_TIMEOUT) {
				send_initiation();
				init_sent = now;
				new_path = 0;
			}
		}
		expired = 0;
		if (wg.have_session && sess_time >= 0 && now - sess_time >= REJECT_AFTER && state == WG_CONNECTED) {
			set_status(WG_HANDSHAKE, "Session expired; peer not answering handshakes");
			expired = wss;
		}
		/* still no time: connect again now and then (the server's clock may have been
		 * wrong, the TCP path may have died without a word) */
		if (wss && !clock_base_unix && now - wss_up >= WSS_TIME_RETRY) expired = 1;
		if (keepalive && session_usable() && now - last_tx >= (long)keepalive)
			send_raw(io->tx_buf, wg_encrypt(&wg, io->tx_plain, 0, io->tx_buf));
		cyg_mutex_unlock(&lock);
		if (expired) {
			/* the TCP path may have died without a word: a new connection before anything else */
			wss_drop();
			reach = wss_fails = 0;
		}
		peer_refresh(now);
	}
}

/* ------------------------------------------------------------ boot */

static int parse_cidr(const char *s, struct ip_set *set)
{
	char ip[20];
	const char *slash = strchr(s, '/');
	int bits;
	struct in_addr a;
	if (!slash || slash - s >= (int)sizeof ip) return -1;
	memcpy(ip, s, slash - s);
	ip[slash - s] = 0;
	bits = atoi(slash + 1);
	if (bits < 8 || bits > 32 || !inet_aton(ip, &a)) return -1;
	memset(set, 0, sizeof *set);
	set->ip = a.s_addr;
	set->netmask = htonl(bits == 32 ? 0xffffffffUL : ~(0xffffffffUL >> bits));
	return 0;
}

/* a new seed value, in the form it has in the settings */
static void seed_make(char val[48])
{
	uint8_t seed[32];
	x_getrandom(seed, 32);
	wg_b64_encode32(val, seed);
	memset(seed, 0, sizeof seed);
}

/* a new seed inside the settings a page request is about to save: no flash write of its own,
 * no event and no change of the settings revision. Until the full entropy collection the
 * saved one stays */
void wg_seed_for_save(void)
{
	char val[48];
	if (!crypto_entropy_ready()) return;
	seed_make(val);
	CFG_set_no_event(CFG_SYS_RND_SEED, val);
	memset(val, 0, sizeof val);
}

/* a new random seed saved with the settings (and with what else changed, such as a new key).
 * delayable: not while there are unsaved changes, which only an explicit save may write;
 * the renewal stays pending. A boot meanwhile still mixes timer jitter with the old seed. */
static void seed_renew(int delayable)
{
	char val[48];
	seed_make(val);
	/* the group lock: a save in the middle of a group package or a page POST would
	 * write their half-made changes */
	group_cfg_lock();
	if (delayable && CFG_unsaved_changes()) {
		seed_renew_pending = 1;
	} else {
		CFG_set_str(CFG_SYS_RND_SEED, val);
		CFG_commit(CFG_NO_EVENT);
		if (CFG_save_user()) diag_printf("wg: saving key/seed failed\n");
	}
	group_cfg_unlock();
}

/* attaches wg0 once, then sets its address until that succeeds */
static int if_setup(struct ip_set *addr)
{
	if (!if_attached) {
		cyg_mutex_init(&lock);
		cyg_semaphore_init(&tx_wake, 0);
		wg_if_attach(&tx_wake);
		if_attached = 1;
	}
	if (!if_ready && netif_alias_cfg("wg0", addr)) {
		extern void net_extra_nat_restore(void);
		extern void pf_nat_resync(void);
		extern void pf_fw_wg_up(void);
		if_ready = 1;
		net_extra_nat_restore();	/* NAT networks through the tunnel (init/net_extra.c) */
		pf_nat_resync();	/* port forwarding from the tunnel (init/port_fwd.c) */
		pf_fw_wg_up();	/* and its filter lines, after the NAT rules */
	}
	return if_ready;
}

/* device key and settings; with the tunnel enabled, starts the rx and tx threads */
static void boot(void)
{
	char val[256], host[80];
	uint8_t key[32], pub[32], peer[32], psk[32], ip[4];
	struct ip_set addr;
	int enabled, have_psk, port, tries, enabled_seed_dirty;
	unsigned char ip_mac[6];

	set_status(WG_STARTING, "Starting");
	/* entropy: saved seed, MAC, then timer jitter (about 5 s) */
	val[0] = 0;
	CFG_get_str(CFG_SYS_RND_SEED, val);
	crypto_entropy_add(val, strlen(val));
	CFG_get_mac(0, (char *)ip_mac);
	crypto_entropy_add(ip_mac, sizeof ip_mac);
	crypto_entropy_collect();
	enabled_seed_dirty = 0;

	val[0] = 0;
	CFG_get_str(CFG_SYS_WG_KEY, val);
	if (wg_b64_decode32(key, val)) {
		x_getrandom(key, 32);
		key[0] &= 248; key[31] = (key[31] & 127) | 64; /* X25519 clamping */
		wg_b64_encode32(val, key);
		CFG_set_str(CFG_SYS_WG_KEY, val);
		enabled_seed_dirty = 1;
	}
	x25519_base(pub, key);
	wg_b64_encode32(pub_b64, pub);
	have_key = 1;

	val[0] = 0;
	CFG_get_str(CFG_SYS_WG_EN, val);
	enabled = atoi(val) == 1;
	/* renew the seed so the next boot does not start from the same state: now when the
	 * new key is written anyway, else after an hour of uptime with the tunnel in use */
	if (enabled_seed_dirty)
		seed_renew(0);	/* the new key has to reach the flash */
	else if (enabled)
		seed_renew_pending = 1;
	else {
		/* a group node seals every message with x_getrandom nonces: its seed is renewed
		 * too, else every boot starts the pool from the same seed and MAC */
		char role[16];
		role[0] = 0;
		CFG_get_strn(CFG_SYS_GROUP_ROLE, role, sizeof role);
		if (!strcmp(role, "controller") || !strcmp(role, "member"))
			seed_renew_pending = 1;
	}
	if (!enabled) { memset(key, 0, sizeof key); set_status(WG_OFF, "Disabled"); return; }

	CFG_get_str(CFG_SYS_ADMPASS, val);
	if (!val[0]) { memset(key, 0, sizeof key); set_status(WG_ERROR, "Not started: set an admin password first"); return; }

	CFG_get_str(CFG_SYS_WG_PEER, val);
	if (wg_b64_decode32(peer, val)) { set_status(WG_ERROR, "Not started: invalid peer public key"); return; }
	val[0] = 0;
	CFG_get_str(CFG_SYS_WG_PSK, val);
	have_psk = val[0] && !wg_b64_decode32(psk, val);
	CFG_get_str(CFG_SYS_WG_ADDR, val);
	if (parse_cidr(val, &addr)) { set_status(WG_ERROR, "Not started: invalid tunnel address"); return; }
	CFG_get_strn(CFG_SYS_WG_HOST, host, sizeof host);
	CFG_get_str(CFG_SYS_WG_PORT, val);
	port = atoi(val);
	if (!host[0] || port < 1 || port > 65535) { set_status(WG_ERROR, "Not started: invalid endpoint"); return; }
	val[0] = 0;
	CFG_get_str(CFG_SYS_WG_TRANSPORT, val);
	wss = !strcmp(val, "wss");
	if (wss) {
		wss_port = (unsigned)port;
		strncpy(wss_host, host, sizeof wss_host - 1);
		wss_path[0] = wss_name[0] = 0;
		CFG_get_str(CFG_SYS_WG_WSS_PATH, val);
		strncpy(wss_path, val, sizeof wss_path - 1);
		CFG_get_str(CFG_SYS_WG_WSS_NAME, val);
		strncpy(wss_name, val[0] ? val : host, sizeof wss_name - 1);
		val[0] = 0;
		CFG_get_str(CFG_SYS_WG_WSS_KEY, val);
		if (wss_path[0] != '/' || unhex32(wss_key, val)) { set_status(WG_ERROR, "Not started: WSS needs a path and the server's Ed25519 key"); return; }
	}
	val[0] = 0;
	CFG_get_str(CFG_SYS_WG_WATCHDOG, val);
	wd_minutes = atoi(val);
	if (wd_minutes < 0 || wd_minutes > 1440) wd_minutes = 0;
	CFG_get_str(CFG_SYS_WG_KEEPALIVE, val);
	keepalive = (unsigned)atoi(val);
	if (keepalive > 3600) keepalive = 25;

	wg_init(&wg, key, peer, have_psk ? psk : 0);
	memset(key, 0, sizeof key);
	memset(psk, 0, sizeof psk);

	/* interface first, so the address and route exist even before the peer answers.
	 * A failed address setup is retried without limit: the tunnel watchdog only runs
	 * after it, so a permanent failure cannot restart the device over and over. Every try
	 * prints an error, so a lasting failure is tried rarely to keep the log readable */
	for (tries = 0; !if_setup(&addr); tries++) {
		if (!tries) set_status(WG_ERROR, "Could not configure wg0, retrying");
		cyg_thread_delay(tries < 6 ? 500 : tries < 9 ? 3000 : 30000);
	}
	wd_ok = uptime(); /* the watchdog time does not include the retries above */

	set_status(WG_CLOCK, "Waiting for network time (SNTP) and the endpoint address");
	for (tries = 0; ; tries++) {
		watchdog_tick();
		if (!clock_base_unix && sntp_sync(0) == 0) diag_printf("wg: clock synchronized\n");
		/* wss does not need the time to connect: where NTP is blocked the server's
		 * answer brings it (server_time) */
		if ((clock_base_unix || (wss && tries >= WSS_SNTP_TRIES - 1)) && !dns_resolve(host, ip)) break;
		cyg_thread_delay(tries < 6 ? 500 : 3000);
	}
	memset(&peer_addr, 0, sizeof peer_addr);
	peer_addr.sin_len = sizeof peer_addr;
	peer_addr.sin_family = AF_INET;
	peer_addr.sin_port = htons((unsigned short)port);
	memcpy(&peer_addr.sin_addr, ip, 4);
	strcpy(peer_host, host);

	if (!wss) {
		sock = socket(AF_INET, SOCK_DGRAM, 0);
		if (sock < 0) { set_status(WG_ERROR, "Could not open the UDP socket"); return; }
	}

	/* thread stacks and buffers (and the TLS connection for wss) only now
	 * that the tunnel starts; kept until the next restart */
	if (!io) io = malloc(sizeof *io);
	if (wss && !ws) ws = malloc(sizeof *ws);
	if (!io || (wss && !ws)) {
		diag_printf("wg: out of memory (%u bytes needed)\n", (unsigned)(sizeof(struct wg_io) + (wss ? sizeof(struct wss_io) : 0)));
		free(io); free(ws);
		io = 0; ws = 0;
		if (sock >= 0) { close(sock); sock = -1; }
		set_status(WG_ERROR, "Not started: out of memory");
		return;
	}

	cyg_thread_create(11, tx_thread, 0, "wg tx", io->tx_stack, sizeof io->tx_stack, &tx_handle, &tx_obj);
	cyg_thread_resume(tx_handle);
	cyg_thread_create(11, rx_thread, 0, "wg rx", io->rx_stack, sizeof io->rx_stack, &rx_handle, &rx_obj);
	cyg_thread_resume(rx_handle);
}

/* The boot thread ends after boot(): its stack comes from the heap and is
 * given back by boot_reap() once the thread has exited (a thread cannot
 * free the stack it runs on). */
#define BOOT_STACK 12288
static cyg_handle_t boot_handle;
static cyg_thread boot_obj;
static char *boot_stack;
static volatile int boot_done;

static void boot_thread(cyg_addrword_t arg)
{
	(void)arg;
	boot();
	boot_done = 1; /* last statement: the thread exits right after */
}

/* called from another thread (sched, every 30 s, via wg_ecos_unix_time) */
static void boot_reap(void)
{
	char *stk = 0;
	if (!boot_done || !boot_stack) return;
	cyg_scheduler_lock(); /* one caller deletes the thread and frees the stack */
	if (boot_stack && cyg_thread_delete(boot_handle)) {
		stk = boot_stack;
		boot_stack = 0;
	}
	cyg_scheduler_unlock();
	free(stk);
}

/* wg0 is created at start-up, not after the ~5 s entropy collection. Wi-Fi starts before
 * (init/main.c): in a bridge setup the NAT rules of the routed networks are loaded while
 * wg0 does not exist yet, so if_setup() adds the ones through the tunnel. Until then the
 * Internet traffic of those networks is dropped: there is no route to the tunnel
 * (ip_input.c). */
static void early_interface(void)
{
	char val[64];
	struct ip_set addr;
	val[0] = 0;
	CFG_get_strn(CFG_SYS_WG_EN, val, sizeof val);
	if (atoi(val) != 1) return;
	val[0] = 0;
	CFG_get_strn(CFG_SYS_ADMPASS, val, sizeof val);
	if (!val[0]) return;
	val[0] = 0;
	CFG_get_strn(CFG_SYS_WG_ADDR, val, sizeof val);
	if (parse_cidr(val, &addr)) return;
	if_setup(&addr);
}

void wg_ecos_start(void)
{
	early_interface();
	boot_stack = malloc(BOOT_STACK);
	if (!boot_stack) {
		diag_printf("wg: out of memory for the boot thread\n");
		set_status(WG_ERROR, "Not started: out of memory");
		return;
	}
	cyg_thread_create(14, boot_thread, 0, "wg boot", boot_stack, BOOT_STACK, &boot_handle, &boot_obj);
	cyg_thread_resume(boot_handle);
}
