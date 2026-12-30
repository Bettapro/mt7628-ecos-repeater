/* Host test of the WireGuard rx thread (wg/wg_ecos.c): the watchdog is reached while the
 * WSS endpoint does not resolve, the UDP endpoint name is looked up again without a
 * session, the WSS / UDP turns, and WSS without the network time. watchdog_tick, peer_refresh and rx_thread are cut from the source by
 * tools/test_wifi_ui.py and pasted at IMPLEMENTATION; the clock is a variable. */
#include <arpa/inet.h>
#include <assert.h>
#include <errno.h>
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#include "wg_transport.h"

#define REKEY_AFTER	120
#define REJECT_AFTER	180
#define REKEY_TIMEOUT	5
#define SILENCE_REKEY	15
#define SILENCE_RETRY	90
#define WSS_TIME_RETRY	300
#define RR_WG		10
#define MON_CMD_REBOOT	1
enum { WG_CLOCK, WG_HANDSHAKE, WG_CONNECTED };

typedef unsigned long cyg_addrword_t;
typedef int cyg_mutex_t;
static cyg_mutex_t lock;
static long clock_s, end_s;
static jmp_buf out;
static int reboots, reason, detail, lookups, dns_fails, locked, usable;
static uint8_t dns_ip[4];
static long reboot_at;

static void cyg_mutex_lock(cyg_mutex_t *m) { (void)m; locked++; }
static void cyg_mutex_unlock(cyg_mutex_t *m) { (void)m; locked--; }
static unsigned long long cyg_current_time(void) { return (unsigned long long)clock_s * 100; }
static long uptime(void) { return clock_s; }
static void (*script)(void);	/* what happens to the network as the clock runs */
static void advance(long s) { clock_s += s; if (script) script(); if (clock_s > end_s) longjmp(out, 1); }
static void cyg_thread_delay(int t) { advance(t / 100); }
static void diag_printf(const char *fmt, ...) { (void)fmt; }
static void restart_reason_set(int r, int d) { reason = r; detail = d; }
static void mon_snd_cmd(int c) { (void)c; reboots++; reboot_at = clock_s; }
static int dns_resolve(const char *host, uint8_t ip[4])
{
	assert(!strcmp(host, "peer.example") && !locked);
	lookups++;
	if (dns_fails) return -1;
	memcpy(ip, dns_ip, 4);
	return 0;
}

static unsigned long clock_base_unix; /* 0 while the time is unknown */
static int state = WG_HANDSHAKE, wss, wss_fd = -1, wss_fails, sock = -1;
static long wss_up, wd_ok, sess_time = -1, init_time = -1, last_tx, unanswered = -1;
static int wd_minutes, wd_fired;
static unsigned keepalive;
static struct sockaddr_in peer_addr;
static char peer_host[80] = "peer.example";
static struct { int have_session; long born; } wg;
static struct { unsigned char rx_buf[64], rx_plain[64], tx_plain[64], tx_buf[64]; } iobuf, *io = &iobuf;
static const char *wss_why = "";

