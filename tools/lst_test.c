/* Host test of the light state table (ip_state.c) and of the NAT fast-path flags (ip_fastnat.c). */
#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/types.h>
#include <netinet/in.h>

typedef unsigned int u_32_t;

typedef struct { int ip_v, ip_hl, ip_p; u_short ip_off; struct in_addr ip_src, ip_dst; } ip_t;
typedef struct { u_short th_sport, th_dport; } tcphdr_t;
typedef struct { u_char icmp_type, icmp_code; u_short icmp_cksum, icmp_id, icmp_seq; } icmphdr_t;
typedef struct frentry { struct frentry *fr_next; u_int fr_flags; int fr_ref; void *fr_ifa; } frentry_t;
typedef struct {
	int fin_p, fin_off, fin_fl, fin_dlen, fin_out;
	u_32_t fin_saddr, fin_daddr;
	u_short fin_data[2];
	void *fin_dp, *fin_ifp, *fin_nat;
	frentry_t *fin_fr;
} fr_info_t;
typedef struct { int unused; } mb_data_t;
typedef struct mbuf { struct { void *rcvif; } m_pkthdr; } mb_t;
struct ifnet { int unused; };

#define FI_SHORT	1
#define FI_FRAG		2
#define FR_PASS		0x1
#define FR_QUICK	0x2
#define FR_KEEPSTATE	0x4
#define ICMP_MINLEN	8
#define ICMP_ECHOREPLY	0
#define ICMP_UNREACH	3
#define ICMP_SOURCEQUENCH 4
#define ICMP_ECHO	8
#define ICMP_TIMXCEED	11
#define ICMP_PARAMPROB	12
#define ICMP_TSTAMP	13
#define ICMP_TSTAMPREPLY 14
#define ICMP_IREQ	15
#define ICMP_IREQREPLY	16
#define ICMP_MASKREQ	17
#define ICMP_MASKREPLY	18
#define ICMP_INFOTYPE(t)	((t) == ICMP_ECHOREPLY || (t) == ICMP_ECHO || (t) >= ICMP_TSTAMP)
#define ICMPERR_ICMPHLEN	8
#define ICMPERR_MAXPKTLEN	(20 + 8 + 20 + 8)
#define IP_OFFMASK	0x1fff

#define KMALLOCS(p, t, n)	((p) = (t)malloc(n))
#define KFREES(p, n)		free(p)

static int locks, spl_taken;
#define SPL_NET(s)	do { (s) = 0; locks++; spl_taken++; } while (0)
#define SPL_X(s)	do { (void)(s); locks--; } while (0)

/* rules: one verdict per list, and what each scan was asked */
static frentry_t *ipfilter[2][2];
static int fr_active;
static u_int fr_pass = FR_PASS;
static frentry_t list_head[2];
static u_int verdict[2];
static struct scan { int out; void *ifp; u_32_t saddr, daddr; u_short data[2]; } scans[8];
static int nscans;

static u_32_t fr_scanlist(u_int pass, ip_t *ip, fr_info_t *fin, void *m)
{
	struct scan *s = &scans[nscans++];

	(void)pass; (void)ip; (void)m;
	assert(nscans <= 8 && fin->fin_fr == &list_head[fin->fin_out]);
	s->out = fin->fin_out;
	s->ifp = fin->fin_ifp;
	s->saddr = fin->fin_saddr;
	s->daddr = fin->fin_daddr;
	s->data[0] = fin->fin_data[0];
	s->data[1] = fin->fin_data[1];
	return verdict[fin->fin_out];
}

static u_long fr_tcptimeout = 1000, fr_udptimeout = 100, fr_icmptimeout = 60, fr_icmpacktimeout = 6;

static int fr_tcp_age(u_long *age, u_char *state, fr_info_t *fin, int dir, int fsm)
{
	(void)state; (void)fin; (void)dir; (void)fsm;
	*age = 500;
	return 1;
}

static int frags;
static int ipfr_newfrag(ip_t *ip, fr_info_t *fin) { (void)ip; (void)fin; return frags++; }

static struct ifnet lan, guest, wan, vpn;
static u_32_t wan_side = 0x08080808, inside_session_src;

static int is_block_ifp(void *ifp) { return ifp == &wan; }
struct ifnet *ip_fwd_ifp(struct in_addr dst) { return dst.s_addr == wan_side ? &wan : &guest; }
static int nat_inside_session(int p, u_32_t src, u_short sp, u_32_t dst, u_short dp)
{
	(void)p; (void)sp; (void)dst; (void)dp;
	return src == inside_session_src;
}

