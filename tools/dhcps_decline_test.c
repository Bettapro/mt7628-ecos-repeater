/* Host test of DHCPDECLINE on the routed networks (dhcpd/src/dhcps_net.c): the declined
 * address is quarantined. The constants, types and functions under test are cut from the source
 * by tools/test_wifi_ui.py and pasted at IMPLEMENTATION_TYPES and IMPLEMENTATION; replies are
 * recorded. */
#include <arpa/inet.h>
#include <assert.h>
#include <stdio.h>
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
static unsigned long msg_want, offered;
static int logged;
static int dhcpd_pickup_opt(struct dhcpd *p, int code, int len, void *dest)
{
	(void)p; (void)len;
	if (code == DHCP_MESSAGE_TYPE) *(unsigned char *)dest = msg_type;
	else if (code == DHCP_REQUESTED_IP && msg_want) *(unsigned long *)dest = msg_want;
	else return 0;
	return 1;
}
static void diag_printf(const char *fmt, ...) { if (strstr(fmt, "declined")) logged++; }

/* IMPLEMENTATION_TYPES */

/* no reservations */
static void res_load(struct res_tab *t, int net, unsigned long ip, unsigned long mask) { t->n = 0; }

static void reply(struct net *n, const struct dhcpd *req, int type, unsigned long yiaddr, struct ifnet *out)
{
	(void)n; (void)req; (void)out;
	offered = type == DHCPOFFER ? yiaddr : 0;
}

/* IMPLEMENTATION */

static struct net net;

static unsigned long send_msg(int who, int type, unsigned long want)
{
	struct dhcpd req;
	memset(&req, 0, sizeof req);
	req.op = BOOTREQUEST; req.hlen = 6; req.chaddr[0] = 2; req.chaddr[5] = (unsigned char)who;
	msg_type = (unsigned char)type; msg_want = want; offered = 0;
	handle(&net, &req, 0);
	return offered;
}

static unsigned long addr(int n) { return htonl(0xc0a80500UL + n); }

/* host number where the search of a client starts, and the one after it */
static int home(int who)
{
	unsigned char mac[6] = { 2, 0, 0, 0, 0, 0 };

	mac[5] = (unsigned char)who;
	return POOL_FIRST + mac_hash(mac) % (POOL_LAST - POOL_FIRST + 1);
}
static int after(int host) { return host < POOL_LAST ? host + 1 : POOL_FIRST; }

int main(void)
{
	int i;

	net.ip = addr(1);
	net.mask = inet_addr("255.255.255.0");
	clock_s = 1000;

	assert(send_msg(1, DHCPDISCOVER, 0) == addr(home(1)));
	send_msg(1, DHCPDECLINE, addr(home(1)));
	assert(logged == 1);
	/* not offered again, not even on request, to this client or another */
	assert(send_msg(1, DHCPDISCOVER, 0) == addr(after(home(1))));
	assert(send_msg(2, DHCPDISCOVER, addr(home(1))) != addr(home(1)));
	clock_s += QUARANTINE_SECS - 1;
	assert(send_msg(3, DHCPDISCOVER, addr(home(1))) != addr(home(1)));
	clock_s += 2;
	assert(send_msg(4, DHCPDISCOVER, addr(home(1))) == addr(home(1)));

	/* a decline naming another address quarantines nothing */
	clock_s += LEASE_SECS;
	memset(&net.leases, 0, sizeof net.leases);
	assert(send_msg(5, DHCPDISCOVER, 0) == addr(home(5)));
	send_msg(5, DHCPDECLINE, addr(after(home(5))));
	assert(logged == 1 && send_msg(6, DHCPDISCOVER, addr(home(5))) == addr(home(5)));
	/* a client without a lease quarantines nothing */
	send_msg(7, DHCPDECLINE, addr(home(5)));
	assert(logged == 1);

	/* RELEASE frees at once */
	send_msg(6, DHCPRELEASE, 0);
	assert(send_msg(8, DHCPDISCOVER, addr(home(5))) == addr(home(5)));

	/* a client declining every offer holds at most QUARANTINE addresses */
	memset(&net.leases, 0, sizeof net.leases);
	for (i = 0; i < 300; i++) {
		unsigned long ip = send_msg(9, DHCPDISCOVER, 0);
		assert(ip);
		send_msg(9, DHCPDECLINE, ip);
		clock_s++;
	}
	for (i = 100; i < 100 + QUARANTINE + 1 && send_msg(10, DHCPDISCOVER, addr(i)) != addr(i); i++)
		send_msg(10, DHCPRELEASE, 0);
	assert(i <= 100 + QUARANTINE);

	puts("PASS: dhcps quarantine of declined addresses");
	return 0;
}
