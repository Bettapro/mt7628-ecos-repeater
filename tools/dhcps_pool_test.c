/* Host test of the addresses given by the routed networks' DHCP server (dhcpd/src/dhcps_net.c):
 * the answer to each kind of request and the choice of a new address. The constants, types and
 * functions under test are cut from the source by tools/test_wifi_ui.py and pasted at
 * IMPLEMENTATION_TYPES and IMPLEMENTATION; replies are recorded. */
#include <arpa/inet.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BOOTREQUEST	1
#define DHCPDISCOVER	1
#define DHCPOFFER	2
#define DHCPREQUEST	3
#define DHCPDECLINE	4
#define DHCPACK		5
#define DHCPNAK		6
#define DHCPRELEASE	7
#define DHCPINFORM	8
#define DHCP_MESSAGE_TYPE	0x35
#define DHCP_REQUESTED_IP	0x32
#define DHCP_SERVER_ID		0x36

static long clock_s;
static long now(void) { return clock_s; }

struct ifnet;
struct dhcpd { unsigned char op, hlen, chaddr[16]; unsigned long ciaddr; };
static unsigned char msg_type;
static unsigned long msg_want, msg_server, answer_ip;
static int answer, no_address;
static int dhcpd_pickup_opt(struct dhcpd *p, int code, int len, void *dest)
{
	(void)p; (void)len;
	if (code == DHCP_MESSAGE_TYPE) *(unsigned char *)dest = msg_type;
	else if (code == DHCP_REQUESTED_IP && msg_want) *(unsigned long *)dest = msg_want;
	else if (code == DHCP_SERVER_ID && msg_server) *(unsigned long *)dest = msg_server;
	else return 0;
	return 1;
}
static int range_log;
static void diag_printf(const char *fmt, ...)
{
	if (strstr(fmt, "no free address")) no_address++;
	if (strstr(fmt, "address range outside the network, using the default")) range_log++;
}

/* IMPLEMENTATION_TYPES */

static struct res_tab reserved;
static void res_load(struct res_tab *t, int net, unsigned long ip, unsigned long mask) { *t = reserved; }

static void reply(struct net *n, const struct dhcpd *req, int type, unsigned long yiaddr, struct ifnet *out)
{
	(void)n; (void)req; (void)out;
	answer = type;
	answer_ip = yiaddr;
}

#ifdef HAVE_NET_START
/* what DHCPS_net_start uses; the server thread counts as already running */
#define THREAD_STACK 16
static int started = 1, n_nets, lock, pkt_sem, thread_handle, thread_obj;
static char *thread_stack;
static struct net *nets[NETS];
#define cyg_mutex_init(m) ((void)(m))
#define cyg_mutex_lock(m) ((void)(m))
#define cyg_mutex_unlock(m) ((void)(m))
#define cyg_semaphore_init(s, v) ((void)(s))
#define cyg_thread_create(...) ((void)thread_handle, (void)thread_obj)
#define cyg_thread_resume(h) ((void)(h))
#define ifunit(name) ((void *)(name))
#endif

/* IMPLEMENTATION */

static struct net net;

/* client number who has the MAC 02:00:00:00:hi:lo */
static void mac_of(int who, unsigned char *mac)
{
	memset(mac, 0, 6);
	mac[0] = 2;
	mac[4] = (unsigned char)(who >> 8);
	mac[5] = (unsigned char)who;
}

static unsigned int hash_of(int who)
{
	unsigned char mac[6];

	mac_of(who, mac);
	return mac_hash(mac);
}

/* the reply type (0: none), its address in answer_ip */
static int send_on(struct net *n, int who, int type, unsigned long want, unsigned long server, unsigned long ciaddr)
{
	struct dhcpd req;

	memset(&req, 0, sizeof req);
	req.op = BOOTREQUEST;
	req.hlen = 6;
	mac_of(who, req.chaddr);
	req.ciaddr = ciaddr;
	msg_type = (unsigned char)type;
	msg_want = want;
	msg_server = server;
	answer = 0;
	answer_ip = 0;
	handle(n, &req, 0);
	return answer;
}

