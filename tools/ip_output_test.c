/* Host test for ip_output (tcpip/sys/netinet/ip_output.c): the error exit must free the head of
 * the chain as it is at that moment. ip_insertoptions() may prepend an mbuf, and the filter's
 * m_pullup() may replace the head and free the old one. The function is cut from the source by
 * tools/test_wifi_ui.py and pasted at IMPLEMENTATION. */
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned short u_int16_t;
typedef unsigned char u_char;
typedef unsigned short u_short;
typedef unsigned long u_long;
typedef char *caddr_t;

struct in_addr { unsigned int s_addr; };
struct sockaddr { unsigned char sa_len, sa_family; char sa_data[14]; };
struct sockaddr_in { unsigned char sin_len, sin_family; unsigned short sin_port; struct in_addr sin_addr; char sin_zero[8]; };
struct mbuf;
struct rtentry;
struct ifnet { int if_mtu, if_flags, if_hwassist; struct { int ifq_len, ifq_maxlen; } if_snd;
	int (*if_output)(struct ifnet *, struct mbuf *, struct sockaddr *, struct rtentry *); };
struct rtentry { int rt_flags, rt_use; struct ifnet *rt_ifp; void *rt_ifa; struct sockaddr *rt_gateway;
	struct { unsigned long rmx_locks, rmx_mtu; } rt_rmx; };
struct route { struct rtentry *ro_rt; struct sockaddr ro_dst; };
struct in_ifaddr { struct { int if_opackets, if_obytes; } ia_ifa; struct ifnet *ia_ifp; struct sockaddr_in ia_addr;
	struct in_ifaddr *next; };
struct ip { unsigned char ip_vhl, ip_tos; short ip_len; unsigned short ip_id, ip_off; unsigned char ip_ttl, ip_p;
	unsigned short ip_sum; struct in_addr ip_src, ip_dst; };
struct mbuf { struct mbuf *m_next, *m_nextpkt; int m_type, m_flags, m_len; char *m_data;
	struct { int len, csum_flags, csum_data; struct ifnet *rcvif; } m_pkthdr; char buf[128]; };
struct in_multi { int unused; };
struct ip_moptions { unsigned char imo_multicast_ttl, imo_multicast_loop; struct ifnet *imo_multicast_ifp; int imo_multicast_vif; };
struct ip_fw_chain { int unused; };

#define M_BCAST		1
#define M_MCAST		2
#define M_FRAG		4
#define M_FIRSTFRAG	8
#define M_LASTFRAG	16
#define M_DONTWAIT	1
#define MT_HEADER	1
#define IP_FORWARDING	1
#define IP_RAWOUTPUT	2
#define IP_ROUTETOIF	0x10
#define IP_ALLOWBROADCAST 0x20
#define IP_DF		0x4000
#define IP_MF		0x2000
#define IPVERSION	4
#define RTF_UP		1
#define RTF_GATEWAY	2
#define RTF_HOST	4
#define RTF_BROADCAST	8
#define RTF_PRCLONING	16
#define RTV_MTU		1
#define AF_INET		2
#define INADDR_ANY	0
#define IFF_BROADCAST	2
#define IFF_LOOPBACK	8
#define IFF_MULTICAST	0x8000
#define IP_DEFAULT_MULTICAST_TTL 1
#define CSUM_IP		1
#define CSUM_DELAY_DATA	2
#define CSUM_DELAY_IP	1
#define CSUM_FRAGMENT	4
#define CSUM_IP_FRAGS	8
#define IP_FW_PORT_DENY_FLAG 0x40000
#define IP_VHL_BORING	0x45
#define IP_VHL_HL(v)	((v) & 0x0f)
#define IP_MAKE_VHL(v, hl) ((v) << 4 | (hl))
#define IN_MULTICAST(a)	(((a) & 0xf0000000u) == 0xe0000000u)
#define IA_SIN(ia)	(&(ia)->ia_addr)
#define ntohl(x)	(x)
#define htons(x)	(x)
#define HTONS(x)	((void)0)
#define NTOHS(x)	((void)0)
#define mtod(m, t)	((t)(void *)(m)->m_data)
#define RTFREE(r)	((void)(r))
#define TAILQ_FOREACH(v, head, field) for ((v) = *(head); (v); (v) = (v)->next)
#define IN_LOOKUP_MULTI(a, ifp, inm) ((inm) = 0)

static int live, sent;	/* mbufs allocated and not freed; packets handed to the interface */

static struct mbuf *mget(int len)
{
	struct mbuf *m = calloc(1, sizeof *m);

	assert(m);
	live++;
	m->m_data = m->buf;
	m->m_len = m->m_pkthdr.len = len;
	return m;
}
static void m_freem(struct mbuf *m)
{
	while (m) {
		struct mbuf *n = m->m_next;

		free(m);
		live--;
		m = n;
	}
}
static struct mbuf *m_free(struct mbuf *m) { struct mbuf *n = m->m_next; free(m); live--; return n; }
#define MGETHDR(m, how, type) ((m) = mget(0))
static struct mbuf *m_copy(struct mbuf *m, int off, int len) { (void)m; (void)off; return mget(len); }
static void m_adj(struct mbuf *m, int len) { m->m_len += len < 0 ? len : -len; }

