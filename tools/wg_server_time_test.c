/* Host test of the clock taken from the WSS server (wg/wg_ecos.c): where NTP is blocked the
 * tunnel must still connect over WSS and take the time from the Date header of the upgrade
 * answer, only from the authenticated server and only when plausible; SNTP wins when it
 * answers, and the handshake timestamps never go back. sntp_ask, sntp_sync,
 * wg_ecos_unix_time, timestamp, server_time, wss_connect and the waiting loop of boot() are
 * cut from the source by tools/test_wifi_ui.py and pasted at IMPLEMENTATION; network, TLS
 * and clock are stubs. */
#include <assert.h>
#include <errno.h>
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "wg_time.h"
#include "wg_sntp_budget.h"

#define BUILT		1798000000UL	/* sys_build_time */
#define SEED_RENEW_AFTER 3600
#define TIME_SERVER_MAX	63
#define CFG_SYS_NTPSRV	1
#define WD_SCHED	0
enum { WG_CLOCK, WG_HANDSHAKE, WG_CONNECTED };

/* the network as eCos (BSD) shows it */
#define AF_INET		2
#define SOCK_STREAM	1
#define SOCK_DGRAM	2
#define SOL_SOCKET	0xffff
#define SO_SNDTIMEO	1
#define SO_RCVTIMEO	2
#define SO_KEEPALIVE	3
#define IPPROTO_TCP	6
#define TCP_NODELAY	1
struct timeval { long tv_sec, tv_usec; };
struct in_addr { uint32_t s_addr; };
struct sockaddr { char x[16]; };
struct sockaddr_in { uint8_t sin_len, sin_family; uint16_t sin_port; struct in_addr sin_addr; char zero[8]; };
#define htons(x) (x)
static const char *inet_ntoa(struct in_addr a) { (void)a; return "192.0.2.1"; }

typedef unsigned long cyg_tick_count_t;
typedef int cyg_mutex_t;
static cyg_mutex_t lock;
static void cyg_mutex_lock(cyg_mutex_t *m) { (void)m; }
static void cyg_mutex_unlock(cyg_mutex_t *m) { (void)m; }
static int sched_locked;
static void cyg_scheduler_lock(void) { sched_locked++; }
static void cyg_scheduler_unlock(void) { sched_locked--; }

static long now;
static long uptime(void) { return now; }
static cyg_tick_count_t cyg_current_time(void) { return (cyg_tick_count_t)now * 100; }
static jmp_buf out;
static int delays, watchdogs;
static void cyg_thread_delay(int ticks) { now += ticks / 100; if (++delays == 40) longjmp(out, 1); }
static void watchdog_tick(void) { watchdogs++; }
static void diag_printf(const char *fmt, ...) { (void)fmt; }
static int state = -1;
static void set_status(int s, const char *m) { state = s; (void)m; }
static void boot_reap(void) {}
static void wd_alive(int w) { (void)w; }
static void seed_renew(int delayable) { (void)delayable; }
static volatile int seed_renew_pending;
static void CFG_get_strn(int id, char *v, int len) { (void)id; (void)len; v[0] = 0; }
static int dns_resolve(const char *host, uint8_t ip[4]) { (void)host; memset(ip, 1, 4); return 0; }

/* NTP: blocked (ntp_time 0) or answering ntp_time */
static unsigned long ntp_time;
static int ntp_asked;
static int socket(int d, int t, int p) { (void)d; (void)p; return t == SOCK_DGRAM ? 4 : 5; }
static int setsockopt(int fd, int l, int o, const void *v, unsigned n) { (void)fd; (void)l; (void)o; (void)v; (void)n; return 0; }
static int sendto(int fd, const void *b, size_t n, int f, const struct sockaddr *a, unsigned al) { (void)fd; (void)b; (void)f; (void)a; (void)al; ntp_asked++; return (int)n; }
static int recv(int fd, void *b, size_t n, int f)
{
	unsigned char *p = b;
	unsigned long s = ntp_time + WG_NTP_TO_UNIX;
	int i;
	(void)fd; (void)f;
	if (!ntp_time) return -1;
	memset(p, 0, n);
	p[0] = 4 << 3 | 4;
	p[1] = 2;
	for (i = 0; i < 4; i++)
		p[40 + i] = (unsigned char)(s >> (24 - 8 * i));
	return 48;
}
static int close(int fd) { (void)fd; return 0; }
static int connect(int fd, const struct sockaddr *a, unsigned n) { (void)fd; (void)a; (void)n; return 0; }

