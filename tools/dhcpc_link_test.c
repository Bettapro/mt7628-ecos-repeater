/* Host test for the DHCP client's link check (dhcpc/src/dhcpc.c): in a bridge with a Wi-Fi
 * uplink a missing Ethernet link must not stop renewals, rebinds or the check after a
 * reconnect; without that uplink, and for the WAN client, no link still ends the client.
 * An ACK that confirms what is applied renews the lease and leaves the network alone: a
 * restart is asked only for a first address or a changed value.
 * dhcpc_link_check, do_dhcpc and the CMD_DO_REBIND case are cut from the source by
 * tools/test_wifi_ui.py and pasted at IMPLEMENTATION and REBIND. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef unsigned char cyg_uint8;
typedef unsigned int cyg_uint32;

enum { DHCPSTATE_INIT = 1, DHCPSTATE_SELECTING, DHCPSTATE_REQUESTING, DHCPSTATE_REQUEST_RECV,
	DHCPSTATE_BOUND, DHCPSTATE_RENEWING, DHCPSTATE_RENEW_RECV, DHCPSTATE_REBINDING,
	DHCPSTATE_REBIND_RECV, DHCPSTATE_NOTBOUND, DHCPSTATE_DO_RELEASE, DHCPSTATE_FREE };
enum { CMD_CHANGE_STATE = 1, CMD_DO_REBIND, CMD_TIMEOUT };
enum { DHCP_LEASE_T1 = 1, DHCP_LEASE_T2 = 2, DHCP_LEASE_EX = 4 };
enum { DHCPOFFER = 2, DHCPACK = 5, DHCPNAK = 6 };
enum { DHCP_SUBNET = 1, DHCP_ROUTER = 3, DHCP_DNS_SERVER = 6, DHCP_DOMAIN_NAME = 15, DHCP_MTU = 26,
	DHCP_LEASE_TIME = 51, DHCP_MESSAGE_TYPE = 53, DHCP_SERVER_ID = 54 };
enum { CFG_SYS_OPMODE = 1, CFG_WLN_ApCliEnable, CFG_WAN_DHCP_MTU };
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
	int listen_socket, state, countdown, secs, flags, mbox_id;
	char *ifname;
	struct ip_set *setp;
	struct dhcpc rxpkt;
	cyg_uint32 server, req_ip;
	unsigned char dns[16];
	int dns_num, unapplied, reconfirm;
	struct dhcp_lease lease;
} dhcpc_if;

static int link_up, opmode, apcli, answer, sent, received;
/* what the server gives, and what the client did with it */
static unsigned int mask, router, server_id;
static unsigned char dns_opt[5] = { 4, 10, 0, 0, 53 };
static int restarts, leases, dns_updates, mon_full;

