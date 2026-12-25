/* Host test for the DHCP client thread (dhcpc/src/dhcpc.c) with a cable uplink: the link of
 * the Ethernet port is followed, the lease is confirmed when the cable comes back and a client
 * that stopped at a renewal with the cable out is started again; a flapping link asks little.
 * Also: a renewal asked by hand keeps the lease timers.
 * dhcpc_link_check, do_dhcpc, free_dhcpc and everything from DHCPC_LINK_POLL_S to the end of
 * the file are cut from the source by tools/test_wifi_ui.py and pasted at IMPLEMENTATION. The
 * daemon never returns: one scripted run per scenario, left with longjmp. */
#include <assert.h>
#include <setjmp.h>
#include <stdio.h>
#include <string.h>

typedef unsigned char cyg_uint8;
typedef unsigned int cyg_uint32;
typedef unsigned long cyg_addrword_t;

enum { DHCPSTATE_STOPPED, DHCPSTATE_INIT, DHCPSTATE_SELECTING, DHCPSTATE_REQUESTING,
	DHCPSTATE_REQUEST_RECV, DHCPSTATE_BOUND, DHCPSTATE_RENEWING, DHCPSTATE_RENEW_RECV,
	DHCPSTATE_REBINDING, DHCPSTATE_REBIND_RECV, DHCPSTATE_NOTBOUND, DHCPSTATE_DO_RELEASE,
	DHCPSTATE_FREE };
enum { CMD_DO_RELEASE = 1, CMD_FREE, CMD_DO_RENEW, CMD_TIMEOUT, CMD_CHANGE_STATE,
	CMD_DO_REBIND, CMD_DO_LINK };
enum { DHCP_LEASE_T1 = 1, DHCP_LEASE_T2 = 2, DHCP_LEASE_EX = 4 };
enum { DHCPDISCOVER = 1, DHCPOFFER = 2, DHCPREQUEST = 3, DHCPACK = 5, DHCPNAK = 6 };
enum { DHCP_SUBNET = 1, DHCP_ROUTER = 3, DHCP_DNS_SERVER = 6, DHCP_DOMAIN_NAME = 15, DHCP_MTU = 26,
	DHCP_LEASE_TIME = 51, DHCP_MESSAGE_TYPE = 53, DHCP_SERVER_ID = 54 };
enum { CFG_SYS_OPMODE = 1, CFG_WLN_ApCliEnable, CFG_WAN_DHCP_MTU, CFG_WAN_DHCP_MAN };
#define DHCPMODE 1
#define DHCPC_IFFG_NODNS_UPDATE 1
#define MOD_LAN 1
#define MOD_WAN 2
#define MOD_DNS 4
#define DHCPC_MIN_LEASE_TIME 30
#define DHCPC_DNS_KEPT(num) ((num) < 4 ? (num) : 4)
#define DHCPC_OUT(a) {cmd=a; goto dhcpc_out;}
#define DHCPC_DBG(...) ((void)0)
#define diag_printf(...) ((void)0)
#define LAN_NAME "eth0"
#define WAN_NAME "apcli0"
#define ntohl(x) (x)

struct ip_set { char domain[256]; unsigned int ip, netmask, gw_ip, server_ip, mtu; };
struct dhcpc { cyg_uint32 yiaddr; };
struct dhcp_lease { cyg_uint8 curr; };
typedef struct {
	int listen_socket, state, countdown, secs, flags, mbox_id, user_flag;
	char *ifname;
	struct ip_set *setp;
	struct dhcpc rxpkt;
	cyg_uint32 server, req_ip;
	unsigned char dns[16];
	int dns_num, unapplied, link_lost, reconfirm;
	struct dhcp_lease lease;
} dhcpc_if;

/* the network: the link, and the server behind it (silent, or giving server_addr) */
static int link_up, opmode, apcli, answers;
static cyg_uint32 server_addr, server_id;
/* what the client did */
static int requests, discovers, restarts, stops, timers, polls, last_sent;
static cyg_uint32 request_server;
static struct ip_set set;
static dhcpc_if d;

