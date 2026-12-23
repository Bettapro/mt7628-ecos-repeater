/* LAN DHCP server (dhcpd/src/dhcpd.c, leases.c): the offer to a known client
 * whose address another host has taken. The code under test is cut from the
 * sources; the network is stubbed. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <arpa/inet.h>

#include <sys/types.h>
#define STATICL 1
#define RESERVED 2
#define DELETED 4
#define DHCPOFFER 2
#define DHCP_REQUESTED_IP 50
#define DHCP_LEASE_TIME 51
#define DHCPD_DIAG(...) ((void)0)
#define diag_printf(...) ((void)0)

struct dhcpOfferedAddr {
	unsigned char chaddr[16];
	struct in_addr yiaddr;
	unsigned long expires;
	int flag;
	char *_hostname;
};
struct dhcpd { unsigned char chaddr[16]; unsigned int yiaddr; unsigned int requested; };
struct dhcpInfo { int rcv_ifp; struct dhcpd payload; };

static struct dhcpOfferedAddr leases[8];
static struct {
	struct in_addr start, end, server;
	unsigned int lease, offer_time, min_lease, conflict_time, max_leases;
} server_config;

/* the other host: the address it answers ARP for */
static unsigned int taken_ip;
static unsigned char taken_mac[6];
static unsigned int offered;

static long GMTtime(void *p) { (void)p; return 1000; }
static void RT_del(void *a, void *b, void *c, void *d, int e) { (void)a; (void)b; (void)c; (void)d; (void)e; }
static void icmp_ping(unsigned int a, int b, int c) { (void)a; (void)b; (void)c; }
static unsigned char *netarp_get_one(unsigned int ip, unsigned char *mac)
{
	if (ip == taken_ip)
		memcpy(mac, taken_mac, 6);
	return mac;
}
static unsigned char *dhcpd_pickup_opt(struct dhcpd *p, int code, int len, void *out)
{
	if (code != DHCP_REQUESTED_IP || !p->requested)
		return NULL;
	memcpy(out, &p->requested, len);
	return out;
}
static void make_dhcpd_packet(struct dhcpd *p, struct dhcpd *old, int type) { (void)type; *p = *old; }
static void add_replys(struct dhcpd *p, unsigned int t) { (void)p; (void)t; }
static int DHCPD_SendPacket(struct dhcpd *p, int b, int i) { (void)b; (void)i; offered = p->yiaddr; return 0; }
struct dhcpOfferedAddr *DHCPD_OldestExpiredLease(void);
struct dhcpOfferedAddr *DHCPD_FindLeaseByChaddr(unsigned char *chaddr);
struct dhcpOfferedAddr *DHCPD_FindLeaseByYiaddr(struct in_addr yiaddr);
struct dhcpOfferedAddr *DHCPD_FindAndSetLease(unsigned char *chaddr, struct in_addr yiaddr, int flag);
int DHCPD_CheckIp(struct in_addr addr, unsigned char *chaddr, u_int32_t reserved);
static void dhcpd_copy_hostname(char *to, const char *from) { (void)from; *to = 0; }
#define DHCPD_NAME_MAX 63

/* IMPLEMENTATION */

static unsigned int ip(int host) { return htonl(0xc0a80100u | host); }
static const unsigned char a[6] = { 2, 0, 0, 0, 0, 0xa }, b[6] = { 2, 0, 0, 0, 0, 0xb };

static void setup(int flag, unsigned long expires)
{
	memset(leases, 0, sizeof(leases));
	memcpy(leases[0].chaddr, a, 6);
	leases[0].yiaddr.s_addr = ip(120);
	leases[0].expires = expires;
	leases[0].flag = flag;
	offered = 0;
}

static int ask(int requested)
{
	struct dhcpInfo p;

	memset(&p, 0, sizeof(p));
	memcpy(p.payload.chaddr, a, 6);
	p.payload.requested = requested ? ip(requested) : 0;
	return discover(&p);
}

int main(void)
{
	struct dhcpOfferedAddr *l;
	int flag, requested;

	server_config.start.s_addr = ip(100);
	server_config.end.s_addr = ip(200);
	server_config.server.s_addr = ip(1);
	server_config.lease = 86400;
	server_config.offer_time = 60;
	server_config.min_lease = 60;
	server_config.conflict_time = 3600;
	server_config.max_leases = 8;
	memcpy(taken_mac, b, 6);

	/* no conflict: the same address again */
	setup(0, 5000);
	taken_ip = 0;
	assert(ask(0) == 0 && offered == ip(120));

	/* dynamic lease taken by another host, expired or not, with or without
	 * the client asking for it again: a free address in the same exchange */
	taken_ip = ip(120);
	for (flag = 0; flag <= RESERVED; flag += RESERVED)
		for (requested = 0; requested <= 120; requested += 120) {
			setup(flag, requested ? 500 : 5000);
			assert(ask(requested) == 0 && offered == ip(100));
			l = DHCPD_FindLeaseByChaddr((unsigned char *)a);
			assert(l && l->yiaddr.s_addr == ip(100));
			/* the taken address is held for its user */
			l = DHCPD_FindLeaseByYiaddr((struct in_addr){ ip(120) });
			assert(l && !memcmp(l->chaddr, b, 6) && (l->flag & RESERVED));
		}

	/* a reservation stays and gets no offer */
	setup(STATICL, 0);
	assert(ask(0) == -1 && !offered);
	assert(!memcmp(leases[0].chaddr, a, 6) && leases[0].yiaddr.s_addr == ip(120) && leases[0].flag == STATICL);

	puts("PASS: LAN DHCP client with a taken address gets another one, reservations stay");
	return 0;
}
