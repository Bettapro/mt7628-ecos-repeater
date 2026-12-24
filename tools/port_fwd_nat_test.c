/* Host test of the way back of a forwarded connection (ipfilter/ip_nat.c): the session made
 * by a rdr rule belongs to the interface the connection came from, and the reply leaving
 * there finds it. test_wifi_ui.py puts the real lookups in the place of the marker. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>
#include <netinet/in.h>
#include <arpa/inet.h>

typedef unsigned int u_32_t;
typedef struct { u_short icmp_id; } icmphdr_t;
typedef struct { u_short gr_call; } grehdr_t;
typedef struct { void *fin_ifp, *fin_dp; u_short fin_data[2]; } fr_info_t;
typedef struct nat {
	struct nat *nat_hnext[2];
	u_int nat_flags;
	void *nat_ifp, *nat_aps;
	struct in_addr nat_inip, nat_outip, nat_oip;
	u_short nat_inport, nat_outport, nat_oport;
	struct { u_short gs_call; } nat_gre;
	int nat_p, nat_dir;
} nat_t;
struct ifnet { int unused; };

#define IPN_TCP		1
#define IPN_UDP		2
#define IPN_TCPUDP	3
#define IPN_ICMPQUERY	4
#define IPN_TCPUDPICMP	7
#define IPN_DELETE	0x100
#define IPN_NOTABMOVE	0x200
#define FI_WILDP	0x1000
#define FI_WILDA	0x2000
#define FI_W_SPORT	0x4000
#define FI_W_DPORT	0x8000
#define FI_W_DADDR	0x10000
#define NAT_INBOUND	0
#define NAT_OUTBOUND	1
#define NAT_HASH_FN(k, l, m)	(((k) + ((k) >> 12) + (l)) % (m))
#define WRITE_ENTER(x)
#define RWLOCK_EXIT(x)
#define MUTEX_DOWNGRADE(x)

static nat_t *nat_table[2][1];
static u_int ipf_nattable_sz = 1;
static struct { int ns_wilds; } nat_stats;
struct ifnet *net_extra_port, *net_extra_port_ra;
static void nat_tabmove(nat_t *n) { (void)n; }
static int appr_match(fr_info_t *f, nat_t *n) { (void)f; (void)n; return 0; }

/* IMPLEMENTATION */

static struct ifnet wg0, ra1, ra2, eth1, br0;

static struct in_addr addr(const char *s) { struct in_addr a; a.s_addr = inet_addr(s); return a; }

static fr_info_t packet(struct ifnet *ifp, int sport, int dport)
{
	fr_info_t f;

	memset(&f, 0, sizeof f);
	f.fin_ifp = ifp;
	f.fin_data[0] = sport;
	f.fin_data[1] = dport;
	return f;
}

/* client:40000 -> self:8080, forwarded to 10.0.2.50:80 (as nat_new, NAT_INBOUND) */
static void forwarded(nat_t *n, struct ifnet *from, const char *client, const char *self)
{
	memset(n, 0, sizeof *n);
	n->nat_flags = IPN_TCP;
	n->nat_p = IPPROTO_TCP;
	n->nat_dir = NAT_INBOUND;
	n->nat_ifp = nat_side_ifp(from);
	n->nat_oip = addr(client);
	n->nat_oport = htons(40000);
	n->nat_outip = addr(self);
	n->nat_outport = htons(8080);
	n->nat_inip = addr("10.0.2.50");
	n->nat_inport = htons(80);
	nat_table[0][0] = nat_table[1][0] = n;
}

static nat_t *in(struct ifnet *ifp, const char *client, const char *self)
{
	fr_info_t f = packet(ifp, 40000, 8080);
	return nat_inlookup(&f, IPN_TCP, IPPROTO_TCP, addr(client), addr(self), 1);
}

static nat_t *back(struct ifnet *ifp, const char *client)
{
	fr_info_t f = packet(ifp, 80, 40000);
	return nat_outlookup(&f, IPN_TCP, IPPROTO_TCP, addr("10.0.2.50"), addr(client), 1);
}

int main(void)
{
	nat_t n;

	/* from the tunnel */
	forwarded(&n, &wg0, "10.8.0.5", "10.8.0.30");
	assert(in(&wg0, "10.8.0.5", "10.8.0.30") == &n && back(&wg0, "10.8.0.5") == &n);
	assert(!back(&ra1, "10.8.0.5") && !back(&br0, "10.8.0.5"));

	/* from another network, at this device's address there and on the Internet side */
	forwarded(&n, &ra2, "10.0.3.9", "10.0.3.1");
	assert(in(&ra2, "10.0.3.9", "10.0.3.1") == &n && back(&ra2, "10.0.3.9") == &n);
	forwarded(&n, &ra2, "10.0.3.9", "192.168.1.221");
	assert(in(&ra2, "10.0.3.9", "192.168.1.221") == &n && back(&ra2, "10.0.3.9") == &n);

	/* from the Ethernet port of network 3: the reply leaves on ra2, its Wi-Fi interface */
	net_extra_port = &eth1;
	net_extra_port_ra = &ra2;
	forwarded(&n, &eth1, "10.0.3.9", "10.0.3.1");
	assert(in(&eth1, "10.0.3.9", "10.0.3.1") == &n && back(&ra2, "10.0.3.9") == &n);
	assert(!in(&wg0, "10.0.3.9", "10.0.3.1") && !back(&ra1, "10.0.3.9"));

	/* the port in no routed network (it may be the WAN): an interface like the others */
	net_extra_port = net_extra_port_ra = 0;
	forwarded(&n, &eth1, "203.0.113.7", "192.168.1.221");
	assert(in(&eth1, "203.0.113.7", "192.168.1.221") == &n && back(&eth1, "203.0.113.7") == &n && !back(&ra2, "203.0.113.7"));
	assert(nat_side_ifp(0) == 0);
	printf("PASS: replies of forwarded connections find their session (tunnel, other networks, Ethernet port)\n");
	return 0;
}
