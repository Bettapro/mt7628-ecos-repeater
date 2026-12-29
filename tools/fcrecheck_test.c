/* Host test of the NAT fast path across a rule change: flush_fcache and nat_check_fcache
 * (ip_fastnat.c) with the two translations that reach them, ip_natin and ip_natout_change
 * (ip_nat.c), and the block of fil.c that decides whether an outgoing packet is translated.
 * All of them are cut from the sources by tools/test_wifi_ui.py and pasted at FASTPATH, NAT
 * and PASS_OUT. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <netinet/in.h>
#include "lvwr_nat_age.h"

typedef unsigned int u_32_t;

#define IPN_TCP		0x001
#define IPN_UDP		0x002
#define IPN_TCPUDP	(IPN_TCP|IPN_UDP)
#define IPN_ICMPERR	0x008
#define IPN_ICMPQUERY	0x004
#define IPN_RF		(IPN_TCPUDP|IPN_ICMPERR)
#define IPN_DELETE	0x100
#define IPN_FILTER	0x200
#define IPN_NOTABMOVE	0x400
#define IPN_SPLIT	0x800
#define IPN_ROUNDR	0x1000
#define IPN_STICKY	0x2000
#define FI_WILDP	0x10000
#define FI_WILDA	0x20000
#define FI_W_SPORT	0x100
#define FI_W_DPORT	0x200
#define FM_OURSPORT	0x01000000
#define M_FORCEFORDWARD	1
#define IPN_TRIG	0x01000000
#define IPN_MULTIP	0x02000000
#define IPN_DMZ		0x08000000
#define IPN_INACTIVE_SCHED	0x10000000
/* FASTPATH_DEFINES */

#define NAT_OUTBOUND	0
#define NAT_INBOUND	1
#define NAT_MAP		1
#define NAT_REDIRECT	2
#define NAT_BIMAP	3
#define NAT_MAPBLK	4
#define FI_SHORT	1
#define FI_FRAG		2
#define FM_BADNAT	1
#define FR_PASS		0x1
#define FR_BLOCK	0x2
#define FR_NOMATCH	0x4
#define FR_ACCOUNT	0x8
#define TH_SYN		0x02
#define TH_OPENING	0x12
#define TCPS_SYN_RECEIVED	3
#define TCPS_ESTABLISHED	4
#define TCPS_CLOSE_WAIT		5
#define RTF_UP			1
#define DEFAULT_NAT_LONG_AGE	1
#define LARGE_NAT_PORT	0
#define USABLE_PORT	0
#define IPFILTER_VERSION 0

struct ifnet { int unused; };
typedef struct mbuf { int m_flags; struct { void *rcvif; } m_pkthdr; } mb_t;
typedef struct { int ip_v, ip_hl, ip_p; u_short ip_len, ip_id, ip_off, ip_sum; struct in_addr ip_src, ip_dst; } ip_t;
typedef struct { u_short th_sport, th_dport, th_sum; u_char th_flags; } tcphdr_t;
typedef struct { u_short uh_sport, uh_dport, uh_ulen, uh_sum; } udphdr_t;
typedef struct { u_char icmp_type, icmp_code; u_short icmp_cksum, icmp_id, icmp_seq; } icmphdr_t;
typedef struct frentry { u_int fr_flags; } frentry_t;
typedef struct {
	int fin_p, fin_off, fin_fl, fin_dlen, fin_out, fin_tcpf, fin_misc, fin_group, fin_rule;
	u_32_t fin_saddr, fin_daddr;
	struct { u_32_t fi_saddr, fi_daddr; } fin_fi;
	struct in_addr fin_src, fin_dst;
	u_short fin_data[2];
	void *fin_dp, *fin_ifp, *fin_nat, *fin_mp;
	frentry_t *fin_fr;
} fr_info_t;
struct rtentry { int rt_flags; void *rt_ifp; };

struct nat;
typedef struct ipnat {
	struct ipnat *in_mnext, *in_rnext, *in_next;
	void *in_ifp, *from_ifp, *in_apr;
	int in_flags, in_redir, in_hits, in_p, in_triguse;
	u_int in_age[2];
	u_32_t in_inmsk, in_inip, in_outmsk, in_outip;
	u_short in_pnext, in_port[2], in_pmin, in_pmax, in_dport;
	char in_plabel[8];
} ipnat_t;
typedef struct nat {
	struct nat *nat_next;
	u_int nat_flags, nat_age, nat_mssclamp;
	int nat_p, nat_dir, nat_lock;
	u_char nat_unreplied;
	struct { frentry_t *rule; } nat_fstate;
	struct rtentry *nat_rt, *nat_ort;
	struct in_addr nat_oip, nat_inip, nat_outip;
	u_short nat_oport, nat_inport, nat_outport;
	u_int nat_sumd[2];
	int nat_tcpstate[2];
	ipnat_t *nat_ptr;
	frentry_t *nat_fr;
	void *nat_aps, *nat_data, *nat_ifp;
} nat_t;
typedef struct { struct in_addr ipfr_src; u_short ipfr_new_ipid; } ipfr_t;

