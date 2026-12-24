/* Host test for the NAT application proxies (ipfilter/ip_*_pxy.c, ip_proxy.c), with the real mbuf
 * functions: whatever a client sends, ip_len must stay equal to the data in the mbuf chain (a larger
 * one makes ip_output() fragment past the end of the chain: exception and restart), and FTP and RTSP
 * must keep working. tools/test_wifi_ui.py cuts the kernel functions into nat_alg_*.h. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <arpa/inet.h>
#include <sys/types.h>

typedef unsigned int u_32_t;
#define _KERNEL
#define KERNEL
#define __P(x) x
#define PROXY_DEBUG 0
#define M_PKTHDR 2
#define M_EXT 1
#define MT_DATA 1
#define MLEN 108
#define M_DONTWAIT 0
#define mtod(m, t) ((t)(m)->m_data)
#define min(a, b) ((a) < (b) ? (a) : (b))
#define MIN(a, b) ((a) < (b) ? (a) : (b))
struct mbuf {
	struct mbuf *m_next;
	char *m_data;
	int m_len, m_flags, m_type;
	struct { int len; } m_pkthdr;
	char m_dat[2048];
};
typedef struct mbuf mb_t;
static struct mbuf *mget(void)
{
	struct mbuf *m = calloc(1, sizeof *m);

	m->m_data = m->m_dat;
	return m;
}
#define m_getclr(a, b) mget()
#define m_get(a, b) mget()
static void m_cat(mb_t *m, mb_t *n) { abort(); }
static mb_t *m_pullup2(mb_t *m, int len) { abort(); }
/* as in ip_fil.c: the packet header, not the chain */
static int mbufchainlen(mb_t *m) { return m->m_pkthdr.len; }
#include "nat_alg_mbuf.h"

typedef struct ip { uint8_t ip_hl:4, ip_v:4, ip_tos; u_short ip_len, ip_id, ip_off; uint8_t ip_ttl, ip_p; u_short ip_sum; struct in_addr ip_src, ip_dst; } ip_t;
typedef struct { u_short th_sport, th_dport; u_32_t th_seq, th_ack; uint8_t th_x2:4, th_off:4, th_flags; u_short th_win, th_sum, th_urp; } tcphdr_t;
typedef struct { u_short uh_sport, uh_dport, uh_ulen, uh_sum; } udphdr_t;
#define TH_FIN 1
#define TH_SYN 2
#define TH_RST 4
typedef struct frentry { int fr_ref, fr_flags; } frentry_t;
typedef struct { u_32_t fi_saddr, fi_daddr; int fi_p, fi_fl; } fi_t;
#define fin_fl fin_fi.fi_fl
#define fin_p fin_fi.fi_p
#define FI_FRAG 2
typedef struct {
	void *fin_ifp;
	fi_t fin_fi;
	struct in_addr fin_src, fin_dst;
	u_short fin_data[2], fin_out, fin_hlen, fin_plen, fin_dlen;
	char *fin_dp;
	frentry_t *fin_fr;
	void *fin_mp;
} fr_info_t;
typedef struct ipnat { int x; } ipnat_t;
typedef struct nat {
	int nat_dir, nat_p, nat_flags;
	u_32_t nat_age;
	struct in_addr nat_inip, nat_oip, nat_outip;
	u_short nat_inport, nat_outport;
	void *nat_ifp;
	ipnat_t *nat_ptr;
	void *nat_aps;
	struct { void *rule; } nat_fstate;
} nat_t;
enum { NAT_INBOUND, NAT_OUTBOUND };
#define IPN_TCP 1
#define IPN_UDP 2
#define FI_W_DADDR 4
#define FI_W_SPORT 8
#define FI_W_DPORT 16
#define NAT_NOTRULEPORT 0x1000
#define FR_INQUE 1
#define FR_OUTQUE 1
#define FR_PASS 1
#define FR_QUICK 1
#define FR_KEEPSTATE 1