/* ---------------- the script of a run ---------------- */

enum { S_END, S_LINK, S_WAIT, S_CMD, S_DO };
struct step { int what, value; void (*check)(void); };
static const struct step *script;
static int waited, queued;
static jmp_buf done;

static void *script_next(int blocking)
{
	if (queued) {
		int c = queued;
		queued = 0;
		return (void *)(long)c;
	}
	for (;;) {
		const struct step *s = script;

		switch (s->what) {
		case S_END:
			longjmp(done, 1);
		case S_LINK:
			link_up = s->value;
			break;
		case S_DO:
			s->check();
			break;
		case S_CMD:
			script++;
			return (void *)(long)s->value;
		case S_WAIT:
			if (blocking)
				break;	/* a blocking get sees no time pass */
			if (waited < s->value) {
				waited++;
				polls++;
				return NULL;
			}
			waited = 0;
			break;
		}
		script++;
	}
}

static void *cyg_mbox_get(int m) { (void)m; return script_next(1); }
static void *cyg_mbox_timed_get(int m, unsigned long until) { (void)m; (void)until; return script_next(0); }
static unsigned long cyg_current_time(void) { return 0; }
static void cyg_mbox_tryput(int m, void *v) { (void)m; queued = (int)(long)v; }
static void cyg_thread_delay(int n) { (void)n; }

static int ifr_link_check(char *ifn) { (void)ifn; return link_up; }
static int CFG_get(int id, void *v)
{
	if (id == CFG_WAN_DHCP_MTU || id == CFG_WAN_DHCP_MAN)
		return -1;
	*(int *)v = id == CFG_SYS_OPMODE ? opmode : apcli;
	return 0;
}
static int LIB_pktsocket_create(char *i, void *f) { (void)i; (void)f; return 1; }
static void LIB_pktsocket_close(int s) { (void)s; }
static void dhcpc_check(void) {}
static void reset_countdown(dhcpc_if *p) { p->countdown = 7; }
static void new_xid(dhcpc_if *p) { (void)p; }
static void no_lease(dhcpc_if *p) { (void)p; timers = 0; }
static void new_lease(dhcpc_if *p) { timers = p->state != DHCPSTATE_SELECTING; }
static void send_discover(dhcpc_if *p) { (void)p; discovers++; last_sent = DHCPDISCOVER; }
static void sent_request(dhcpc_if *p)
{
	(void)p;
	assert(++requests < 100);
	last_sent = DHCPREQUEST;
}
static void send_request(dhcpc_if *p) { request_server = p->server; sent_request(p); }
static void send_renew_request(dhcpc_if *p) { sent_request(p); }
static void send_rebind_request(dhcpc_if *p) { sent_request(p); }
static void send_release(dhcpc_if *p) { (void)p; }
static int receive_packet(dhcpc_if *p)
{
	if (!answers)
		return --p->countdown == 0 ? 2 : 3;
	p->rxpkt.yiaddr = server_addr;
	return 0;
}
static cyg_uint8 *dhcpc_get_option(struct dhcpc *p, int code, int len, void *out)
{
	static cyg_uint8 type;
	static unsigned int mask = 0x00ffffff;
	static cyg_uint32 router;

	(void)p; (void)len;
	switch (code) {
	case DHCP_MESSAGE_TYPE:
		type = last_sent == DHCPDISCOVER ? DHCPOFFER : d.req_ip == server_addr ? DHCPACK : DHCPNAK;
		return &type;
	case DHCP_SERVER_ID:
		return (cyg_uint8 *)&server_id;
	case DHCP_SUBNET:
		if (out)
			memcpy(out, &mask, 4);
		return (cyg_uint8 *)&mask;
	case DHCP_ROUTER:
		router = server_id;
		if (out)
			memcpy(out, &router, 4);
		return (cyg_uint8 *)&router;
	}
	return NULL;
}
static void buid_ip_set(struct ip_set *s, char *i, cyg_uint32 ip, unsigned int m, int b, unsigned int gw,
	cyg_uint32 srv, int mtu, int mode, char *domain, void *x)
{
	(void)i; (void)b; (void)mode; (void)x;
	s->ip = ip;
	s->netmask = m;
	s->gw_ip = gw;
	s->server_ip = srv;
	s->mtu = mtu;
	strcpy(s->domain, domain);
}
static void DNS_CFG_autodns_update(int n, char *p) { (void)n; (void)p; }
static int DHCPC_inform_mon_change(char *i) { (void)i; restarts++; return 0; }
static void DHCPC_inform_mon_stop(char *i) { (void)i; stops++; }
static void mon_snd_cmd(int c) { (void)c; }