#define MUTEX_ENTER(x)		do { (void)(x); } while (0)
#define MUTEX_EXIT(x)		do { (void)(x); } while (0)
#define MUTEX_DOWNGRADE(x)	do { (void)(x); } while (0)
#define READ_ENTER(x)		do { (void)(x); } while (0)
#define WRITE_ENTER(x)		do { (void)(x); } while (0)
#define RWLOCK_EXIT(x)		do { (void)(x); } while (0)
#define ATOMIC_INCL(x)		((x)++)
#define LONG_SUM(x)		(((x) & 0xffff) + ((x) >> 16))
#define CALC_SUMD(a, b, s)	((s) = (b) - (a))
#define NAT_HASH_FN(a, b, c)	0
#define GETUNIT(n, v)		NULL

static int fr_nat_lock, ipf_nat, ipf_natrules_sz = 1, ipf_rdrrules_sz = 1, nat_masks, rdr_masks;
static struct { unsigned long ns_mapped[2], ns_wilds; } nat_stats;
static u_int fr_defnatage = 100, fr_defnaticmpage = 10;
static u_short ip_id;
static nat_t *nat_instances, *nat_list;
static ipnat_t *nat_rules[1], *rdr_rules[1], *nat_list_rules;
static void *ip_fastpath_noif[FASTPATH_NOIF_MAX];
static nat_t *found;		/* the session every incoming packet belongs to */

static struct rtentry *rtalloc1(struct sockaddr *sa, int report, unsigned long flags)
{ (void)sa; (void)report; (void)flags; return NULL; }
static void rtfree(struct rtentry *rt) { (void)rt; }
static nat_t *nat_inlookup() { return found; }
static nat_t *nat_new() { assert(!"no new session in this test"); return NULL; }
static nat_t *nat_icmp() { return NULL; }
static nat_t *nat_icmperror() { return NULL; }
static nat_t *nat_reflect_rule() { return NULL; }
static ipnat_t *nat_reflect = NULL;
static int nat_match() { return 0; }
static int appr_ok() { return 1; }
static int appr_new() { return 0; }
static void *appr_find() { return NULL; }
static int appr_check() { return 1; }
static int multip_match() { return 0; }
static int check_localport() { return 0; }
static int check_localport2() { return 0; }
static int check_icmpquerytype4(int t) { return t == 8 || t == 0; }
static void nat_mssclamp() { }
static void fr_tcp_age() { }
static void fix_outcksum() { }
static void fix_incksum() { }
static void diag_printf() { }
static int ipfr_nat_newfrag() { return 0; }
static ipfr_t *ipfr_nat_knownfrag() { return NULL; }

/* FASTPATH */

/* NAT */

/* the accounting lists of fil.c, unused here */
static frentry_t *ipacct[2][2];
static int fr_active;
static struct { unsigned long fr_acct; } frstats[2];
static u_int fr_scanlist() { return 0; }

static void pass_out(int out, u_int pass, ip_t *ip, fr_info_t *fin)
{
	frentry_t *fr = NULL, *list;
	void *m = NULL;
	int changed = 0;

	(void)list; (void)m;
/* PASS_OUT */
	(void)changed;
}

/* ---- tests ---- */
#define CLIENT	0x0a000002
#define SERVER	0x0a010003
#define FAST(n)		((n).nat_flags & IPN_FASTCACHE)
#define WAITS(n)	((n).nat_flags & IPN_FCRECHECK)

static struct ifnet lan, wan;
static struct rtentry rt = { RTF_UP, &wan }, ort = { RTF_UP, &lan };
static nat_t s;
static tcphdr_t ports;
static ip_t ip;

static fr_info_t packet(int out, nat_t *nat)
{
	fr_info_t f;

	memset(&f, 0, sizeof f);
	memset(&ip, 0, sizeof ip);
	memset(&ports, 0, sizeof ports);
	ip.ip_v = 4;
	ip.ip_p = s.nat_p;
	f.fin_p = s.nat_p;
	f.fin_out = out;
	f.fin_ifp = &wan;
	f.fin_dp = &ports;
	f.fin_nat = nat;
	f.fin_saddr = htonl(out ? CLIENT : SERVER);
	return f;
}