/* every block is counted: what a closed session leaves behind is a leak */
static int blocks;
static void *kget(size_t n) { blocks++; return malloc(n); }
static void kput(void *p) { blocks--; free(p); }
#define KMALLOC(a, t) ((a) = (t)kget(sizeof(*(a))))
#define KMALLOCS(a, t, n) ((a) = (t)kget(n))
#define KFREE(p) kput(p)
#define KFREES(p, n) kput(p)
#define diag_printf printf
#define ATOMIC_DEC32(x) ((x)--)
#define WRITE_ENTER(x)
#define RWLOCK_EXIT(x)

struct ap_session;
typedef struct aproxy {
	u_char apr_enable;
	const char *apr_label;
	u_char apr_p;
	int apr_ref, apr_flags;
	int (*apr_new)();
	void (*apr_del)();
	int (*apr_inpkt)(), (*apr_outpkt)(), (*apr_match)();
} aproxy_t;
typedef struct ap_session {
	aproxy_t *aps_apr;
	u_char aps_sel[2];
	u_32_t aps_seqmin[2];
	int aps_seqoff[2];
	u_32_t aps_ackmin[2];
	int aps_ackoff[2];
	u_int aps_flags;
	unsigned long long aps_bytes, aps_pkts;
	void *aps_nat, *aps_data;
	int aps_p, aps_psiz;
	struct ap_session *aps_next;
} ap_session_t;
#define APR_ERR(x) (((x) & 0xffff) << 16)
#define APR_EXIT(x) (((x) >> 16) & 0xffff)
#define APR_INC(x) ((x) & 0xffff)
static ap_session_t *ap_sess_list;
static struct { int fr_tcpbad; } frstats[2];
/* the checksum is not the subject: always right */
static u_short fr_tcpsum(mb_t *m, ip_t *ip, tcphdr_t *t) { return 0; }
static void appr_free(aproxy_t *a) { a->apr_ref--; }

#define FTP_BUFSZ 320
typedef struct ftpside {
	char *ftps_rptr, *ftps_wptr;
	void *ftps_ifp;
	u_32_t ftps_seq[2], ftps_len;
	int ftps_junk, ftps_cmds, ftps_cmd, reply_feat;
	char ftps_buf[FTP_BUFSZ];
} ftpside_t;
typedef struct ftpinfo { int ftp_passok, ftp_incok; ftpside_t ftp_side[2]; } ftpinfo_t;
typedef u_32_t ipsec_cookie_t[2];
typedef struct { ipsec_cookie_t ipsc_icookie, ipsc_rcookie; int ipsc_rckset; nat_t *ipsc_nat; } ipsec_pxy_t;
struct esp_pxy { unsigned long spi[2]; };

static long fr_defnatage = 180;
ipnat_t *nat_default_rule;
static struct { int ns_memfail; } nat_stats;
#define WAN "1.2.3.4"
#define CLIENT "10.0.2.50"
#define SERVER "9.9.9.9"
static struct in_addr addr(const char *s) { struct in_addr a; a.s_addr = inet_addr(s); return a; }
/* the sessions the proxies open */
static struct { u_32_t in, out; int inport, outport; } maps[64];
static int nmaps, data_sessions;
static nat_t *nat_outlookup(fr_info_t *f, int fl, int p, struct in_addr s, struct in_addr d, int w) { return 0; }
static nat_t *nat_inlookup(fr_info_t *f, int fl, int p, struct in_addr s, struct in_addr d, int w)
{
	static nat_t n;
	int i;

	for (i = 0; i < nmaps; i++)
		if (maps[i].outport == ntohs(f->fin_data[1]))
			return &n;
	return 0;
}
static nat_t *nat_new(fr_info_t *f, ip_t *ip, ipnat_t *r, nat_t **s, u_int fl, int dir)
{
	static nat_t n;

	data_sessions++;
	n.nat_outip = addr(WAN);
	n.nat_outport = htons(50000);
	return &n;
}
static nat_t *nat_alloc(int dir, int flags) { static nat_t n; return &n; }