static unsigned long discover(int who, unsigned long want)
{
	return send_on(&net, who, DHCPDISCOVER, want, 0, 0) == DHCPOFFER ? answer_ip : 0;
}

/* INIT-REBOOT: a REQUEST with the address and no server id */
static int reboot(int who, unsigned long want)
{
	return send_on(&net, who, DHCPREQUEST, want, 0, 0);
}

static int renew(int who, unsigned long ciaddr)
{
	return send_on(&net, who, DHCPREQUEST, 0, 0, ciaddr);
}

static int selecting(int who, unsigned long want)
{
	return send_on(&net, who, DHCPREQUEST, want, net.ip, 0);
}

static unsigned long ip(const char *s) { return inet_addr(s); }

static void setup(const char *gateway, const char *mask)
{
	memset(&net, 0, sizeof net);
	memset(&reserved, 0, sizeof reserved);
	net.ip = ip(gateway);
	net.mask = ip(mask);
	clock_s = 1000;
}

static void reserve(const char *addr, int who)
{
	unsigned long a = ip(addr);
	unsigned int w = (unsigned int)a;

	assert(reserved.n < DEV_MAX);
	mac_of(who, reserved.f[reserved.n].mac);
	memcpy(reserved.f[reserved.n].ip, &w, 4);
	reserved.n++;
}

/* leases held by who, and the address of the last one */
static int held(int who, unsigned long *addr)
{
	unsigned char mac[6];
	int i, n = 0;

	mac_of(who, mac);
	for (i = 0; i < LEASES; i++)
		if (net.leases[i].ip && !memcmp(net.leases[i].mac, mac, 6)) {
			*addr = net.leases[i].ip;
			n++;
		}
	return n;
}

/* where the search of who starts in a pool of size addresses beginning at first */
static unsigned long home(int who, const char *first, unsigned long size)
{
	return htonl(ntohl(ip(first)) + hash_of(who) % size);
}

#define HOME24(who)	home(who, "192.168.5.100", 100)

static void test_requests(void)
{
	unsigned long a = 0;
	int state;

	setup("192.168.5.1", "255.255.255.0");

	/* a free address of the pool, client unknown here */
	assert(reboot(1, ip("192.168.5.120")) == DHCPACK && answer_ip == ip("192.168.5.120"));

	/* an old lease elsewhere, active then expired: it moves */
	for (state = 0; state < 2; state++) {
		const char *to = state ? "192.168.5.122" : "192.168.5.121";

		if (state) clock_s += LEASE_SECS + 1;
		assert(reboot(1, ip(to)) == DHCPACK && answer_ip == ip(to));
		assert(held(1, &a) == 1 && a == ip(to));
		assert(by_mac(&net, net.leases[0].mac)->expires == now() + LEASE_SECS);
	}
	/* the address left behind is free */
	assert(reboot(2, ip("192.168.5.120")) == DHCPACK);

	/* free addresses outside the pool, reboot and renewal */
	assert(reboot(3, ip("192.168.5.10")) == DHCPACK && answer_ip == ip("192.168.5.10"));
	assert(renew(4, ip("192.168.5.250")) == DHCPACK && answer_ip == ip("192.168.5.250"));
	assert(renew(1, ip("192.168.5.11")) == DHCPACK && held(1, &a) == 1 && a == ip("192.168.5.11"));

	/* in use, quarantined, reserved for another, not a host address, another network */
	assert(reboot(5, ip("192.168.5.10")) == DHCPNAK);
	assert(reboot(1, ip("192.168.5.10")) == DHCPNAK && held(1, &a) == 1 && a == ip("192.168.5.11"));
	quarantine(&net, ip("192.168.5.130"));
	assert(reboot(6, ip("192.168.5.130")) == DHCPNAK);
	assert(reboot(1, ip("192.168.5.130")) == DHCPNAK);
	reserve("192.168.5.131", 90);
	assert(reboot(7, ip("192.168.5.131")) == DHCPNAK);
	assert(reboot(1, ip("192.168.5.131")) == DHCPNAK);
	assert(reboot(8, ip("192.168.5.1")) == DHCPNAK);
	assert(reboot(9, ip("192.168.5.0")) == DHCPNAK);
	assert(reboot(10, ip("192.168.5.255")) == DHCPNAK);
	assert(reboot(11, ip("192.168.6.20")) == DHCPNAK);
	assert(reboot(1, ip("10.0.0.20")) == DHCPNAK && held(1, &a) == 1 && a == ip("192.168.5.11"));
}