/* eth1 is the Ethernet port of the guest network (ip_nat.c, tested by port_fwd_nat_test.c) */
static struct ifnet eth1;
void *nat_side_ifp(void *ifp) { return ifp == &eth1 ? &guest : ifp; }

/* STATE */

/* ---- fast path ---- */

#define TCPS_SYN_RECEIVED	3
#define TCPS_ESTABLISHED	4
#define TCPS_CLOSE_WAIT		5
#define RTF_UP			1

struct rtentry { int rt_flags; void *rt_ifp; };

/* FASTPATH_DEFINES */

typedef struct nat {
	struct nat *nat_next;
	u_int nat_flags;
	struct { frentry_t *rule; } nat_fstate;
	struct rtentry *nat_rt, *nat_ort;
	struct in_addr nat_oip, nat_inip;
	int nat_p, nat_dir;
	u_char nat_tcpstate[2], nat_unreplied;
} nat_t;

static nat_t *nat_instances;
static void *ip_fastpath_noif[FASTPATH_NOIF_MAX];
static nat_t *routed;		/* the session whose routes are looked up */
static struct rtentry new_rt, new_ort, *lookup_rt, *lookup_ort;
static int lookups, freed;
static struct rtentry *freed_rt[4];

static struct rtentry *rtalloc1(struct sockaddr *sa, int report, unsigned long flags)
{
	struct sockaddr_in *sin = (struct sockaddr_in *)sa;

	(void)report; (void)flags;
	lookups++;
	/* the fast path reads the routes without a lock: it is off before they change */
	assert(!(routed->nat_flags & IPN_FASTCACHE));
	return sin->sin_addr.s_addr == routed->nat_oip.s_addr ? lookup_rt : lookup_ort;
}

static void rtfree(struct rtentry *rt)
{
	/* an old route is released only once the session no longer points to it */
	assert(rt != routed->nat_rt || rt == lookup_rt);
	freed_rt[freed++ & 3] = rt;
}

/* FASTPATH */

/* ---- tests ---- */

#define CLIENT	0x0a000002
#define SERVER	0x0a010003
#define OTHER	0x0a020004

static tcphdr_t ports;
static icmphdr_t icmp;
static ip_t ip;

static fr_info_t packet(int p, int out, void *ifp, u_32_t src, u_32_t dst, int sp, int dp)
{
	fr_info_t f;

	memset(&f, 0, sizeof f);
	f.fin_p = p;
	f.fin_out = out;
	f.fin_ifp = ifp;
	f.fin_saddr = src;
	f.fin_daddr = dst;
	f.fin_dlen = 20;
	ports.th_sport = sp;
	ports.th_dport = dp;
	f.fin_dp = &ports;
	f.fin_data[0] = sp;
	f.fin_data[1] = dp;
	return f;
}

static fr_info_t echo(int out, void *ifp, u_32_t src, u_32_t dst, int id, int type)
{
	fr_info_t f = packet(IPPROTO_ICMP, out, ifp, src, dst, 0, 0);

	memset(&icmp, 0, sizeof icmp);
	icmp.icmp_type = type;
	icmp.icmp_id = id;
	f.fin_dp = &icmp;
	f.fin_data[0] = f.fin_data[1] = 0;
	*(u_char *)&f.fin_data[0] = type;
	return f;
}

static void add(fr_info_t f) { fr_lstate_add(&ip, &f, NULL); }

static int check(fr_info_t f)
{
	frentry_t *r = fr_lstate_check(&ip, &f, NULL);

	assert(locks == 0 && (r == NULL || r == &lst_rule));
	return r != NULL;
}

static void empty(void)
{
	int i;

	for (i = 0; lst_table != NULL && i < LST_HSIZE; i++)
		while (lst_table[i] != NULL)
			lst_unlink(&lst_table[i]);
	assert(fr_lstate_num == 0);
}

static void reload(u_int in, u_int out)
{
	fr_lstate_flush();
	verdict[0] = in;
	verdict[1] = out;
	nscans = 0;
}