#include "nat_alg_lib.h"
#include "ip_rtsp_pxy.c"
#undef isdigit
#include "ip_ftp_pxy.c"
#include "ip_ipsec_pxy.c"
#include "ip_l2tp_pxy.c"
#include "ip_tftp_pxy.c"
#include "ip_mms_pxy.c"
#include "nat_alg_proxy.h"

int nat_setup(nat_t *n, unsigned srcip, unsigned dstip, unsigned nip, int p, int sport, int dport, int nport)
{
	assert(nmaps < 64);
	maps[nmaps].in = srcip;
	maps[nmaps].out = nip;
	maps[nmaps].inport = ntohs(sport);
	maps[nmaps++].outport = ntohs(nport);
	return 0;
}

static aproxy_t ftp = { 1, "ftp", IPPROTO_TCP, 0, 0, ippr_ftp_new, NULL, ippr_ftp_in, ippr_ftp_out, NULL };
static aproxy_t rtsp = { 1, "rtsp", IPPROTO_TCP, 0, 0, ippr_rtsp_new, NULL, ippr_rtsp_in, ippr_rtsp_out, NULL };
static aproxy_t ipsec = { 1, "ipsec", IPPROTO_UDP, 0, 0, ippr_ipsec_new, ippr_ipsec_del, NULL, ippr_ipsec_out, ippr_ipsec_match };
static aproxy_t l2tp = { 1, "l2tp", IPPROTO_UDP, 0, 0, ippr_l2tp_new, NULL, NULL, NULL, ippr_l2tp_match };
static aproxy_t tftp = { 1, "tftp", IPPROTO_UDP, 0, 0, NULL, NULL, NULL, ippr_tftp_out, NULL };
static aproxy_t mms = { 1, "mms", IPPROTO_TCP, 0, 0, NULL, NULL, NULL, ippr_mms_out, NULL };

/* a packet of n bytes of data, with pad bytes after ip_len */
static fr_info_t fin;
static mb_t *mp;
static ip_t *ip;
static void packet(int proto, const void *data, int n, u_32_t seq, int out, int pad)
{
	int h = proto == IPPROTO_TCP ? 20 : 8, i;
	mb_t *m = mget();
	tcphdr_t *t;

	while (mp) { mb_t *x = mp->m_next; free(mp); mp = x; }
	mp = m;
	m->m_flags = M_PKTHDR | M_EXT;
	m->m_len = m->m_pkthdr.len = 20 + h + n + pad;
	ip = (ip_t *)m->m_data;
	ip->ip_hl = 5;
	ip->ip_v = 4;
	ip->ip_len = 20 + h + n;
	ip->ip_p = proto;
	ip->ip_src = addr(out ? CLIENT : SERVER);
	ip->ip_dst = addr(out ? SERVER : WAN);
	memset(&fin, 0, sizeof fin);
	fin.fin_p = proto;
	fin.fin_src = ip->ip_src;
	fin.fin_dst = ip->ip_dst;
	fin.fin_out = out;
	fin.fin_hlen = 20;
	fin.fin_plen = ip->ip_len;
	fin.fin_dlen = h + n;
	fin.fin_dp = (char *)(ip + 1);
	fin.fin_mp = &mp;
	if (proto == IPPROTO_TCP) {
		t = (tcphdr_t *)fin.fin_dp;
		t->th_off = 5;
		t->th_seq = htonl(seq);
		t->th_ack = htonl(1);
	}
	memcpy(fin.fin_dp + h, data, n);
	for (i = 0; i < pad; i++)
		fin.fin_dp[h + n + i] = 0x5a;
}

/* the data of the packet, from every mbuf; its length must be the one ip_len gives */
static char text[2048];
static const char *payload(int pad)
{
	int n = 0, h = 20 + (ip->ip_p == IPPROTO_TCP ? 20 : 8);
	mb_t *m;

	for (m = mp; m; m = m->m_next)
		n += m->m_len;
	assert(n == ip->ip_len + pad && fin.fin_plen == ip->ip_len && fin.fin_dlen == ip->ip_len - 20);
	m_copydata(mp, h, n - h, text);
	text[n - h - pad] = 0;
	return text;
}