/* IMPLEMENTATION */

static void zero(void) { requests = discovers = restarts = stops = polls = 0; }

/* cmd: the first command, the client gets its address */
static void run(const struct step *s, int mode, int wifi_uplink)
{
	memset(&d, 0, sizeof d);
	memset(&set, 0, sizeof set);
	d.ifname = LAN_NAME;
	d.setp = &set;
	d.req_ip = server_addr = 0x0a000002;
	server_id = 0x0100000a;
	opmode = mode;
	apcli = wifi_uplink;
	link_up = answers = 1;
	queued = waited = timers = 0;
	zero();
	script = s;
	if (!setjmp(done))
		DHCPC_daemon((cyg_addrword_t)&d);
}

static void bound_first(void)
{
	assert(d.state == DHCPSTATE_BOUND && timers && set.ip == 0x0a000002 && restarts == 1);
	zero();
}
static void nothing_sent(void) { assert(!requests && !discovers && !restarts); }
static void confirmed_once(void)
{
	assert(requests == 1 && !discovers && !restarts && !stops && d.state == DHCPSTATE_BOUND && timers);
	zero();
}
static void flapping_done(void)
{
	/* 80 reads of 2 s: one request every 15 reads at most */
	assert(requests >= 1 && requests <= 6 && !restarts && d.state == DHCPSTATE_BOUND);
	zero();
}
static void t1_due(void) { d.lease.curr = DHCP_LEASE_T1; zero(); }
static void stopped(void)
{
	assert(d.state == DHCPSTATE_STOPPED && d.link_lost && set.ip == 0x0a000002 && requests == 1);
	zero();
}
static void restarted_same(void)
{
	/* asked again without the server id; the same values restart nothing */
	assert(requests == 1 && !discovers && !restarts && !stops && !request_server);
	assert(d.state == DHCPSTATE_BOUND && timers && !d.link_lost);
	zero();
}
static void other_router(void) { server_addr = 0x0b000002; server_id = 0x0100000b; }
static void moved(void)
{
	assert(d.state == DHCPSTATE_BOUND && set.ip == 0x0b000002 && set.gw_ip == 0x0100000b);
	assert(discovers == 1 && restarts == 1);
	zero();
}
static void silent(void) { answers = 0; }
static void speaks(void) { answers = 1; }
static void stays_stopped(void) { assert(d.state != DHCPSTATE_BOUND && !requests && !discovers); }
static void never_bound(void) { assert(d.state == DHCPSTATE_STOPPED && !set.ip && !requests && discovers == 1); zero(); }
static void unanswered_renewal(void)
{
	/* a renewal by hand with no server: bound, with the timers of the lease */
	assert(d.state == DHCPSTATE_BOUND && timers && set.ip == 0x0a000002 && requests == 7 && !restarts);
	zero();
}
static void no_reads(void) { assert(!polls); }

#define START	{ S_CMD, CMD_DO_RENEW, 0 }, { S_DO, 0, bound_first }
#define CHECK(f)	{ S_DO, 0, f }
#define LINK(v, n)	{ S_LINK, v, 0 }, { S_WAIT, n, 0 }
#define END	{ S_END, 0, 0 }