static void test_selecting_and_reservations(void)
{
	unsigned long a = 0, offered;

	setup("192.168.5.1", "255.255.255.0");

	/* SELECTING: the offered address only */
	offered = discover(1, 0);
	assert(offered == HOME24(1));
	assert(selecting(1, offered) == DHCPACK && answer_ip == offered);
	assert(selecting(1, ip("192.168.5.20")) == DHCPNAK && held(1, &a) == 1 && a == offered);
	assert(selecting(2, ip("192.168.5.20")) == DHCPNAK);

	/* another server chosen: the lease is dropped, no reply */
	assert(!send_on(&net, 1, DHCPREQUEST, offered, ip("192.168.5.2"), 0));
	assert(!held(1, &a));

	/* a reservation: any other address is refused, then the reserved one is offered */
	reserve("192.168.5.50", 3);
	assert(reboot(3, ip("192.168.5.60")) == DHCPNAK);
	assert(discover(3, ip("192.168.5.60")) == ip("192.168.5.50"));
	assert(reboot(3, ip("192.168.5.50")) == DHCPACK);
}

static void test_discover(void)
{
	unsigned long a;

	setup("192.168.5.1", "255.255.255.0");
	/* requested address in the pool; one outside it is ignored */
	assert(discover(1, ip("192.168.5.150")) == ip("192.168.5.150"));
	assert(discover(2, ip("192.168.5.20")) == HOME24(2));
	/* a valid lease wins over the requested address */
	assert(discover(1, ip("192.168.5.151")) == ip("192.168.5.150"));

	/* the same address from two units that share nothing, also with another gateway */
	setup("192.168.5.1", "255.255.255.0");
	a = discover(7, 0);
	assert(a == HOME24(7));
	setup("192.168.5.2", "255.255.255.0");
	assert(discover(8, 0) && discover(7, 0) == a);
	/* FNV-1a, checked against its published value */
	assert(mac_hash((const unsigned char *)"foobar") == 0xbf9cf968U);
}

static void test_collision_and_wrap(void)
{
	int first = 1, second, last;

	setup("192.168.5.1", "255.255.255.0");
	for (second = first + 1; hash_of(second) % 100 != hash_of(first) % 100 || hash_of(first) % 100 == 99; second++)
		;
	assert(discover(first, 0) == HOME24(first));
	assert(discover(second, 0) == htonl(ntohl(HOME24(first)) + 1));

	for (last = 1; hash_of(last) % 100 != 99; last++)
		;
	setup("192.168.5.1", "255.255.255.0");
	assert(reboot(2000, ip("192.168.5.199")) == DHCPACK);
	assert(discover(last, 0) == ip("192.168.5.100"));

	/* a gateway inside the pool is skipped */
	setup("192.168.5.199", "255.255.255.0");
	assert(discover(last, 0) == ip("192.168.5.100"));
}

static void check_pool(struct net *n, const char *first, const char *last)
{
	unsigned long f, l;

	pool_range(n, &f, &l);
	assert(f == ntohl(ip(first)) && l == ntohl(ip(last)));
}