static void test_add(void)
{
	struct mbuf m;

	spl_taken = 0;
	fr_lstate_expire();
	assert(spl_taken == 0);		/* nothing in use: the buckets are not walked */

	add(packet(IPPROTO_UDP, 0, &wan, CLIENT, SERVER, 1, 2));
	add(packet(IPPROTO_UDP, 0, &lan, CLIENT, wan_side, 1, 2));	/* the NAT session is its state */
	inside_session_src = CLIENT;
	add(packet(IPPROTO_UDP, 1, &guest, CLIENT, SERVER, 1, 2));
	inside_session_src = 0;
	add(echo(0, &lan, CLIENT, SERVER, 7, ICMP_ECHOREPLY));
	assert(fr_lstate_num == 0);

	add(packet(IPPROTO_UDP, 0, &lan, CLIENT, SERVER, 1000, 53));
	assert(fr_lstate_num == 1);
	add(packet(IPPROTO_UDP, 0, &lan, CLIENT, SERVER, 1000, 53));
	assert(fr_lstate_num == 1);	/* the same connection: one entry */

	assert(check(packet(IPPROTO_UDP, 0, &lan, CLIENT, SERVER, 1000, 53)));
	assert(check(packet(IPPROTO_UDP, 1, &guest, CLIENT, SERVER, 1000, 53)));
	assert(check(packet(IPPROTO_UDP, 0, &guest, SERVER, CLIENT, 53, 1000)));
	assert(check(packet(IPPROTO_UDP, 1, &lan, SERVER, CLIENT, 53, 1000)));
	assert(!check(packet(IPPROTO_UDP, 0, &vpn, SERVER, CLIENT, 53, 1000)));	/* another path */
	assert(!check(packet(IPPROTO_UDP, 0, &guest, SERVER, CLIENT, 53, 1001)));
	assert(!check(packet(IPPROTO_TCP, 0, &guest, SERVER, CLIENT, 53, 1000)));
	assert(fr_lstate_num == 1);
	empty();

	/* a packet going out was received on another interface */
	m.m_pkthdr.rcvif = &guest;
	{
		fr_info_t f = packet(IPPROTO_UDP, 1, &lan, CLIENT, SERVER, 1000, 53);
		fr_lstate_add(&ip, &f, &m);
	}
	assert(!check(packet(IPPROTO_UDP, 0, &vpn, CLIENT, SERVER, 1000, 53)));
	assert(check(packet(IPPROTO_UDP, 0, &guest, CLIENT, SERVER, 1000, 53)));
	empty();
}

/* CLIENT on lan -> SERVER on guest, both interfaces seen */
static void connection(void)
{
	empty();
	add(packet(IPPROTO_UDP, 0, &lan, CLIENT, SERVER, 1000, 53));
	assert(check(packet(IPPROTO_UDP, 1, &guest, CLIENT, SERVER, 1000, 53)));
}

static void test_recheck(void)
{
	const u_int keep = FR_PASS | FR_KEEPSTATE;

	ipfilter[0][0] = &list_head[0];
	ipfilter[1][0] = &list_head[1];

	/* both directions, asked for the opening packet even when a reply comes first */
	connection();
	reload(keep, FR_PASS);
	assert(check(packet(IPPROTO_UDP, 0, &guest, SERVER, CLIENT, 53, 1000)));
	assert(nscans == 2);
	assert(scans[0].out == 0 && scans[0].ifp == &lan && scans[1].out == 1 && scans[1].ifp == &guest);
	assert(scans[0].saddr == CLIENT && scans[0].daddr == SERVER && scans[0].data[0] == 1000 && scans[0].data[1] == 53);
	assert(scans[1].saddr == CLIENT && scans[1].data[0] == 1000 && scans[1].data[1] == 53);
	assert(check(packet(IPPROTO_UDP, 0, &lan, CLIENT, SERVER, 1000, 53)));
	assert(nscans == 2);		/* once per reload */

	/* the list that created it no longer keeps state */
	connection();
	reload(FR_PASS, keep);
	assert(!check(packet(IPPROTO_UDP, 0, &lan, CLIENT, SERVER, 1000, 53)));
	assert(nscans == 1 && fr_lstate_num == 0);

	/* the other list blocks it */
	connection();
	reload(keep, 0);
	assert(!check(packet(IPPROTO_UDP, 0, &lan, CLIENT, SERVER, 1000, 53)));
	assert(nscans == 2 && fr_lstate_num == 0);

	/* other interface not seen yet */
	empty();
	add(packet(IPPROTO_UDP, 0, &lan, CLIENT, SERVER, 1000, 53));
	reload(keep, 0);
	assert(check(packet(IPPROTO_UDP, 0, &lan, CLIENT, SERVER, 1000, 53)));
	assert(nscans == 1);

	/* opened by the device itself */
	empty();
	add(packet(IPPROTO_UDP, 1, &lan, CLIENT, SERVER, 1000, 53));
	reload(0, keep);
	assert(check(packet(IPPROTO_UDP, 1, &lan, CLIENT, SERVER, 1000, 53)));
	assert(nscans == 1 && scans[0].out == 1);

	/* ICMP: the reply is checked as the query */
	empty();
	add(echo(0, &lan, CLIENT, SERVER, 7, ICMP_ECHO));
	reload(keep, FR_PASS);
	assert(check(echo(0, &guest, SERVER, CLIENT, 7, ICMP_ECHOREPLY)));
	assert(nscans == 2 && scans[0].saddr == CLIENT && *(u_char *)&scans[0].data[0] == ICMP_ECHO);
	empty();
}