static struct { int ips_localout, ips_noroute, ips_cantfrag, ips_odropped, ips_ofragments, ips_fragmented; } ipstat;
static struct { int sin_unused; } unused_;
static struct in_ifaddr *in_ifaddrhead;
static int ip_mrouter, rsvp_on, fw_enable, ip_id, max_linkhdr;
static int (*ip_fw_chk_ptr)(struct ip **, int, struct ifnet *, u_int16_t *, struct mbuf **,
	struct ip_fw_chain **, struct sockaddr_in **);

static struct ifnet ifn;
static struct rtentry rt;
static int no_route;

static void rtalloc_ign(struct route *ro, unsigned long ignore) { (void)ignore; ro->ro_rt = no_route ? 0 : &rt; }
static struct in_ifaddr *ifa_ifwithdstaddr(struct sockaddr *a) { (void)a; return 0; }
static struct in_ifaddr *ifa_ifwithnet(struct sockaddr *a) { (void)a; return 0; }
static int in_broadcast(struct in_addr a, struct ifnet *ifp) { (void)a; (void)ifp; return 0; }
static void ip_mloopback(struct ifnet *ifp, struct mbuf *m, struct sockaddr_in *d, int hlen) { (void)ifp; (void)m; (void)d; (void)hlen; }
static int ip_mforward(struct ip *ip, struct ifnet *ifp, struct mbuf *m, struct ip_moptions *imo) { (void)ip; (void)ifp; (void)m; (void)imo; return 0; }
static unsigned int ip_mcast_src(int vif) { return vif; }
static void in_delayed_cksum(struct mbuf *m) { (void)m; }
static int in_cksum(struct mbuf *m, int len) { (void)m; (void)len; return 0; }
static int in_cksum_hdr(struct ip *ip) { (void)ip; return 0; }
static int ip_optcopy(struct ip *ip, struct ip *jp) { (void)ip; (void)jp; return 0; }

/* like the real one with options to insert: a new head in front of the packet */
static struct mbuf *ip_insertoptions(struct mbuf *m, struct mbuf *opt, int *phlen)
{
	struct mbuf *n = mget(sizeof(struct ip));

	(void)opt;
	memcpy(n->m_data, m->m_data, sizeof(struct ip));
	n->m_pkthdr = m->m_pkthdr;
	n->m_next = m;
	*phlen = sizeof(struct ip);
	return n;
}

/* the filter: with "replace" it moves the head to a new mbuf and frees the old one (m_pullup) */
static int replace;
static int filter(struct ip *ip, int hlen, struct ifnet *ifp, int out, struct mbuf **mp)
{
	struct mbuf *m = *mp, *n;

	(void)ip; (void)hlen; (void)ifp; (void)out;
	if (!replace)
		return 0;
	n = mget(m->m_len);
	memcpy(n->m_data, m->m_data, m->m_len);
	n->m_pkthdr = m->m_pkthdr;
	n->m_next = m->m_next;
	m->m_next = 0;
	m_freem(m);
	*mp = n;
	return 0;
}
static int (*fr_checkp)(struct ip *, int, struct ifnet *, int, struct mbuf **) = filter;

/* IMPLEMENTATION */

static int output(struct ifnet *ifp, struct mbuf *m, struct sockaddr *dst, struct rtentry *r)
{
	(void)ifp; (void)dst; (void)r;
	sent++;
	m_freem(m);
	return 0;
}

/* a packet of len bytes with "don't fragment" */
static int send_df(int len, struct mbuf *opt)
{
	struct route ro;
	struct mbuf *m = mget(40);
	struct ip *ip = mtod(m, struct ip *);

	memset(&ro, 0, sizeof ro);
	ip->ip_vhl = IP_VHL_BORING;
	ip->ip_len = len;
	ip->ip_off = IP_DF;
	ip->ip_dst.s_addr = 0x0a000001;
	ip->ip_src.s_addr = 0x0a000002;
	m->m_pkthdr.len = len;
	return ip_output(m, opt, &ro, IP_FORWARDING, 0);
}

int main(void)
{
	static struct mbuf opt;

	ifn.if_mtu = 100;
	ifn.if_snd.ifq_maxlen = 50;
	ifn.if_output = output;
	rt.rt_flags = RTF_UP;
	rt.rt_ifp = &ifn;

	assert(send_df(80, 0) == 0 && sent == 1 && !live);
	/* too big: the chain is freed once, also when the filter replaced its head */
	assert(send_df(200, 0) == EMSGSIZE && sent == 1 && !live);
	replace = 1;
	assert(send_df(200, 0) == EMSGSIZE && sent == 1 && !live);
	replace = 0;
	/* options prepend an mbuf: it goes too */
	no_route = 1;
	assert(send_df(80, &opt) == EHOSTUNREACH && !live);
	puts("PASS: ip_output frees the current head of the chain on its error exit");
	return 0;
}