static void set_status(int s, const char *m) { state = s; (void)m; }
/* the network as the transports see it */
static int uplink, tcp_blocked, udp_blocked, tcp_dead, reset_on_down, tcp_reset;
static char ws_buf, *ws;
static int to_udp, to_wss, connects, drops;
static long to_udp_at, to_wss_at;
static int wss_to_udp(void)
{
	if (!uplink) return -1;
	wss = 0; wss_fd = -1; init_time = -1;
	to_udp++; to_udp_at = clock_s;
	return 0;
}
static void udp_to_wss(void) { wss = 1; init_time = -1; to_wss++; to_wss_at = clock_s; }
static int wss_connect(void)
{
	connects++;
	if (!uplink) return -2;
	if (tcp_blocked) return -1;
	wss_fd = 3; tcp_dead = 0;
	return 0;
}
static void wss_drop(void) { wss_fd = -1; drops++; }
static int path_up(void) { return uplink && (wss ? !tcp_dead && !tcp_blocked : !udp_blocked); }
static int pending; /* a handshake waits for its answer */
static long wss_recv(uint8_t *d, size_t cap) { (void)d; (void)cap; advance(1); if (tcp_reset) { tcp_reset = pending = 0; return -1; } if (reset_on_down && !uplink) return -1; if (pending && path_up()) { pending = 0; return 1; } return 0; }
static long stub_recv(int s, void *d, size_t n, int f) { (void)s; (void)d; (void)n; (void)f; advance(1); if (pending && path_up()) { pending = 0; return 1; } return 0; }
#define recv stub_recv
static int session_usable(void) { return usable; }
static int inits;
static long init_first, init_last;
static void send_initiation(void)
{
	assert(!inits || clock_s - init_last >= REKEY_TIMEOUT);
	if (!inits++) init_first = clock_s;
	init_last = init_time = clock_s;
	pending = 1;
}
static void send_raw(const unsigned char *b, size_t n) { (void)b; (void)n; }
/* expiry of the previous receive key (wg_proto.c, tested by wg_host_test.c) */
static int expiries;
static long expired_at;
static void wg_expire(void *w, long now, long reject_after)
{
	assert(w == &wg && locked && now == clock_s && reject_after == REJECT_AFTER);
	expiries++; expired_at = now;
}
/* a datagram is looked at only after the expiry of the same turn */
static int wg_msg_type(const unsigned char *b, size_t n) { (void)b; (void)n; assert(expired_at == clock_s); return 2; }
/* the reply of a peer: a new session */
static int wg_consume_response(void *w, const unsigned char *b, size_t n) { (void)b; (void)n; *(int *)w = 1; return 0; }
static size_t wg_encrypt(void *w, const unsigned char *p, size_t n, unsigned char *o) { (void)w; (void)p; (void)o; return n; }
static long wg_decrypt(void *w, const unsigned char *b, size_t n, unsigned char *p) { (void)w; (void)b; (void)n; (void)p; return 0; }
static void wg_if_input(const unsigned char *p, int n) { (void)p; (void)n; }

/* IMPLEMENTATION */

static void run_until(long t)
{
	end_s = t;
	if (!setjmp(out)) rx_thread(0);
}

static void reset(int use_wss, int minutes)
{
	clock_s = 10000; clock_base_unix = 1; wss = use_wss; wd_minutes = minutes; wd_fired = 0; wd_ok = clock_s;
	reboots = reason = detail = lookups = dns_fails = locked = usable = 0;
	peer_ok = peer_tried = 0; init_time = -1; unanswered = -1; sess_time = -1; wg.have_session = 0; wg.born = 0; expiries = 0; expired_at = 0; inits = 0; state = WG_HANDSHAKE;
	peer_addr.sin_addr.s_addr = inet_addr("198.51.100.1");
	memcpy(dns_ip, &peer_addr.sin_addr, 4);
	ws = use_wss ? &ws_buf : 0; wss_fd = -1; wss_fails = 0; wss_up = 0;
	uplink = tcp_blocked = udp_blocked = tcp_dead = reset_on_down = tcp_reset = pending = 0;
	to_udp = to_wss = connects = drops = 0;
	script = 0;
}

/* the uplink is away from 10100 to 10400 */
static void outage(void) { uplink = clock_s < 10100 || clock_s >= 10400; }
/* away from the start */
static void late_uplink(void) { uplink = clock_s >= 10300; }
/* the NAT state on the way is lost once: no error, nothing gets through */
static void silent_death(void)
{
	static int done;
	if (clock_s < 10100) done = 0;
	else if (!done) done = tcp_dead = 1;
}

/* the server closes the connection: once, or every 2 seconds */
static void reset_once(void) { if (clock_s == 10020) tcp_reset = 1; }
static void reset_often(void) { if (clock_s % 2 == 0) tcp_reset = 1; }
static void reset_minutes(void) { if (clock_s % 300 == 0) tcp_reset = 1; }
static void reset_soon(void) { if (clock_s % 20 == 0) tcp_reset = 1; }