/* an outgoing packet of the session, with the verdict of the rules */
static void outgoing(u_int pass)
{
	fr_info_t f = packet(1, &s);

	pass_out(1, pass, &ip, &f);
}

/* a reply: translated on the way in, before the rules see it */
static void incoming(void)
{
	fr_info_t f = packet(0, NULL);

	assert(ip_natin(&ip, &f) == 1 && f.fin_nat == &s);
}

static void session(int p)
{
	memset(&s, 0, sizeof s);
	s.nat_p = p;
	s.nat_dir = NAT_OUTBOUND;
	s.nat_flags = p == IPPROTO_TCP ? IPN_TCP : IPN_UDP;
	s.nat_inip.s_addr = htonl(CLIENT);
	s.nat_oip.s_addr = htonl(SERVER);
	s.nat_rt = &rt;
	s.nat_ort = &ort;
	s.nat_tcpstate[0] = s.nat_tcpstate[1] = TCPS_ESTABLISHED;
	nat_instances = nat_list = found = &s;
}

static void rule_change(int p)
{
	session(p);
	outgoing(FR_PASS);
	assert(FAST(s) && !WAITS(s));
	s.nat_fstate.rule = NULL;
	flush_fcache();
	assert(!FAST(s) && WAITS(s));
}

static void test_cycle(int p)
{
	fr_info_t f;
	u_int base = p == IPPROTO_TCP ? IPN_TCP : IPN_UDP;

	rule_change(p);
	incoming();		/* the reply does not tell what the new rules say */
	incoming();
	assert(s.nat_flags == (base | IPN_FCRECHECK));
	outgoing(FR_BLOCK);	/* refused by the new rules: stays on the slow path */
	incoming();
	assert(s.nat_flags == (base | IPN_FCRECHECK));
	f = packet(0, &s);	/* passed, but not on its way out */
	pass_out(0, FR_PASS, &ip, &f);
	assert(s.nat_flags == (base | IPN_FCRECHECK));
	fr_nat_lock = 1;	/* NAT locked: nothing translated, nothing re-enabled */
	outgoing(FR_PASS);
	assert(s.nat_flags == (base | IPN_FCRECHECK));
	fr_nat_lock = 0;

	outgoing(FR_PASS);
	assert(s.nat_flags == (base | IPN_FASTCACHE));
	incoming();
	assert(s.nat_flags == (base | IPN_FASTCACHE));

	flush_fcache();		/* every rule change starts over */
	assert(s.nat_flags == (base | IPN_FCRECHECK));
	outgoing(FR_PASS);
	assert(s.nat_flags == (base | IPN_FASTCACHE));
}

/* A UDP session nobody has answered: short life and off the fast path until a packet comes the
 * other way, which for a port forward (opened from outside) is the outgoing one. */
static void test_unreplied(int dir)
{
	session(IPPROTO_UDP);
	s.nat_dir = dir;
	s.nat_unreplied = 1;
	/* more of the way that opened it */
	if (dir == NAT_OUTBOUND)
		outgoing(FR_PASS);
	else
		incoming();
	assert(!FAST(s) && s.nat_unreplied && s.nat_age == LVWR_NAT_UDP_UNREPLIED_AGE);
	/* the answer */
	if (dir == NAT_OUTBOUND)
		incoming();
	else
		outgoing(FR_PASS);
	assert(FAST(s) && !s.nat_unreplied && s.nat_age == fr_defnatage);
}

int main(void)
{
	static frentry_t block = { FR_BLOCK };

	test_cycle(IPPROTO_TCP);
	test_cycle(IPPROTO_UDP);
	test_unreplied(NAT_OUTBOUND);
	test_unreplied(NAT_INBOUND);

	/* re-checked, but the session no longer qualifies */
	rule_change(IPPROTO_TCP);
	s.nat_tcpstate[1] = TCPS_CLOSE_WAIT;
	outgoing(FR_PASS);
	assert(!FAST(s) && !WAITS(s));
	rule_change(IPPROTO_UDP);
	s.nat_fstate.rule = &block;
	outgoing(FR_PASS);
	assert(!FAST(s) && !WAITS(s));

	puts("PASS: NAT fast path after a rule change (off until an outgoing packet passes the new rules)");
	return 0;
}