static void open_nat(nat_t *nat, aproxy_t *a, int dir)
{
	memset(nat, 0, sizeof *nat);
	nat->nat_dir = dir;
	nat->nat_inip = addr(CLIENT);
	nat->nat_oip = addr(SERVER);
	nat->nat_outip = addr(WAN);
	fin.fin_p = a->apr_p;
	assert(appr_new(&fin, nat, a) == 0 && nat->nat_aps);
}
static void close_nat(nat_t *nat)
{
	aps_free(nat->nat_aps);
	nat->nat_aps = NULL;
	assert(blocks == 0 && !ap_sess_list);
}

/* a segment from the client (out) or from the server */
static int seg(nat_t *nat, const char *data, u_32_t seq, int out)
{
	packet(IPPROTO_TCP, data, strlen(data), seq, out, 0);
	return appr_check(ip, &fin, nat);
}
static void login(nat_t *nat, int dir)
{
	open_nat(nat, &ftp, dir);
	((ftpinfo_t *)((ap_session_t *)nat->nat_aps)->aps_data)->ftp_passok = FTPXY_GO;
}

#define PORT_CMD "PORT 10,0,2,50,195,80\r\n"
static void test_ftp(void)
{
	nat_t nat;
	char big[400];
	int i;

	/* active mode: the address of the unit and the port of the session opened for the data */
	login(&nat, NAT_OUTBOUND);
	data_sessions = 0;
	assert(seg(&nat, PORT_CMD, 100, 1) == 1 && data_sessions == 1);
	assert(!strcmp(payload(0), "PORT 1,2,3,4,195,80\r\n"));
	/* the same with padding after the packet */
	packet(IPPROTO_TCP, "NOOP\r\n", 6, 123, 1, 6);
	assert(appr_check(ip, &fin, &nat) == 1 && !strcmp(payload(6), "NOOP\r\n"));
	/* passive mode of a client: nothing to translate */
	assert(seg(&nat, "PASV\r\n", 129, 1) == 1 && !strcmp(payload(0), "PASV\r\n"));
	assert(seg(&nat, "227 Entering Passive Mode (9,9,9,9,20,21).\r\n", 1, 0) == 1);
	assert(!strcmp(payload(0), "227 Entering Passive Mode (9,9,9,9,20,21).\r\n"));
	close_nat(&nat);

	/* passive mode of a server behind a forwarded port */
	login(&nat, NAT_INBOUND);
	assert(seg(&nat, "227 Entering Passive Mode (10,0,2,50,20,21).\r\n", 1, 1) == 1);
	assert(!strcmp(payload(0), "227 Entering Passive Mode (1,2,3,4,195,80)\r\n"));
	/* its reply in two segments goes through as it is */
	data_sessions = 0;
	assert(seg(&nat, "227 Entering Passive Mode (000000000000010,0,2,50,20,21)\r", 60, 1) == 1);
	assert(seg(&nat, "\n", 118, 1) == 1 && !strcmp(payload(0), "\n") && data_sessions == 0);
	close_nat(&nat);

	/* a padded command whose line feed comes alone */
	login(&nat, NAT_OUTBOUND);
	strcpy(big, "PORT ");
	for (i = 0; i < 80; i++)
		strcat(big, "0");
	strcat(big, "10,0,2,50,195,80\r");
	assert(seg(&nat, big, 100, 1) == 1 && !strcmp(payload(0), big));
	assert(seg(&nat, "\n", 100 + strlen(big), 1) == 1 && !strcmp(payload(0), "\n") && data_sessions == 0);
	close_nat(&nat);

	/* other commands in the same segment, before and after */
	login(&nat, NAT_OUTBOUND);
	assert(seg(&nat, PORT_CMD "NOOP\r\n", 100, 1) == 1 && !strcmp(payload(0), PORT_CMD "NOOP\r\n"));
	assert(seg(&nat, "NOOP\r\n" PORT_CMD, 200, 1) == 1 && !strcmp(payload(0), "NOOP\r\n" PORT_CMD));
	assert(data_sessions == 0);
	close_nat(&nat);

	/* not FTP: the session of the proxy goes with its memory */
	login(&nat, NAT_OUTBOUND);
	assert(seg(&nat, "\x16\x03\x01zzzzzz", 100, 1) == -1 && !nat.nat_aps && blocks == 0 && !ap_sess_list);
	assert(seg(&nat, "\x16\x03\x01zzzzzz", 100, 1) == 0);
}