static int bucket_of(lstate_t *ls)
{
	int i;
	lstate_t *p;

	for (i = 0; i < LST_HSIZE; i++)
		for (p = lst_table[i]; p != NULL; p = p->ls_next)
			if (p == ls)
				return i;
	return -1;
}

static void fill(void)
{
	int i;

	empty();
	for (i = 0; i < LST_MAX; i++)
		add(packet(IPPROTO_UDP, 0, &lan, CLIENT, SERVER, 2000 + i, 53));
	assert(fr_lstate_num == LST_MAX && lst_free == NULL);
}

static void test_reclaim(void)
{
	lstate_t *ls, *near = NULL, *far = NULL;
	int i, d;

	fill();
	lst_reclaim_at = 0;
	fr_lstate_full = 0;
	for (i = 0; i < LST_HSIZE; i++)
		for (ls = lst_table[i]; ls != NULL; ls = ls->ls_next) {
			ls->ls_age = 100;
			if (i < LST_RECLAIM_SPAN)
				near = ls;
			else
				far = ls;
		}
	assert(near != NULL && far != NULL && bucket_of(near) < LST_RECLAIM_SPAN);
	near->ls_age = 5;
	far->ls_age = 1;
	add(packet(IPPROTO_UDP, 0, &lan, CLIENT, OTHER, 1, 53));
	assert(fr_lstate_num == LST_MAX && fr_lstate_full == 1);
	assert(lst_reclaim_at == LST_RECLAIM_SPAN);
	assert(near->ls_dst == OTHER);		/* the closest to its timeout in the window made room */
	assert(far->ls_dst == SERVER && far->ls_age == 1);	/* outside the window: not walked */

	/* an empty window: on to the first entry */
	empty();
	add(packet(IPPROTO_UDP, 0, &lan, CLIENT, SERVER, 1000, 53));
	for (d = 0; lst_table[d] == NULL; d++)
		;
	lst_reclaim_at = (d + 1) & (LST_HSIZE - 1);
	lst_reclaim();
	assert(fr_lstate_num == 0 && fr_lstate_full == 2);
	assert(lst_reclaim_at == (u_int)((d + 1) & (LST_HSIZE - 1)));
}

static void test_expire_sync_icmperror(void)
{
	union { u_char bytes[64]; u_long align; } err;
	icmphdr_t *ic = (icmphdr_t *)err.bytes;
	ip_t *oip = (ip_t *)(err.bytes + ICMPERR_ICMPHLEN);
	tcphdr_t *tcp = (tcphdr_t *)(oip + 1);
	fr_info_t f;

	connection();
	memset(&err, 0, sizeof err);
	ic->icmp_type = ICMP_UNREACH;
	oip->ip_v = 4;
	oip->ip_hl = sizeof(ip_t) >> 2;
	oip->ip_p = IPPROTO_UDP;
	oip->ip_src.s_addr = CLIENT;
	oip->ip_dst.s_addr = SERVER;
	tcp->th_sport = 1000;
	tcp->th_dport = 53;
	f = packet(IPPROTO_ICMP, 0, &guest, SERVER, CLIENT, 0, 0);
	f.fin_dp = ic;
	f.fin_dlen = ICMPERR_MAXPKTLEN - sizeof(ip_t);
	assert(check(f));
	f.fin_ifp = &vpn;
	assert(!check(f));
	f.fin_ifp = &guest;
	fr_lstate_flush();		/* not checked against the new rules yet */
	assert(!check(f));

	/* two ticks per second: gone when the age runs out */
	empty();
	fr_udptimeout = 3;
	add(packet(IPPROTO_UDP, 0, &lan, CLIENT, SERVER, 1000, 53));
	fr_lstate_expire();
	fr_lstate_expire();
	assert(fr_lstate_num == 1);
	fr_lstate_expire();
	assert(fr_lstate_num == 0 && locks == 0);
	fr_udptimeout = 100;

	/* reload: a keep state rule off the WAN keeps the entries */
	connection();
	list_head[0].fr_flags = FR_PASS | FR_KEEPSTATE;
	list_head[0].fr_ifa = &lan;
	list_head[1].fr_flags = FR_PASS;
	fr_lstate_sync();
	assert(fr_lstate_num == 1);
	list_head[0].fr_ifa = &wan;
	fr_lstate_sync();
	assert(fr_lstate_num == 0 && locks == 0);
}