static void check_range(const char *gateway, const char *mask, const char *first, const char *last)
{
	unsigned long f, l;

	setup(gateway, mask);
	pool_range(&net, &f, &l);
	assert(f == ntohl(ip(first)) && l == ntohl(ip(last)));
}

static void test_pool(void)
{
	static const char *const none[] = { "255.255.255.254", "255.255.255.255" };
	unsigned char used[27];
	unsigned long a;
	int i, k;

	check_range("192.168.5.1", "255.255.255.0", "192.168.5.100", "192.168.5.199");
	check_range("10.1.0.1", "255.255.254.0", "10.1.0.100", "10.1.1.254");
	check_range("10.1.0.1", "255.255.0.0", "10.1.0.100", "10.1.255.254");
	check_range("10.0.0.1", "255.0.0.0", "10.0.0.100", "10.255.255.254");
	check_range("192.168.5.1", "255.255.255.128", "192.168.5.100", "192.168.5.126");
	check_range("192.168.5.129", "255.255.255.128", "192.168.5.228", "192.168.5.254");

	setup("10.1.0.1", "255.255.0.0");
	assert(discover(1, 0) == home(1, "10.1.0.100", 65435));
	setup("10.0.0.1", "255.0.0.0");
	assert(discover(1, 0) == home(1, "10.0.0.100", 16777115));
	assert(discover(2, ip("10.200.3.4")) == ip("10.200.3.4"));

	/* a /25: every address of its 27 is given once, then none */
	setup("192.168.5.1", "255.255.255.128");
	memset(used, 0, sizeof used);
	for (i = 1; i <= 27; i++) {
		a = discover(i, 0);
		assert(a);
		k = (int)(ntohl(a) - ntohl(ip("192.168.5.100")));
		assert(k >= 0 && k < 27 && !used[k]);
		used[k] = 1;
		assert(selecting(i, a) == DHCPACK);
	}
	no_address = 0;
	assert(!discover(28, 0) && no_address == 1);
	/* the one freed is found from anywhere */
	a = net.leases[5].ip;
	net.leases[5].ip = 0;
	assert(discover(28, 0) == a);

	/* too small to have a .100: the whole network, gateway skipped */
	check_range("192.168.5.1", "255.255.255.192", "192.168.5.1", "192.168.5.62");
	check_range("192.168.5.65", "255.255.255.192", "192.168.5.65", "192.168.5.126");
	check_range("192.168.5.1", "255.255.255.252", "192.168.5.1", "192.168.5.2");
	setup("192.168.5.1", "255.255.255.192");
	a = ntohl(discover(1, 0));
	assert(a > ntohl(ip("192.168.5.1")) && a <= ntohl(ip("192.168.5.62")));
	setup("192.168.5.1", "255.255.255.252");
	assert(discover(1, 0) == ip("192.168.5.2"));
	for (i = 0; i < 2; i++) {
		setup("192.168.5.1", none[i]);
		assert(!discover(1, 0));
	}
	setup("192.168.5.1", "255.255.255.252");
	assert(reboot(1, ip("192.168.5.3")) == DHCPNAK);
	assert(reboot(1, ip("192.168.5.2")) == DHCPACK);
}