static void setup_msg(char *b, const char *ports)
{
	sprintf(b, "SETUP rtsp://a/b RTSP/1.0\r\nCSeq: 1\r\nTransport: RTP/AVP;unicast;client_port=%s\r\n\r\n", ports);
}
static void reply_msg(char *b, const char *ports)
{
	sprintf(b, "RTSP/1.0 200 OK\r\nCSeq: 1\r\nTransport: RTP/AVP;unicast;client_port=%s;server_port=7000-7001\r\nSession: 12345678\r\n\r\n", ports);
}
static void rtsp_case(nat_t *nat, const char *ports, const char *mapped)
{
	char b[300], want[300];

	open_nat(nat, &rtsp, NAT_OUTBOUND);
	setup_msg(b, ports);
	setup_msg(want, mapped);
	assert(seg(nat, b, 1, 1) == 1 && !strcmp(payload(0), want));
}

static void test_rtsp(void)
{
	nat_t a, b;
	char m[300], want[300];

	nmaps = 0;
	/* two clients with the same ports: the second gets others, and its reply its own back */
	rtsp_case(&a, "5000-5001", "5000-5001");
	rtsp_case(&b, "5000-5001", "5020-5021");
	assert(nmaps == 4 && maps[2].inport == 5000 && maps[2].outport == 5020);
	reply_msg(m, "5000-5001");
	assert(seg(&a, m, 1, 0) == 1 && !strcmp(payload(0), m));
	reply_msg(m, "5020-5021");
	reply_msg(want, "5000-5001");
	assert(seg(&b, m, 1, 0) == 1 && !strcmp(payload(0), want));
	aps_free(b.nat_aps);
	close_nat(&a);
	/* longer and shorter replacement */
	rtsp_case(&a, "9990-9991", "9990-9991");
	close_nat(&a);
	rtsp_case(&a, "9990-9991", "10010-10011");
	reply_msg(m, "10010-10011");
	reply_msg(want, "9990-9991");
	assert(seg(&a, m, 1, 0) == 1 && !strcmp(payload(0), want));
	close_nat(&a);
	rtsp_case(&a, "65534-65535", "65534-65535");
	close_nat(&a);
	rtsp_case(&a, "65534-65535", "4000-4001");
	close_nat(&a);
	/* four media, then a reply with a port that is none of them: not touched */
	nmaps = 0;
	open_nat(&a, &rtsp, NAT_OUTBOUND);
	reply_msg(m, "6000-6001");
	assert(seg(&a, m, 1, 0) == 1);
	setup_msg(want, "6000-6001"); assert(seg(&a, want, 1, 1) == 1);
	setup_msg(want, "6002-6003"); assert(seg(&a, want, 200, 1) == 1);
	setup_msg(want, "6004-6005"); assert(seg(&a, want, 400, 1) == 1);
	setup_msg(want, "6006-6007"); assert(seg(&a, want, 600, 1) == 1);
	reply_msg(m, "7777-7778");
	assert(seg(&a, m, 500, 0) == 1 && !strcmp(payload(0), m));
	close_nat(&a);
}

/* a proxy that breaks the rule: its packet does not leave */
static int bad_inc;
static int bad_out(fr_info_t *f, ip_t *i, ap_session_t *s, nat_t *n) { i->ip_len += bad_inc; return 0; }
static void test_net(void)
{
	static aproxy_t bad = { 1, "bad", IPPROTO_UDP, 0, 0, NULL, NULL, NULL, bad_out, NULL };
	nat_t nat;
	int pad;

	open_nat(&nat, &bad, NAT_OUTBOUND);
	for (pad = 0; pad < 20; pad += 10)
		for (bad_inc = -2; bad_inc <= 2; bad_inc++) {
			packet(IPPROTO_UDP, "abcdef", 6, 0, 1, pad);
			assert(appr_check(ip, &fin, &nat) == (bad_inc ? -1 : 1));
		}
	close_nat(&nat);
}

