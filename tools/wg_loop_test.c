/* Host test of the WireGuard rx thread (wg/wg_ecos.c): the watchdog is reached while the
 * WSS endpoint does not resolve, and the UDP endpoint name is looked up again without a
 * session. watchdog_tick, peer_refresh and rx_thread are cut from the source by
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

#define WSS_GIVE_UP	180
#define REKEY_AFTER	120
#define REJECT_AFTER	180
#define REKEY_TIMEOUT	5
#define RR_WG		10
#define MON_CMD_REBOOT	1
enum { WG_HANDSHAKE, WG_CONNECTED };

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
static void advance(long s) { clock_s += s; if (clock_s > end_s) longjmp(out, 1); }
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

static int state = WG_HANDSHAKE, wss, wss_fd = -1, wss_fails, sock = -1;
static long wss_since, wss_up, wd_ok, sess_time = -1, init_time = -1, last_tx;
static int wd_minutes, wd_fired;
static unsigned keepalive;
static struct sockaddr_in peer_addr;
static char peer_host[80] = "peer.example";
static struct { int have_session; } wg;
static struct { unsigned char rx_buf[64], rx_plain[64], tx_plain[64], tx_buf[64]; } iobuf, *io = &iobuf;
static const char *wss_why = "";

static void set_status(int s, const char *m) { state = s; (void)m; }
static int wss_to_udp(void) { return -1; }	/* needs the name too */
static int wss_connect(void) { return -1; }
static void wss_drop(void) { wss_fd = -1; }
static long wss_recv(uint8_t *d, size_t cap) { (void)d; (void)cap; advance(1); return 0; }
static long stub_recv(int s, void *d, size_t n, int f) { (void)s; (void)d; (void)n; (void)f; advance(1); return 0; }
#define recv stub_recv
static int session_usable(void) { return usable; }
static void send_initiation(void) { init_time = clock_s; }
static void send_raw(const unsigned char *b, size_t n) { (void)b; (void)n; }
static int wg_msg_type(const unsigned char *b, size_t n) { (void)b; (void)n; return 0; }
static int wg_consume_response(void *w, const unsigned char *b, size_t n) { (void)w; (void)b; (void)n; return -1; }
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
	clock_s = 1000; wss = use_wss; wd_minutes = minutes; wd_fired = 0; wd_ok = clock_s;
	reboots = reason = detail = lookups = dns_fails = locked = usable = 0;
	peer_ok = peer_tried = 0; init_time = -1; state = WG_HANDSHAKE;
	peer_addr.sin_addr.s_addr = inet_addr("198.51.100.1");
	memcpy(dns_ip, &peer_addr.sin_addr, 4);
}

int main(void)
{
	/* WSS, nothing resolves: the watchdog still restarts, with its own reason */
	reset(1, 5);
	run_until(1000 + 1000);
	assert(reboots == 1 && reason == RR_WG && detail == 5);
	assert(reboot_at >= 1000 + 300 && reboot_at <= 1000 + 370);
	assert(!lookups);
	/* watchdog off: no restart */
	reset(1, 0);
	run_until(1000 + 1000);
	assert(!reboots && !reason);

	/* UDP: nothing before 60 s, then one lookup a minute */
	reset(0, 0);
	run_until(1000 + 59);
	assert(!lookups);
	reset(0, 0);
	run_until(1000 + 300);
	assert(lookups >= 4 && lookups <= 5);
	/* a new address replaces the old one and the handshake starts at once */
	reset(0, 0);
	dns_ip[3] = 2;
	run_until(1000 + 61);
	assert(peer_addr.sin_addr.s_addr == inet_addr("198.51.100.2") && !locked);
	/* a failed lookup keeps the address in use */
	reset(0, 0);
	dns_ip[3] = 2; dns_fails = 1;
	run_until(1000 + 200);
	assert(lookups >= 2 && peer_addr.sin_addr.s_addr == inet_addr("198.51.100.1"));
	/* with a session: never */
	reset(0, 0);
	usable = 1;
	run_until(1000 + 600);
	assert(!lookups);

	puts("PASS: WireGuard watchdog while DNS fails, UDP endpoint looked up again");
	return 0;
}