/* a large pool with the most addresses that can be in use, all from the start of the search */
static void test_full(void)
{
	unsigned long start = ntohl(home(500, "10.1.0.100", 65435)), a = 0;
	int i, k = 0;
	char s[16];

	setup("10.1.0.1", "255.255.0.0");
	assert(start + LEASES + DEV_MAX + QUARANTINE < ntohl(ip("10.1.255.254")));
	net.ip = htonl(start + k++);	/* the gateway */
	for (i = 0; i < QUARANTINE; i++)
		quarantine(&net, htonl(start + k++));
	for (i = 0; i < DEV_MAX; i++) {
		struct in_addr in;

		in.s_addr = htonl(start + k++);
		strcpy(s, inet_ntoa(in));
		reserve(s, 600 + i);
	}
	for (i = 0; i < LEASES - 1; i++)
		assert(reboot(700 + i, htonl(start + k++)) == DHCPACK);
	assert(discover(500, 0) == htonl(start + k));
	assert(selecting(500, htonl(start + k)) == DHCPACK);

	/* lease table full: DISCOVER unanswered, REQUEST refused, a client in it can still move */
	no_address = 0;
	assert(!discover(800, 0) && !answer && no_address == 1);
	assert(reboot(800, ip("10.1.200.1")) == DHCPNAK);
	assert(reboot(500, ip("10.1.200.1")) == DHCPACK && held(500, &a) == 1 && a == ip("10.1.200.1"));
}

/* the range set on the page (SYS_NETn_POOL) instead of the automatic pool */
static void test_range(void)
{
	static const char *const bad[] = { "10.9.9.10-10.9.9.20", "192.168.5.60-192.168.5.20", "nonsense", "192.168.5.1-192.168.5.1" };
	unsigned long a, f, l;
	int i;

	setup("192.168.5.1", "255.255.255.0");
	range_log = 0;
	set_range(&net, "192.168.5.20-192.168.5.29");
	assert(!range_log);
	check_pool(&net, "192.168.5.20", "192.168.5.29");
	assert(discover(1, 0) == home(1, "192.168.5.20", 10));
	/* a requested address is offered inside the range only; a REQUEST for any free one is confirmed */
	assert(discover(2, ip("192.168.5.25")) && discover(3, ip("192.168.5.150")) != ip("192.168.5.150"));
	assert(reboot(4, ip("192.168.5.150")) == DHCPACK);
	set_range(&net, "");
	assert(!range_log);
	check_pool(&net, "192.168.5.100", "192.168.5.199");

	for (i = 0; i < 4; i++) {
		setup("192.168.5.1", "255.255.255.0");
		range_log = 0;
		set_range(&net, bad[i]);
		assert(range_log == 1);
		check_pool(&net, "192.168.5.100", "192.168.5.199");
	}

	/* one address; the next client gets none */
	setup("192.168.5.1", "255.255.255.0");
	set_range(&net, "192.168.5.9-192.168.5.9");
	a = discover(1, 0);
	assert(a == ip("192.168.5.9") && selecting(1, a) == DHCPACK);
	no_address = 0;
	assert(!discover(2, 0) && no_address == 1);
	setup("192.168.5.5", "255.255.255.0");
	set_range(&net, "192.168.5.5-192.168.5.6");
	pool_range(&net, &f, &l);
	assert(discover(1, 0) == ip("192.168.5.6"));
}

#ifdef HAVE_NET_START
/* a started network serves the range it was given */
static void test_start(void)
{
	struct net *n;

	assert(!DHCPS_net_start("ra1", ip("192.168.6.1"), ip("255.255.255.0"), ip("9.9.9.9"), ip("1.1.1.1"), "192.168.6.20-192.168.6.29") && n_nets == 1);
	n = nets[0];
	assert(n->dns == ip("9.9.9.9") && n->dns2 == ip("1.1.1.1"));
	check_pool(n, "192.168.6.20", "192.168.6.29");
	assert(!DHCPS_net_start("ra1", ip("192.168.6.1"), ip("255.255.255.0"), 0, 0, "") && n_nets == 1);
	assert(!n->dns && !n->dns2);	/* updated: the upstream servers again */
	check_pool(n, "192.168.6.100", "192.168.6.199");
	free(n);
}
#endif

int main(void)
{
#ifdef HAVE_NET_START
	test_start();
#endif
	test_range();
	test_requests();
	test_selecting_and_reservations();
	test_discover();
	test_collision_and_wrap();
	test_pool();
	test_full();
	puts("PASS: dhcps addresses from the MAC and answers to requests");
	return 0;
}