static void test_fastpath(void)
{
	static struct rtentry rt = { RTF_UP, NULL }, ort = { RTF_UP, NULL };
	static nat_t a, b;
	static frentry_t block;

	a.nat_next = &b;
	nat_instances = &a;
	a.nat_p = IPPROTO_TCP;
	b.nat_p = IPPROTO_UDP;
	a.nat_rt = b.nat_rt = &rt;
	a.nat_ort = b.nat_ort = &ort;
	rt.rt_ifp = &wan;
	ort.rt_ifp = &lan;
	a.nat_tcpstate[0] = a.nat_tcpstate[1] = TCPS_ESTABLISHED;

	nat_check_fcache(&a, NULL);
	nat_check_fcache(&b, NULL);
	assert((a.nat_flags & IPN_FASTCACHE) && (b.nat_flags & IPN_FASTCACHE));

	/* a rule reload: off, and not back until the rules are passed again */
	a.nat_fstate.rule = &block;
	flush_fcache();
	assert(a.nat_flags == IPN_FCRECHECK && b.nat_flags == IPN_FCRECHECK && a.nat_fstate.rule == NULL);
	nat_check_fcache(&a, NULL);
	nat_check_fcache(&b, NULL);
	assert(!(a.nat_flags & IPN_FASTCACHE) && !(b.nat_flags & IPN_FASTCACHE));
	a.nat_flags = b.nat_flags = 0;

	a.nat_fstate.rule = &block;	/* a rule that does not pass */
	nat_check_fcache(&a, NULL);
	assert(a.nat_flags == 0);
	block.fr_flags = FR_PASS;
	nat_check_fcache(&a, NULL);
	assert(a.nat_flags == IPN_FASTCACHE);

	a.nat_tcpstate[1] = TCPS_CLOSE_WAIT;
	nat_check_fcache(&a, NULL);
	assert(a.nat_flags == 0);
	a.nat_tcpstate[1] = TCPS_SYN_RECEIVED;
	nat_check_fcache(&a, NULL);
	assert(a.nat_flags == 0);
	a.nat_tcpstate[1] = TCPS_ESTABLISHED;
	nat_check_fcache(&a, NULL);
	assert(a.nat_flags == IPN_FASTCACHE);

	/* an interface excluded from the fast path */
	ip_fastpath_noif[0] = &lan;
	nat_check_fcache(&a, NULL);
	assert(a.nat_flags == 0);
	ip_fastpath_noif[0] = NULL;

	/* a route went down: looked up again, with the fast path off meanwhile */
	routed = &a;
	a.nat_oip.s_addr = SERVER;
	a.nat_inip.s_addr = CLIENT;
	new_rt.rt_flags = new_ort.rt_flags = RTF_UP;
	new_ort.rt_ifp = &guest;
	lookup_rt = &new_rt;
	lookup_ort = &new_ort;
	rt.rt_flags = 0;
	a.nat_flags = IPN_FASTCACHE;
	nat_check_fcache(&a, NULL);
	assert(lookups == 2 && a.nat_rt == &new_rt && a.nat_ort == &new_ort);
	assert(freed == 2 && freed_rt[0] == &rt && freed_rt[1] == &ort && a.nat_flags == IPN_FASTCACHE);

	/* no route any more */
	new_rt.rt_flags = 0;
	lookup_rt = NULL;
	freed = 0;
	nat_check_fcache(&a, NULL);
	assert(a.nat_rt == NULL && a.nat_ort == NULL && a.nat_flags == 0);
	assert(freed == 3);		/* the found half, then the two old ones */
}

/* a wired host of the guest network: sent to on the Wi-Fi interface, it answers on the port */
static void test_port(void)
{
	empty();
	reload(FR_PASS, FR_PASS | FR_KEEPSTATE);
	add(packet(IPPROTO_TCP, 1, &guest, CLIENT, SERVER, 40000, 80));
	assert(fr_lstate_num == 1);
	assert(check(packet(IPPROTO_TCP, 0, &eth1, SERVER, CLIENT, 80, 40000)));
	assert(check(packet(IPPROTO_TCP, 0, &guest, SERVER, CLIENT, 80, 40000)));
	assert(!check(packet(IPPROTO_TCP, 0, &vpn, SERVER, CLIENT, 80, 40000)));
	empty();
}

int main(void)
{
	test_port();
	test_add();
	test_recheck();
	test_reclaim();
	test_expire_sync_icmperror();
	test_fastpath();
	printf("PASS: light state table (entries, reload re-check, reclaim window, expiry, ICMP errors) and NAT fast-path flags\n");
	return 0;
}