int main(void)
{
	/* cable out and in: one confirmation, none while nothing changes */
	static const struct step replug[] = { START, { S_WAIT, 100, 0 }, CHECK(nothing_sent),
		LINK(0, 5), CHECK(nothing_sent), LINK(1, 1), CHECK(nothing_sent), { S_WAIT, 2, 0 },
		CHECK(confirmed_once), { S_WAIT, 100, 0 }, CHECK(nothing_sent), END };
	/* a link that comes and goes */
#define FLAP	LINK(0, 2), LINK(1, 2)
#define FLAP4	FLAP, FLAP, FLAP, FLAP
	static const struct step flap[] = { START, FLAP4, FLAP4, FLAP4, FLAP4, FLAP4, CHECK(flapping_done), END };
	/* up for one read only: not yet steady, nothing sent */
#define BLINK	LINK(0, 1), LINK(1, 1)
	static const struct step blink[] = { START, BLINK, BLINK, BLINK, BLINK, CHECK(nothing_sent), END };
	/* T1 while the cable is out: the client stops, and starts again with the link */
	static const struct step renewal_lost[] = { START, LINK(0, 1), CHECK(t1_due),
		{ S_CMD, CMD_TIMEOUT, 0 }, CHECK(stopped), { S_WAIT, 50, 0 }, CHECK(nothing_sent),
		LINK(1, 3), CHECK(restarted_same), END };
	/* the same, with the cable moved to another router: NAK, then a new address */
	static const struct step other_net[] = { START, LINK(0, 1), CHECK(t1_due),
		{ S_CMD, CMD_TIMEOUT, 0 }, CHECK(stopped), CHECK(other_router), LINK(1, 3),
		CHECK(moved), END };
	/* released on request, or freed: the link does not bring the client back */
	static const struct step released[] = { START, CHECK(t1_due), LINK(0, 1), { S_CMD, CMD_TIMEOUT, 0 },
		CHECK(stopped), { S_CMD, CMD_DO_RELEASE, 0 }, CHECK(zero), LINK(1, 30), CHECK(stays_stopped), END };
	static const struct step freed[] = { START, { S_CMD, CMD_FREE, 0 }, CHECK(zero), LINK(0, 3),
		LINK(1, 30), CHECK(stays_stopped), END };
	/* stopped before the first lease: left to the retries of the LAN (init/lan_start.c) */
	static const struct step no_first[] = { LINK(0, 0), { S_CMD, CMD_DO_RENEW, 0 },
		{ S_WAIT, 1, 0 }, END };
	/* a renewal asked by hand keeps the lease */
	static const struct step by_hand[] = { START, CHECK(silent), { S_CMD, CMD_DO_RENEW, 0 },
		CHECK(unanswered_renewal), CHECK(speaks), END };
	/* a Wi-Fi uplink or a router mode: the link is not read */
	static const struct step elsewhere[] = { START, LINK(0, 10), LINK(1, 10), CHECK(no_reads),
		CHECK(nothing_sent), END };

	run(replug, 3, 0);
	run(flap, 3, 0);
	run(blink, 3, 0);
	run(renewal_lost, 3, 0);
	run(other_net, 3, 0);
	run(released, 3, 0);
	run(freed, 3, 0);
	{
		/* the first request with no link */
		memset(&d, 0, sizeof d);
		memset(&set, 0, sizeof set);
		d.ifname = LAN_NAME;
		d.setp = &set;
		d.req_ip = 0;
		opmode = 3; apcli = 0; link_up = 0; answers = 1;
		queued = waited = timers = 0;
		zero();
		script = no_first;
		if (!setjmp(done))
			DHCPC_daemon((cyg_addrword_t)&d);
		assert(d.link_lost && !set.ip);
		never_bound();
	}
	run(by_hand, 3, 0);
	run(by_hand, 3, 1);
	run(elsewhere, 3, 1);
	run(elsewhere, 2, 0);

	puts("dhcpc_uplink_test: all checks passed");
	return 0;
}