static void test_udp(void)
{
	static const char ike[40] = "ICOOKIE_";
	nat_t nat;
	int n;

	/* IKE and L2TP packets of every length: a short one is no match and nothing is read past it */
	packet(IPPROTO_UDP, ike, sizeof ike, 0, 1, 0);
	open_nat(&nat, &ipsec, NAT_OUTBOUND);
	for (n = 0; n <= (int)sizeof ike; n++) {
		packet(IPPROTO_UDP, ike, n, 0, 1, 0);
		assert(ippr_ipsec_match(&fin, nat.nat_aps, &nat) == (n < 16 ? -1 : 0));
	}
	close_nat(&nat);
	packet(IPPROTO_UDP, ike, sizeof ike, 0, 1, 0);
	open_nat(&nat, &l2tp, NAT_OUTBOUND);
	for (n = -4; n <= (int)sizeof ike; n++) {
		packet(IPPROTO_UDP, ike, n < 0 ? 0 : n, 0, 1, 0);
		if (n < 0) {
			fin.fin_dlen += n;
			mp->m_len = mp->m_pkthdr.len += n;
		}
		assert(ippr_l2tp_match(&fin, nat.nat_aps, &nat) == (n < 12 ? -1 : 0));
	}
	close_nat(&nat);
	/* TFTP: the session of the answer is at the address this session uses */
	open_nat(&nat, &tftp, NAT_OUTBOUND);
	nat.nat_inport = htons(1069);
	nat.nat_outport = htons(2069);
	nmaps = 0;
	packet(IPPROTO_UDP, "\0\1file\0octet", 13, 0, 1, 0);
	assert(appr_check(ip, &fin, &nat) == 1);
	assert(nmaps == 1 && maps[0].in == inet_addr(CLIENT) && maps[0].out == inet_addr(WAN) && maps[0].inport == 1069 && maps[0].outport == 2069);
	close_nat(&nat);
}

static void test_mms(void)
{
#define MMS_HEAD "MSG 1 N 100\r\nContent-Type: text/x-msmsgsinvite; charset=UTF-8\r\n\r\nInvitation-Command: ACCEPT\r\n"
	nat_t nat;

	open_nat(&nat, &mms, NAT_OUTBOUND);
	assert(seg(&nat, MMS_HEAD "IP-Address: 10.0.2.51\r\nPort: 6891\r\n\r\n", 100, 1) == 1);
	assert(!strcmp(payload(0), MMS_HEAD "IP-Address: 1.2.3.4\r\nPort: 50000\r\n\r\n"));
	assert(seg(&nat, MMS_HEAD "IP-Address: 1111111111111111111111111111111111111111\r\nPort: 6891689168916891689168916891\r\n\r\n", 300, 1) == 1);
	payload(0);
	close_nat(&nat);
}

#define IPFT_SIZE 3
typedef struct ipfr { struct ipfr *ipfr_next; void *ipfr_data; } ipfr_t;
static ipfr_t *ipfr_heads[IPFT_SIZE], *ipfr_nattab[IPFT_SIZE];
#include "nat_alg_frag.h"
static void test_frag(void)
{
	int one, two;
	ipfr_t b = { NULL, &one }, a = { &b, &two };

	ipfr_nattab[1] = &a;
	ipfr_forget(&one);
	assert(b.ipfr_data == NULL && a.ipfr_data == &two);
}

int main(void)
{
	test_ftp();
	test_rtsp();
	test_net();
	test_udp();
	test_mms();
	test_frag();
	puts("PASS: NAT proxies: ip_len always equal to the data, FTP active and passive, two RTSP clients with the same ports, short IKE and L2TP packets, no memory left behind");
	return 0;
}