int ifr_link_check(char *ifn) { (void)ifn; return link_up; }
static int CFG_get(int id, void *v)
{
	if (id == CFG_WAN_DHCP_MTU)
		return -1;
	*(int *)v = id == CFG_SYS_OPMODE ? opmode : apcli;
	return 0;
}
static int LIB_pktsocket_create(char *i, void *f) { (void)i; (void)f; return 1; }
static void LIB_pktsocket_close(int s) { (void)s; }
static void dhcpc_check(void) {}
static void reset_countdown(dhcpc_if *d) { d->countdown = 7; }
static void new_xid(dhcpc_if *d) { (void)d; }
static void no_lease(dhcpc_if *d) { (void)d; }
static void new_lease(dhcpc_if *d) { (void)d; leases++; }
static void send_discover(dhcpc_if *d) { (void)d; sent++; }
static void send_request(dhcpc_if *d) { (void)d; sent++; }
static void send_renew_request(dhcpc_if *d) { (void)d; sent++; }
static void send_rebind_request(dhcpc_if *d) { (void)d; sent++; }
static void send_release(dhcpc_if *d) { (void)d; }
/* answer: the message type the server sends, 0 when no server answers */
static int receive_packet(dhcpc_if *d)
{
	assert(++received < 100);
	if (!answer)
		return --d->countdown == 0 ? 2 : 3;
	d->rxpkt.yiaddr = d->req_ip;
	return 0;
}
static cyg_uint8 *dhcpc_get_option(struct dhcpc *p, int code, int len, void *out)
{
	static cyg_uint8 type;

	(void)p; (void)len;
	switch (code) {
	case DHCP_MESSAGE_TYPE:
		type = answer;
		return &type;
	case DHCP_SERVER_ID:
		return (cyg_uint8 *)&server_id;
	case DHCP_SUBNET:
		if (out)
			memcpy(out, &mask, 4);
		return (cyg_uint8 *)&mask;
	case DHCP_ROUTER:
		if (out)
			memcpy(out, &router, 4);
		return (cyg_uint8 *)&router;
	case DHCP_DNS_SERVER:
		return dns_opt + 1;	/* the length is the byte before */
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
static void DNS_CFG_autodns_update(int n, char *d) { (void)n; (void)d; dns_updates++; }
static int DHCPC_inform_mon_change(char *i) { (void)i; restarts++; return mon_full ? -1 : 0; }
static void mon_snd_cmd(int c) { (void)c; }
static void cyg_mbox_tryput(int m, void *v) { (void)m; (void)v; }

/* IMPLEMENTATION */

static void rebind_command(dhcpc_if *ifp)
{
	switch (CMD_DO_REBIND) {
	/* REBIND */
	}
}

/* the lease timer: T1, T2 or expiry, as left in the lease by lease_function */
static void timeout_command(dhcpc_if *ifp)
{
	switch (CMD_TIMEOUT) {
	/* TIMEOUT */
	}
}

#define RECONNECT (CMD_DO_REBIND + 100)

static struct ip_set set;
static dhcpc_if d;

/* the same client, one command later */
static int step(int state, int server_answer)
{
	d.state = state;
	answer = server_answer;
	sent = received = restarts = leases = dns_updates = 0;
	if (state == RECONNECT) {
		d.state = DHCPSTATE_BOUND;
		rebind_command(&d);
	}
	do_dhcpc(&d);
	return d.state;
}

/* a client with an applied lease, run from state until do_dhcpc returns; final state */
static int run(char *ifn, int state, int server_answer)
{
	int link;

	memset(&d, 0, sizeof d);
	memset(&set, 0, sizeof set);
	d.ifname = ifn;
	d.setp = &set;
	d.req_ip = 0x0a000002;
	mask = 0x00ffffff;
	router = server_id = 0x0100000a;
	dns_opt[4] = 53;
	mon_full = 0;
	/* the first address is always applied, here with a working link */
	link = link_up;
	link_up = 1;
	step(DHCPSTATE_REQUESTING, DHCPACK);
	link_up = link;
	assert(restarts == 1 && leases == 1 && dns_updates == 1 && set.ip == d.req_ip);
	return step(state, server_answer);
}

int main(void)
{
	static const int states[] = { DHCPSTATE_RENEWING, DHCPSTATE_REBINDING, RECONNECT };
	int i;

	/* bridge with a Wi-Fi uplink, nothing on the Ethernet port */
	link_up = 0; opmode = 3; apcli = 1;
	for (i = 0; i < 3; i++) {
		assert(run(LAN_NAME, states[i], DHCPACK) == DHCPSTATE_BOUND);
		assert(sent == 1 && received == 1);
		/* same values: the lease and its timers are renewed, nothing is restarted */
		assert(leases == 1 && restarts == 0 && dns_updates == 0);
		/* no server: resent until the countdown ends, the lease stays for its timers */
		assert(run(LAN_NAME, states[i], 0) == DHCPSTATE_BOUND);
		assert(sent == 7 && received == 7);
		assert(run(LAN_NAME, states[i], DHCPNAK) == DHCPSTATE_NOTBOUND);
		assert(leases == 0 && restarts == 0);

		/* a changed value: applied, with one restart; the next ACK confirms it */
		run(LAN_NAME, states[i], DHCPACK);
		router++;
		step(states[i], DHCPACK);
		assert(restarts == 1 && set.gw_ip == router);
		step(states[i], DHCPACK);
		assert(restarts == 0);
		dns_opt[4] = 54;
		step(states[i], DHCPACK);
		assert(restarts == 1 && dns_updates == 1);
		mask = 0x0000ffff;
		step(states[i], DHCPACK);
		assert(restarts == 1 && set.netmask == mask);
		server_id++;
		step(states[i], DHCPACK);
		assert(restarts == 1 && set.server_ip == server_id);
		step(states[i], DHCPACK);
		assert(restarts == 0);

		/* the monitor did not take the command: asked again at the next renewal */
		mon_full = 1;
		router++;
		step(states[i], DHCPACK);
		mon_full = 0;
		step(states[i], DHCPACK);
		assert(restarts == 1);
		step(states[i], DHCPACK);
		assert(restarts == 0);
	}

	/* T1 and T2 confirm the lease, expiry drops the address; the same address obtained
	 * again is a first address */
	for (i = 0; i < 2; i++) {
		run(LAN_NAME, DHCPSTATE_BOUND, DHCPACK);
		d.lease.curr = i ? DHCP_LEASE_T2 : DHCP_LEASE_T1;
		timeout_command(&d);
		assert(d.state == (i ? DHCPSTATE_REBINDING : DHCPSTATE_RENEWING));
		assert(step(d.state, DHCPACK) == DHCPSTATE_BOUND && leases == 1 && restarts == 0);
	}
	d.lease.curr = DHCP_LEASE_EX;
	timeout_command(&d);
	assert(d.state == DHCPSTATE_NOTBOUND && set.ip == 0 && set.netmask == 0 && set.gw_ip == 0);
	step(DHCPSTATE_REQUESTING, DHCPACK);
	assert(restarts == 1 && set.ip == d.req_ip);

	/* a command that leaves the client bound (late timer) applies nothing */
	assert(run(LAN_NAME, DHCPSTATE_BOUND, DHCPACK) == DHCPSTATE_BOUND);
	assert(sent == 0 && restarts == 0);

	/* no Wi-Fi uplink (access point, router with a cable): no link ends the client, and the
	 * check after a reconnect does nothing */
	for (i = 0; i < 2; i++) {
		opmode = i ? 2 : 3; apcli = i;
		assert(run(LAN_NAME, DHCPSTATE_RENEWING, DHCPACK) == DHCPSTATE_FREE);
		assert(run(LAN_NAME, DHCPSTATE_REBINDING, DHCPACK) == DHCPSTATE_FREE);
		assert(run(LAN_NAME, RECONNECT, DHCPACK) == DHCPSTATE_BOUND && sent == 0 && restarts == 0);
	}

	/* the WAN client follows its own link */
	opmode = 3; apcli = 1;
	assert(run(WAN_NAME, DHCPSTATE_RENEWING, DHCPACK) == DHCPSTATE_FREE);
	link_up = 1;
	assert(run(WAN_NAME, DHCPSTATE_RENEWING, DHCPACK) == DHCPSTATE_BOUND);

	puts("dhcpc_link_test: all checks passed");
	return 0;
}