/* TLS and WebSocket: the handshake fails unless the server has the pinned key */
typedef struct { int ok; } tls_conn;
static int pinned_key_ok, reads;
static char answer[512];
static size_t answer_left;
static long x_now(void) { return now; }
static const char *tls_handshake(tls_conn *c, int fd, const char *host, const uint8_t *cert, size_t cert_len, const uint8_t cert_key[32], long deadline)
{
	(void)fd; (void)host; (void)cert; (void)cert_len; (void)cert_key; (void)deadline;
	c->ok = pinned_key_ok;
	return pinned_key_ok ? 0 : "CertificateVerify";
}
static long ws_request(char *o, size_t cap, const char *path, const char *host, const char *claims) { (void)o; (void)cap; (void)path; (void)host; (void)claims; return 4; }
static int tls_write(tls_conn *c, const uint8_t *d, size_t n) { (void)d; (void)n; assert(c->ok); return 0; }
static long tls_read(tls_conn *c, uint8_t *o, size_t n)
{
	size_t k = answer_left < n ? answer_left : n;
	assert(c->ok); /* nothing is read before the server is authenticated */
	reads++;
	if (!k) return -1;
	memcpy(o, answer, k);
	answer_left -= k;
	return (long)k;
}
static void addr4(struct sockaddr_in *a, const uint8_t ip[4], unsigned port) { memset(a, 0, sizeof *a); memcpy(&a->sin_addr, ip, 4); a->sin_port = (uint16_t)port; }

static struct { tls_conn conn; uint8_t rx[4096], out[64]; char req[640]; } wsbuf, *ws = &wsbuf;
static int wss = 1, wss_fd = -1;
static size_t wss_rx_len;
static char wss_host[80] = "peer.example", wss_name[80] = "peer.example", wss_path[96] = "/p";
static uint8_t wss_key[32];
static unsigned wss_port = 51820;
static struct sockaddr_in peer_addr;

static unsigned long clock_base_unix;
static long clock_base_up;
static int clock_server;
static const unsigned int sys_build_time = BUILT;
static uint64_t last_tai_ns, sent_ns;
static void wg_tai64n(uint8_t o[12], uint64_t s, uint32_t n) { memset(o, 0, 12); sent_ns = s * 1000000000ULL + n; }

/* IMPLEMENTATION */

static void reset(void)
{
	clock_base_unix = 0; clock_base_up = 0; clock_server = 0; last_tai_ns = 0;
	ntp_time = 0; ntp_asked = 0; pinned_key_ok = 1; reads = 0; now = 100; delays = 0; state = -1; wss = 1;
}

