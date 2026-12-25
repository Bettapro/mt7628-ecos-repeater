/* Host test for ip_forward (tcpip/sys/netinet/ip_input.c): a packet routed by the policy hook
 * (through WireGuard) that does not fit the tunnel must be answered with "fragmentation needed"
 * and the MTU of the tunnel, not dropped in silence. The function is cut from the source by
 * tools/test_wifi_ui.py and pasted at IMPLEMENTATION. */
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

typedef unsigned int u_int32_t;
typedef unsigned long u_long;
typedef unsigned int n_long;
typedef char *caddr_t;

struct in_addr { u_int32_t s_addr; };
struct sockaddr { unsigned char sa_len, sa_family; char sa_data[14]; };
struct sockaddr_in { unsigned char sin_len, sin_family; unsigned short sin_port; struct in_addr sin_addr; char sin_zero[8]; };
struct ifnet { int if_mtu; const char *if_name; };
struct rtentry { struct sockaddr_in key; struct ifnet *rt_ifp; int rt_flags; void *rt_ifa; struct sockaddr *rt_gateway; int refs; };
struct route { struct rtentry *ro_rt; struct sockaddr ro_dst; };
struct in_ifaddr { u_int32_t ia_subnetmask, ia_subnet; };
struct ip { unsigned char ip_vhl, ip_tos; short ip_len; unsigned short ip_id, ip_off; unsigned char ip_ttl, ip_p; unsigned short ip_sum; struct in_addr ip_src, ip_dst; };
struct mbuf { int m_flags, m_len; short m_type; struct { int len; struct ifnet *rcvif; } m_pkthdr; unsigned char data[128]; };

#define AF_INET		2
#define M_BCAST		1
#define M_MCAST		2
#define M_COPYFLAGS	0x0f
#define M_DONTWAIT	1
#define IPTTLDEC	1
#define IP_FORWARDING	1
#define RTF_GATEWAY	2
#define RTF_DYNAMIC	0x10
#define RTF_MODIFIED	0x20
#define ICMP_UNREACH		3
#define ICMP_UNREACH_HOST	1
#define ICMP_UNREACH_NEEDFRAG	4
#define ICMP_SOURCEQUENCH	4
#define ICMP_REDIRECT		5
#define ICMP_REDIRECT_HOST	1
#define ICMP_TIMXCEED		11
#define ICMP_TIMXCEED_INTRANS	0
#define IP_VHL_HL(v)	((v) & 0x0f)
#define mtod(m, t)	((t)(void *)(m)->data)
#define	satosin(sa)	((struct sockaddr_in *)(sa))
#define rt_key(r)	((struct sockaddr *)&(r)->key)
#define ntohl(x)	(x)
#define RTFREE(r)	((r)->refs--)
#define imin(a, b)	((a) < (b) ? (a) : (b))

static struct { int ips_cantforward, ips_forward, ips_redirectsent, ips_cantfrag; } ipstat;
static int ipsendredirects = 1;

static struct ifnet lan = { 1500, "eth" }, uplink = { 1500, "apcli" }, wg = { 1420, "wg" };
static struct rtentry default_rt, wg_rt;
static struct route fwd;
static struct mbuf pkt, errbuf;

#define MGETHDR(m, how, type) do { memset(&errbuf, 0, sizeof errbuf); (m) = &errbuf; (m)->m_type = (type); } while (0)

static int output_error, output_calls, freed, icmp_calls, icmp_type, icmp_code, icmp_mtu;
static unsigned char icmp_header[28];
static struct rtentry *output_route;
static u_long nexthop;

static int in_canforward(struct in_addr a) { (void)a; return 1; }
static struct route *ipfwd_route(struct in_addr dst) { (void)dst; return &fwd; }
static u_long policy(struct mbuf *m) { (void)m; return nexthop; }
static u_long (*ip_policy_nexthop)(struct mbuf *) = policy;
static struct rtentry *rtalloc1(struct sockaddr *dst, int report, unsigned long ignore)
{
	(void)dst; (void)report; (void)ignore;
	wg_rt.refs++;
	return &wg_rt;
}
static void m_freem(struct mbuf *m) { if (m == &pkt) freed++; }
static void m_copydata(struct mbuf *m, int off, int len, char *out) { memcpy(out, m->data + off, len); }
static int ip_output(struct mbuf *m, struct mbuf *opt, struct route *ro, int flags, void *imo)
{
	(void)opt; (void)flags; (void)imo;
	output_calls++;
	output_route = ro->ro_rt;
	/* NAT rewrites the header before the size is checked, and the packet is released */
	memset(m->data, 0x55, sizeof m->data);
	return output_error;
}
static void icmp_error(struct mbuf *m, int type, int code, n_long dest, struct ifnet *ifp)
{
	(void)dest;
	assert(m == &errbuf);
	icmp_calls++;
	icmp_type = type;
	icmp_code = code;
	icmp_mtu = ifp ? ifp->if_mtu : 0;
	memcpy(icmp_header, m->data, sizeof icmp_header);
}