/* WSS connected again with a session still good: one handshake, and the status goes back to connected */
static void reconnections(void)
{
	reset(1, 0);
	uplink = 1; script = reset_once;
	wg.have_session = usable = 1; sess_time = clock_s; state = WG_CONNECTED; wss_fd = 3;
	run_until(10000 + 19);
	assert(!inits && !connects);
	run_until(10000 + 24);
	assert(inits == 1 && connects == 1 && state == WG_CONNECTED && !locked);
	run_until(10000 + 100);
	assert(inits == 1 && connects == 1);
	/* a server that accepts and drops: 5, 10, 20, 40, then 60 s between attempts, not a TLS
	 * handshake after the other, and UDP after three minutes. The first drop, of a connection
	 * that had lasted, is followed at once */
	reset(1, 0);
	uplink = 1; script = reset_often;
	wg.have_session = usable = 1; sess_time = clock_s; state = WG_CONNECTED; wss_fd = 3;
	run_until(10000 + 5);
	assert(connects == 1);
	reset(1, 0);
	uplink = 1; script = reset_often;
	run_until(10000 + 160);
	assert(connects >= 5 && connects <= 7 && !to_udp && wss_fails >= 4 && !locked);
	run_until(10000 + 400);
	assert(to_udp == 1 && state == WG_CONNECTED);
	/* good connections that drop: at once every time, the wait does not grow */
	reset(1, 0);
	uplink = 1; script = reset_minutes;
	run_until(10000 + 3000);
	assert(connects >= 10 && connects <= 12 && !wss_fails && !to_udp && state == WG_CONNECTED);
	/* also when they last less than a minute, once a handshake was answered */
	reset(1, 0);
	uplink = 1; script = reset_soon;
	run_until(10000 + 1000);
	assert(connects >= 48 && connects <= 52 && !wss_fails && !to_udp);
	/* no answer to the handshake, but a connection that lasted a minute: at once */
	reset(1, 0);
	uplink = 1; script = reset_minutes; wss_fd = 3; wss_up = clock_s - 60; wss_fails = 4;
	tcp_reset = 1;
	run_until(10000 + 3);
	assert(connects == 1 && !wss_fails);
}

static void transports(void)
{
	/* WSS: an uplink away for 5 minutes, then back: WSS again, UDP never tried */
	reset(1, 0);
	uplink = reset_on_down = 1; script = outage;
	run_until(10000 + 600);
	assert(!to_udp && wss && state == WG_CONNECTED && connects > 2);
	reset(1, 0);
	script = late_uplink;
	run_until(10000 + 500);
	assert(!to_udp && wss && state == WG_CONNECTED);

	/* a TCP connection dead without a word: closed when the session expires, WSS first */
	reset(1, 0);
	uplink = 1; script = silent_death;
	run_until(10000 + 600);
	assert(drops == 1 && connects == 2 && !to_udp && wss && state == WG_CONNECTED);

	/* HTTPS and UDP both blocked: the two take turns, about 3 minutes each */
	reset(1, 0);
	uplink = tcp_blocked = udp_blocked = 1;
	run_until(10000 + 900);
	assert(to_udp >= 2 && to_wss >= 2 && to_udp - to_wss <= 1);
	assert(connects < 40);	/* growing waits, no busy loop */
	reset(1, 0);
	uplink = tcp_blocked = udp_blocked = 1;
	run_until(10000 + 400);
	assert(to_udp == 1 && to_wss == 1 && to_udp_at >= 10180 && to_udp_at <= 10245);
	assert(to_wss_at - to_udp_at >= 180 && to_wss_at - to_udp_at <= 182);

	/* HTTPS blocked, UDP fine: the UDP session stays */
	reset(1, 0);
	uplink = tcp_blocked = 1;
	run_until(10000 + 3000);
	assert(to_udp == 1 && !to_wss && !wss && state == WG_CONNECTED);

	/* UDP chosen in the settings: never changed */
	reset(0, 0);
	uplink = udp_blocked = 1;
	run_until(10000 + 2000);
	assert(!to_udp && !to_wss && !wss);
}

static void time_arrives(void) { if (clock_s >= 11000) clock_base_unix = 1; }