/* one connection to a server answering with this status and Date (0: no Date) */
static int serve(const char *status, unsigned long t)
{
	static const char *const months[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
	char date[64] = "";
	if (t) {
		/* days to a calendar date, counting from March */
		long z = (long)(t / 86400) + 719468, era = z / 146097, doe = z - era * 146097;
		long yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
		long doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
		long d = doy - (153 * mp + 2) / 5 + 1, m = mp < 10 ? mp + 3 : mp - 9;
		snprintf(date, sizeof date, "date: Xxx, %02ld %s %ld %02lu:%02lu:%02lu GMT\r\n", d, months[m - 1], yoe + era * 400 + (m <= 2),
			 t % 86400 / 3600, t % 3600 / 60, t % 60);
	}
	snprintf(answer, sizeof answer, "HTTP/1.1 %s\r\nupgrade: websocket\r\n%s\r\n", status, date);
	answer_left = strlen(answer);
	wss_fd = -1;
	return wss_connect();
}

static uint64_t stamp(void) { uint8_t t[12]; timestamp(t); return sent_ns; }

int main(void)
{
	uint64_t a, b;

	/* NTP blocked, WSS: boot goes on without the time after a few attempts */
	reset();
	if (!setjmp(out)) boot_wait();
	assert(delays == WSS_SNTP_TRIES - 1 && ntp_asked && !clock_base_unix && state == WG_CLOCK);
	/* UDP cannot do without it: it keeps waiting, as before */
	reset(); wss = 0;
	if (!setjmp(out)) boot_wait();
	assert(delays == 40 && !clock_base_unix && watchdogs);
	/* NTP answering: no difference */
	reset(); ntp_time = BUILT + 500;
	if (!setjmp(out)) boot_wait();
	assert(!delays && clock_base_unix == BUILT + 500 && !clock_server && !sched_locked);

	/* the time of the authenticated server */
	reset();
	assert(!serve("101 Switching Protocols", BUILT + 86400 * 40 + 3661));
	assert(clock_base_unix == BUILT + 86400 * 40 + 3661 && clock_base_up == now && clock_server && !sched_locked);
	assert(wg_ecos_unix_time(0) == clock_base_unix);
	/* a server without the pinned key, or refusing the upgrade: nothing is taken from it */
	reset(); pinned_key_ok = 0;
	assert(serve("101 Switching Protocols", BUILT + 1000) == -1 && !reads && !clock_base_unix);
	reset();
	assert(serve("403 Forbidden", BUILT + 1000) == -1 && !clock_base_unix);
	/* implausible or missing: connected, but still without the time */
	reset();
	assert(!serve("101 Switching Protocols", BUILT - 1) && !clock_base_unix && !clock_server);
	assert(!serve("101 Switching Protocols", BUILT + WG_DATE_MAX_AHEAD + 1) && !clock_base_unix);
	assert(!serve("101 Switching Protocols", 0) && !clock_base_unix);

	/* SNTP wins: the server's Date does not replace its time */
	reset(); ntp_time = BUILT + 500;
	assert(wg_ecos_unix_time(1) == BUILT + 500);
	assert(!serve("101 Switching Protocols", BUILT + 9999) && clock_base_unix == BUILT + 500 && !clock_server);
	/* and is not asked again for 6 hours */
	ntp_asked = 0; now += 30;
	wg_ecos_unix_time(1);
	assert(!ntp_asked);

	/* with the server's time SNTP is still asked on every round; a later server answer refreshes it */
	reset();
	assert(!serve("101 Switching Protocols", BUILT + 5000));
	now += 30; wg_ecos_unix_time(1);
	assert(ntp_asked && clock_server && clock_base_unix == BUILT + 5000);
	assert(!serve("101 Switching Protocols", BUILT + 5100) && clock_base_unix == BUILT + 5100);
	/* a Date that is no longer plausible keeps the time in use */
	assert(!serve("101 Switching Protocols", BUILT - 1) && clock_base_unix == BUILT + 5100);
	a = stamp();
	/* SNTP answers with an earlier time: the clock is corrected, the timestamps go on increasing */
	ntp_time = BUILT + 4000; now += 30;
	assert(wg_ecos_unix_time(1) == BUILT + 4000 && !clock_server);
	b = stamp();
	assert(b > a && stamp() > b);
	ntp_asked = 0; now += 30;
	wg_ecos_unix_time(1);
	assert(!ntp_asked);

	puts("PASS: WireGuard time from the WSS server where NTP is blocked (authenticated and plausible only, SNTP wins, timestamps never back)");
	return 0;
}