/* IMPLEMENTATION */

static unsigned char sent_header[28];

/* one packet of 1500 bytes from the LAN to the Internet */
static void forward(int via_wg, int error)
{
	struct ip *ip = mtod(&pkt, struct ip *);

	memset(&pkt, 0, sizeof pkt);
	pkt.m_len = 40;
	pkt.m_pkthdr.len = 1500;
	pkt.m_pkthdr.rcvif = &lan;
	ip->ip_vhl = 0x45;
	ip->ip_len = 1500;
	ip->ip_ttl = 64;
	ip->ip_src.s_addr = 0x0a000002;
	ip->ip_dst.s_addr = 0x08080808;
	memcpy(sent_header, pkt.data, sizeof sent_header);
	nexthop = via_wg ? 0x01000064 : 0;
	output_error = error;
	output_calls = freed = icmp_calls = icmp_mtu = 0;
	default_rt.rt_ifp = &uplink;
	default_rt.rt_flags = RTF_GATEWAY;
	wg_rt.rt_ifp = &wg;
	wg_rt.key.sin_addr.s_addr = 0x00000064;
	wg_rt.refs = 0;
	fwd.ro_rt = &default_rt;
	ip_forward(&pkt, 0);
	assert(output_calls == 1 && output_route == (via_wg ? &wg_rt : &default_rt));
	/* the route taken is released, and ip_output() owns the packet */
	assert(wg_rt.refs == 0 && freed == 0);
}

/* the tunnel subnet overlaps the network of the main router: the route to the server is not
 * the default one, but leaves in clear by the uplink. The packet is dropped */
static void overlap(void)
{
	struct ip *ip = mtod(&pkt, struct ip *);

	memset(&pkt, 0, sizeof pkt);
	pkt.m_len = 40;
	pkt.m_pkthdr.rcvif = &lan;
	ip->ip_vhl = 0x45;
	ip->ip_len = 100;
	ip->ip_ttl = 64;
	nexthop = 0x01000064;
	output_error = output_calls = freed = icmp_calls = 0;
	wg_rt.rt_ifp = &uplink;
	wg_rt.refs = 0;
	ip_forward(&pkt, 0);
	assert(!output_calls && freed == 1 && !icmp_calls && !wg_rt.refs);
}

int main(void)
{
	/* through the tunnel, too big with DF: the sender learns the MTU of the tunnel */
	forward(1, EMSGSIZE);
	assert(icmp_calls == 1 && icmp_type == ICMP_UNREACH && icmp_code == ICMP_UNREACH_NEEDFRAG);
	assert(icmp_mtu == 1420);
	/* the header quoted is the one received, not the translated one */
	((struct ip *)(void *)sent_header)->ip_ttl = 64;
	assert(!memcmp(icmp_header, sent_header, sizeof sent_header));
	/* sent, or refused for another reason: nothing goes back */
	forward(1, 0);
	assert(!icmp_calls);
	forward(1, ENETDOWN);
	assert(!icmp_calls);
	forward(1, ENOBUFS);
	assert(!icmp_calls);

	/* the normal route is as before */
	forward(0, 0);
	assert(!icmp_calls);
	forward(0, EMSGSIZE);
	assert(icmp_calls == 1 && icmp_code == ICMP_UNREACH_NEEDFRAG && icmp_mtu == 1500);
	forward(0, ENETDOWN);
	assert(icmp_calls == 1 && icmp_type == ICMP_UNREACH && icmp_code == ICMP_UNREACH_HOST);

	overlap();

	puts("ip_forward_test: all checks passed");
	return 0;
}