/* WSS connected but the time still unknown (no usable Date, NTP blocked) */
static void without_time(void)
{
	reset(1, 0);
	clock_base_unix = 0; uplink = 1;
	run_until(10000 + 299);
	assert(!inits && connects == 1 && !drops && state == WG_CLOCK);
	/* a new connection every 5 minutes asks again; never a handshake, never UDP */
	reset(1, 0);
	clock_base_unix = 0; uplink = 1;
	run_until(10000 + 1000);
	assert(!inits && !to_udp && wss && connects >= 4 && drops >= 3 && state == WG_CLOCK && !locked);
	/* TCP blocked and no time: UDP could not send a handshake either */
	reset(1, 0);
	clock_base_unix = 0; uplink = tcp_blocked = 1;
	run_until(10000 + 900);
	assert(!to_udp && !to_wss && wss && !inits && connects < 25);
	/* NTP answers while connected: a handshake at once, on the same connection */
	reset(1, 0);
	clock_base_unix = 0; uplink = 1; script = time_arrives;
	run_until(10000 + 1100);
	assert(init_first >= 11000 && init_first <= 11001 && inits == 1 && state == WG_CONNECTED && !to_udp);
	/* with a session and the time, the connection is not renewed */
	reset(1, 0);
	uplink = 1; wg.have_session = usable = 1; sess_time = clock_s + 2000; wss_fd = 3; state = WG_CONNECTED;
	run_until(10000 + 1000);
	assert(!drops);
}

int main(void)
{
	/* WSS, nothing resolves: the watchdog still restarts, with its own reason */
	reset(1, 5);
	run_until(10000 + 1000);
	assert(reboots == 1 && reason == RR_WG && detail == 5);
	assert(reboot_at >= 10000 + 300 && reboot_at <= 10000 + 370);
	assert(!lookups);
	/* watchdog off: no restart */
	reset(1, 0);
	run_until(10000 + 1000);
	assert(!reboots && !reason);

	/* never in the first hour after start: the tunnel keeps retrying, the restart comes after it */
	reset(1, 5);
	clock_s = wd_ok = 100;
	run_until(3599);
	assert(!reboots);
	run_until(3700);
	assert(reboots == 1 && reason == RR_WG && reboot_at >= 3600 && reboot_at <= 3670);

	/* UDP: nothing before 60 s, then one lookup a minute */
	reset(0, 0);
	run_until(10000 + 59);
	assert(!lookups);
	reset(0, 0);
	run_until(10000 + 300);
	assert(lookups >= 4 && lookups <= 5);
	/* a new address replaces the old one and the handshake starts at once */
	reset(0, 0);
	dns_ip[3] = 2;
	run_until(10000 + 61);
	assert(peer_addr.sin_addr.s_addr == inet_addr("198.51.100.2") && !locked);
	/* a failed lookup keeps the address in use */
	reset(0, 0);
	dns_ip[3] = 2; dns_fails = 1;
	run_until(10000 + 200);
	assert(lookups >= 2 && peer_addr.sin_addr.s_addr == inet_addr("198.51.100.1"));
	/* with a session: never */
	reset(0, 0);
	usable = 1;
	run_until(10000 + 600);
	assert(!lookups);

	/* a session and no traffic: no handshake before the rekey time */
	reset(0, 0);
	wg.have_session = usable = 1; sess_time = clock_s;
	run_until(10000 + 100);
	assert(!inits);
	/* data sent and nothing back: a handshake after 15 s, one every 5 s at most */
	reset(0, 0);
	wg.have_session = usable = 1; sess_time = clock_s; unanswered = clock_s;
	run_until(10000 + 14);
	assert(!inits);
	reset(0, 0);
	wg.have_session = usable = 1; sess_time = clock_s; unanswered = clock_s;
	run_until(10000 + 110);
	assert(init_first == 10000 + 15 && inits >= 17 && inits <= 18 && init_last < 10000 + SILENCE_REKEY + SILENCE_RETRY);
	/* and no longer: the rekey time takes over */
	reset(0, 0);
	wg.have_session = usable = 1; sess_time = clock_s + 1000; unanswered = clock_s - 200;
	run_until(10000 + 100);
	assert(!inits);

	/* the previous key expires also with nothing received: once every turn */
	reset(0, 0);
	run_until(10000 + 100);
	assert(expiries == 100);
	/* the new session carries the time it was made, for that expiry */
	reset(0, 0);
	uplink = 1;
	run_until(10000 + 10);
	assert(wg.have_session && sess_time >= 10000 && wg.born == sess_time);

	transports();
	reconnections();
	without_time();

	puts("PASS: WireGuard watchdog while DNS fails, UDP endpoint looked up again, WSS and UDP in turns, handshake after a WSS reconnection, no handshake without the time");
	return 0;
}
