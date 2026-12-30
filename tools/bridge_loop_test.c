/* Host test for tcpip/sys/net/bridge.c (built whole with -DBRIDGE_HOST_TEST): the Ethernet
 * cable on the same network as the Wi-Fi uplink, what must not be taken for it, muted ports and
 * phones that change port. The frames go through bridge_in() and bdg_forward() as in ether_input. */
#include <arpa/inet.h>
#include <assert.h>
#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/queue.h>
#include <sys/types.h>

/* ---- what bridge.c uses from the BSD headers ---- */
#define _KERNEL
#define ETHER_ADDR_LEN 6
#define ETHER_HDR_LEN 14
#define ETHERTYPE_IP 0x0800
#define IFNAMSIZ 16
#define IFT_ETHER 6
#define IFT_L2VLAN 135
#define IFF_UP 1
#define IFF_RUNNING 0x40
#define IFF_OACTIVE 0x400
#define M_MCAST 1
#define M_IFADDR 0
#define M_DONTWAIT 0
#define M_WAITOK 0
#define M_ZERO 0
#define IPFW_LOADED 0
#define IP_FW_PORT_DENY_FLAG 0x10000
#define BDG_LOADED 1
#define max_protohdr 40
struct mbuf { char *m_data; int m_len, m_flags; struct { int len; struct ifnet *rcvif; } m_pkthdr; char buf[128]; };
struct ifqueue { int n; };
struct ifnet {
	char *if_name;
	int if_unit, if_index, if_type, if_flags;
	unsigned long if_hwassist, if_obytes, if_omcasts;
	struct ifqueue if_snd;
	void (*if_start)(struct ifnet *);
	TAILQ_ENTRY(ifnet) if_link;
};
struct arpcom { struct ifnet ac_if; unsigned char ac_enaddr[6]; };
struct ether_header { unsigned char ether_dhost[6], ether_shost[6]; unsigned short ether_type; } __attribute__((packed));
struct ip { unsigned char ip_hl:4, ip_v:4; unsigned char ip_tos; unsigned short ip_len, ip_id, ip_off; char rest[12]; };
struct ip_fw_args { struct mbuf *m; struct ifnet *oif; void *rule; int divert_rule; void *next_hop; struct ether_header *eh; };
static int (*fr_checkp)(struct ip *, int, struct ifnet *, int, struct mbuf **);
static int (*ip_fw_chk_ptr)(struct ip_fw_args *);
static TAILQ_HEAD(, ifnet) ifnet = TAILQ_HEAD_INITIALIZER(ifnet);
static int if_index, hz = 100;
#define SYSCTL_HANDLER_ARGS void *oidp_, struct sysctl_req *req
struct sysctl_req { void *newptr; };
struct sysctl_oid { void *oid_arg1; int oid_arg2; const char *oid_name; };
static struct sysctl_oid oid_stub, *oidp = &oid_stub;
#define SYSCTL_DECL(x)
#define SYSCTL_PROC(...)
#define SYSCTL_INT(...)
#define SYSCTL_STRUCT(...)
static int sysctl_handle_int(void *o, void *a, int b, void *r) { (void)o; (void)a; (void)b; (void)r; return 0; }
static int sysctl_handle_string(void *o, void *a, int b, void *r) { (void)o; (void)a; (void)b; (void)r; return 0; }
#define malloc(n, type, flags) calloc(1, n)
#define free(p, type) free(p)
#define Bzero(p, n) memset(p, 0, n)
#define printf(...) logf_(__VA_ARGS__)
#define diag_printf(...) logf_(__VA_ARGS__)
#define panic(x) abort()
#define splimp() 0
#define splx(s) (void)(s)
#define min(a, b) ((a) < (b) ? (a) : (b))
#define max(a, b) ((a) > (b) ? (a) : (b))
#define timeout(f, h, t) ((void)0)
#define mtod(m, t) ((t)(m)->m_data)
#define IF_QFULL(q) 0
#define M_PREPEND(m, n, h) ((m)->m_data -= (n), (m)->m_len += (n), (m)->m_pkthdr.len += (n))
#define IFQ_ENQUEUE(q, m, err) ((err) = 0, sent_frame(last, m))
static char logtext[4096];
static int logs, events, connected;
static void logf_(const char *fmt, ...) { va_list a; va_start(a, fmt); vsnprintf(logtext, sizeof logtext, fmt, a); va_end(a); logs++; }
void health_event(const char *fmt, ...) { (void)fmt; events++; }
int lan_uplink_connected(void) { return connected; }
static unsigned char rept[6]; static int rept_on;
int lan_repeater_mac(const unsigned char *mac) { return rept_on && !memcmp(mac, rept, 6); }
unsigned long long cyg_current_time(void) { return 0; }
struct ifnet *net_extra_port_ra;
int CFG_get(int id, void *val) { (void)id; (void)val; return -1; }
void cyg_scheduler_lock(void) {}
void cyg_scheduler_unlock(void) {}
static int ifpromisc(struct ifnet *i, int on) { (void)i; (void)on; return 0; }
static void if_up(struct ifnet *i) { i->if_flags |= IFF_UP; }
static int live;	/* mbufs allocated and not freed */
static void m_freem(struct mbuf *m) { live--; (free)(m); }
static struct mbuf *m_pullup(struct mbuf *m, int n) { (void)n; return m; }
static struct mbuf *m_copypacket(struct mbuf *m, int h) { struct mbuf *c = (calloc)(1, sizeof *c); (void)h; live++; memcpy(c, m, sizeof *c); c->m_data = c->buf + (m->m_data - m->buf); return c; }
static void sent_frame(struct ifnet *to, struct mbuf *m);
static void m_copydata(struct mbuf *m, int off, int len, char *cp) { memcpy(cp, m->m_data + off, len); }
static unsigned int cl_used, cl_total = 600;	/* clusters in use (os/support.c) */
void net_cl_usage(unsigned int *used, unsigned int *total) { *used = cl_used; *total = cl_total; }
#include "../ra305x_ap_adv/ra305x_router/tcpip/include/net/bridge.h"
#include "bridge.c"
#undef printf

/* ---- the device: eth0, ra0, ra1, apcli0 ---- */
static struct arpcom port[4];
#define ETH (&port[0].ac_if)
#define RA0 (&port[1].ac_if)
#define RA1 (&port[2].ac_if)
#define UP  (&port[3].ac_if)
static const unsigned char bcast[6] = {255, 255, 255, 255, 255, 255};
static const unsigned char PHONE[6] = {0x3c, 1, 2, 3, 4, 5}, PC[6] = {0x3c, 1, 2, 3, 4, 6}, GW[6] = {0x28, 9, 9, 9, 9, 9};
static const unsigned char UNIT2[6] = {0, 0xe0, 0x20, 0x77, 0x77, 0x77};	/* another repeater */
static const unsigned char MCAST[6] = {1, 0, 0x5e, 0, 0, 0xfb};
static int out[4], drops, local;	/* frames sent on each port; what bridge_in decided */
static struct { int from_cable; unsigned char src[6], dst[6]; } air[4096];	/* the main router's network */
static int nair, same_net, uplink_mat = 1;

static void start(struct ifnet *i) { (void)i; }
static void sent_frame(struct ifnet *to, struct mbuf *m)
{
	struct ether_header *eh = (struct ether_header *)m->m_data;
	static struct mbuf *held;
	int p = to->if_index - 1;
	out[p]++;
	if ((to == ETH || to == UP) && same_net && nair < 4096) {
		air[nair].from_cable = to == ETH;
		memcpy(air[nair].src, to == UP && uplink_mat ? port[3].ac_enaddr : eh->ether_shost, 6);
		memcpy(air[nair].dst, eh->ether_dhost, 6);
		nair++;
	}
	/* bdg_forward still reads it for the counters */
	if (held) m_freem(held);
	held = m;
}
static struct mbuf *frame(const unsigned char *src, const unsigned char *dst, struct ifnet *in)
{
	struct mbuf *m = (calloc)(1, sizeof *m);
	struct ether_header *eh;
	live++;
	m->m_data = m->buf + 32;
	eh = (struct ether_header *)(m->m_data - ETHER_HDR_LEN);
	memcpy(eh->ether_dhost, dst, 6); memcpy(eh->ether_shost, src, 6); eh->ether_type = htons(0x0806);
	m->m_len = m->m_pkthdr.len = 46;
	m->m_pkthdr.rcvif = in;
	return m;
}
/* as ether_input: returns what bridge_in decided */
static struct ifnet *rx(struct ifnet *in, const unsigned char *src, const unsigned char *dst)
{
	struct mbuf *m = frame(src, dst, in);
	struct ether_header *eh = (struct ether_header *)(m->m_data - ETHER_HDR_LEN);
	struct ifnet *d = bridge_in(in, eh);
	if (d == BDG_DROP) { drops++; m_freem(m); return d; }
	if (d == BDG_LOCAL) { local++; m_freem(m); return d; }
	m = bdg_forward(m, eh, d);
	if (m) m_freem(m);
	return d;
}
/* as ether_output for a frame of the device itself */
static void tx(const unsigned char *dst)
{
	struct mbuf *m = frame(port[0].ac_enaddr, dst, NULL);
	m = bdg_forward(m, (struct ether_header *)(m->m_data - ETHER_HDR_LEN), ETH);
	if (m) m_freem(m);
}
/* bodies of group frames, from the byte after the Ethernet header; the ethertype goes with them */
struct body { unsigned int etype; int len; unsigned char b[64]; };
#define IP4_UDP(sport, dport, d0, d1, d2, d3) { ETHERTYPE_IP, 46, { 0x45, 0, 0, 46, 0, 1, 0, 0, 64, 17, 0, 0, \
	0, 0, 0, 0, d0, d1, d2, d3, (sport) >> 8, (sport) & 0xff, (dport) >> 8, (dport) & 0xff, 0, 26 } }
static const struct body dhcp_req = IP4_UDP(68, 67, 255, 255, 255, 255);
static const struct body dhcp_ack = IP4_UDP(67, 68, 255, 255, 255, 255);
static const struct body mdns = IP4_UDP(5353, 5353, 224, 0, 0, 251);
static const struct body udp = IP4_UDP(40000, 9999, 255, 255, 255, 255);
static const struct body arp = { 0x0806, 46, { 0, 1, 8, 0, 6, 4, 0, 1 } };
static const struct body ns = { 0x86dd, 64, { [0] = 0x60, [5] = 24, [6] = 58, [7] = 255,
	[8] = 0xfe, [9] = 0x80, [24] = 0xff, [25] = 0x02, [37] = 1, [38] = 0xff, [40] = 135 } };

/* a group frame from port in with the clusters at used: the local stack must get it back whole.
 * Returns the copies sent to the ports */
static int group(struct ifnet *in, const unsigned char *dst, const struct body *body, unsigned int used)
{
	struct mbuf *m = frame(in == UP ? GW : in == ETH ? PC : PHONE, dst, in), *r;
	struct ether_header *eh = (struct ether_header *)(m->m_data - ETHER_HDR_LEN);
	struct ifnet *d;

	eh->ether_type = htons(body->etype);
	memcpy(m->m_data, body->b, body->len);
	m->m_len = m->m_pkthdr.len = body->len;
	cl_used = used;
	memset(out, 0, sizeof out);
	d = bridge_in(in, eh);
	assert(d == BDG_BCAST || d == BDG_MCAST);
	r = bdg_forward(m, eh, d);
	assert(r == m && r->m_pkthdr.rcvif == TAILQ_FIRST(&ifnet));
	assert(r->m_len == body->len && r->m_pkthdr.len == body->len && !memcmp(r->m_data, body->b, body->len));
	m_freem(r);
	cl_used = 0;
	return out[0] + out[1] + out[2] + out[3];
}
static void clear(void) { memset(out, 0, sizeof out); drops = local = logs = 0; }
/* the main router's switch: a frame from the cable reaches the uplink radio and the other way,
 * without the driver's own echo on the uplink (ap_apcli.c). Returns the frames it moved. */
static int router_run(int limit)
{
	int k, moved = 0;
	for (k = 0; k < nair && moved < limit; k++, moved++) {
		unsigned char src[6], dst[6];
		memcpy(src, air[k].src, 6); memcpy(dst, air[k].dst, 6);
		if (air[k].from_cable) {
			if (memcmp(src, port[3].ac_enaddr, 6)) rx(UP, src, dst);
		} else rx(ETH, src, dst);
	}
	k = nair > limit;	/* frames still going round */
	nair = 0;
	return k ? -1 : moved;
}
static void tick(int n) { while (n--) bdg_timeout(0); }
static void boot(const char *cfg)
{
	static char *names[4] = {"eth", "ra", "ra", "apcli"};
	static const int units[4] = {0, 0, 1, 0};
	int i;
	bdg_loop_recent = bdg_own_seen = bdg_loop_report = bdg_loops = 0;
	if (ifp2sc) { do_bridge = 0; bridge_off(); }
	else {
		for (i = 0; i < 4; i++) {
			struct ifnet *p = &port[i].ac_if;
			unsigned char mac[6] = {0, 0xe0, 0x20, 0x11, 0x22, (unsigned char)(0x30 + i)};
			p->if_name = names[i]; p->if_unit = units[i]; p->if_index = i + 1; p->if_type = IFT_ETHER;
			p->if_flags = IFF_UP | IFF_RUNNING; p->if_start = start;
			memcpy(port[i].ac_enaddr, mac, 6);
			TAILQ_INSERT_TAIL(&ifnet, p, if_link);
		}
		if_index = 5;
		bdginit();
	}
	strcpy(bridge_cfg, cfg);
	BRG_start(1);
	connected = 1; same_net = nair = events = rept_on = 0; uplink_mat = 1;
	clear();
}
#define REPEATER "eth0, ra0, ra1, apcli0"

int main(void)
{
	int i, moved;

	/* the real loop: one ARP request of a phone, the cable in the main router */
	boot(REPEATER);
	same_net = 1;
	rx(RA0, PHONE, bcast);
	moved = router_run(4000);
	assert(moved > 0 && moved < 200);	/* it ends by itself, soon */
	assert(BDG_MUTED(ETH) && bdg_cut == ETH && bdg_cable_loop() && !BDG_MUTED(UP) && !BDG_MUTED(RA0));
	tick(1);
	assert(events == 1 && bdg_cable_loop());
	/* while the port is cut: clients work through the uplink, nothing goes out on the cable */
	clear();
	for (i = 0; i < 50; i++) { rx(RA0, PHONE, bcast); router_run(4000); }
	assert(out[0] == 0 && out[3] == 50);
	rx(UP, GW, PHONE);	/* the phone is still on ra0: the port did not move it */
	assert(out[1] >= 1 && !BDG_MUTED(UP) && !BDG_MUTED(RA0));
	/* management: from a PC on the port and from the uplink, and the answers leave */
	clear();
	assert(rx(ETH, PC, port[0].ac_enaddr) == BDG_LOCAL && rx(ETH, PC, bcast) == BDG_LOCAL);
	assert(rx(UP, GW, port[0].ac_enaddr) == BDG_LOCAL && out[0] + out[1] + out[2] + out[3] == 0);
	tx(PC);
	assert(out[0] == 1 && out[3] == 1);
	clear(); tx(bcast);	/* a broadcast of the device would come back through the uplink */
	assert(out[0] == 0 && out[1] == 1 && out[3] == 1);
	/* after 60 s it is tried again; the cable is still there: cut again, one line, no new event */
	tick(18);
	assert(bdg_cut == ETH);
	tick(1);
	assert(!bdg_cut && !BDG_MUTED(ETH) && bdg_cable_loop());
	nair = 0;
	rx(RA0, PHONE, bcast);
	moved = router_run(4000);
	assert(moved > 0 && moved < 200 && bdg_cut == ETH);
	clear(); tick(1);
	assert(events == 1 && logs == 1);
	/* cable removed: works again after 60 s, the warning ends, a new loop is a new event */
	same_net = 0; nair = 0;
	tick(19);
	assert(!bdg_cut);
	clear();
	assert(rx(ETH, PC, bcast) == BDG_BCAST && out[1] == 1 && out[3] == 1);
	tick(40);
	assert(!bdg_cable_loop());
	same_net = 1;
	rx(RA0, PHONE, bcast); router_run(4000); tick(1);
	assert(bdg_cut == ETH && events == 2);

	/* one MAC per client: the address the uplink uses for the phone comes back */
	boot(REPEATER);
	memcpy(rept, port[3].ac_enaddr, 3); memcpy(rept + 3, PHONE + 3, 3); rept_on = 1;
	for (i = 0; i < 9; i++) rx(ETH, rept, bcast);
	assert(!bdg_cut);
	rx(ETH, rept, bcast);
	assert(bdg_cut == ETH && !BDG_MUTED(UP));

	/* not a loop: a PC or a switch with many hosts on the cable, broadcasts included */
	boot(REPEATER);
	for (i = 0; i < 3000; i++) {
		unsigned char h[6] = {0x3c, 7, 7, 7, (unsigned char)(i >> 4), (unsigned char)i};
		rx(ETH, h, i & 1 ? bcast : MCAST);
		rx(UP, GW, bcast);
	}
	assert(!bdg_cut && !BDG_MUTED(ETH) && !BDG_MUTED(UP) && !BDG_MUTED(RA0) && !bdg_cable_loop());
	/* another repeater on the cable: same first 3 bytes, its own address */
	boot(REPEATER);
	for (i = 0; i < 1000; i++) rx(ETH, UNIT2, bcast);
	assert(!bdg_cut && out[1] == 1000 && out[3] == 1000);
	/* a single frame sent back, and a few in every tick for a long time */
	boot(REPEATER);
	assert(rx(ETH, port[3].ac_enaddr, bcast) == BDG_BCAST && !bdg_cut);
	for (i = 0; i < 500; i++) { rx(ETH, port[0].ac_enaddr, bcast); rx(ETH, port[3].ac_enaddr, MCAST); tick(1); }
	assert(!bdg_cut && !events);
	/* own unicast frames alone prove nothing */
	for (i = 0; i < 100; i++) rx(ETH, port[3].ac_enaddr, PHONE);
	assert(!bdg_cut);
	/* uplink not connected */
	boot(REPEATER);
	connected = 0;
	for (i = 0; i < 100; i++) rx(ETH, port[3].ac_enaddr, bcast);
	assert(!bdg_cut);
	/* cable uplink, gateway: no Wi-Fi uplink in the bridge */
	boot("eth0, ra0, ra1");
	for (i = 0; i < 100; i++) rx(ETH, port[0].ac_enaddr, bcast);
	assert(!bdg_cut);
	/* the port in another group of interfaces than the uplink */
	boot("ra0, apcli0, ra1:3, eth0:3");
	for (i = 0; i < 100; i++) rx(ETH, port[0].ac_enaddr, bcast);
	assert(!bdg_cut);

	/* a phone that comes back from the main router: the first frame goes through, no count */
	boot(REPEATER);
	for (i = 0; i < 40; i++) {
		rx(i & 1 ? RA1 : RA0, PHONE, bcast);
		assert(out[3] == i + 1);
	}
	assert(!bdg_loops && !BDG_MUTED(RA0) && !BDG_MUTED(RA1) && !logs);
	boot(REPEATER);
	rx(UP, PHONE, bcast); clear();
	assert(rx(RA0, PHONE, GW) != BDG_DROP && out[3] == 1 && !bdg_loops);
	rx(UP, GW, bcast); clear();
	rx(UP, GW, PHONE);
	assert(out[1] == 1 && out[0] + out[2] + out[3] == 0);

	/* the protection against real loops stays: addresses that keep going back and forth */
	boot(REPEATER);
	for (i = 0; i < 40; i++) { rx(RA0, PHONE, bcast); rx(UP, PHONE, bcast); }
	assert(BDG_MUTED(RA0) && !BDG_MUTED(UP));
	/* a muted port does not move addresses, nor learn new ones */
	clear();
	rx(RA0, PHONE, bcast); rx(RA0, PC, bcast);
	assert(local == 2 && !logs);
	rx(ETH, GW, PHONE); assert(out[3] == 1);
	rx(ETH, GW, PC); assert(out[1] == 0 && out[2] == 1 && out[3] == 2);
	/* the uplink is never the muted one */
	boot(REPEATER);
	for (i = 0; i < 40; i++) { rx(UP, PC, bcast); rx(ETH, PC, bcast); }
	assert(BDG_MUTED(ETH) && !BDG_MUTED(UP));
	tick(6);
	assert(!BDG_MUTED(ETH));

	/* many clusters in use: group frames from a port are not repeated, the device still gets them */
	boot(REPEATER);
	lvwr_mc_held = lvwr_mc_held_prio = 0;
	{
		/* limit: clusters in use from which the frame is not repeated */
		const struct { struct ifnet *in; const unsigned char *dst; const struct body *body; unsigned int limit; } c[] = {
			{ RA0, bcast, &udp, 420 }, { ETH, bcast, &udp, 420 }, { UP, MCAST, &udp, 420 },
			{ RA0, MCAST, &mdns, 510 }, { UP, MCAST, &mdns, 510 },
			{ RA0, bcast, &dhcp_req, 570 }, { UP, bcast, &dhcp_ack, 570 }, { ETH, bcast, &dhcp_ack, 570 },
			{ RA0, bcast, &arp, 570 }, { RA0, MCAST, &ns, 570 },
		};
		unsigned long held = 0, vital = 0;

		for (i = 0; i < (int)(sizeof c / sizeof *c); i++) {
			assert(group(c[i].in, c[i].dst, c[i].body, 0) == 3);
			assert(group(c[i].in, c[i].dst, c[i].body, c[i].limit - 1) == 3);
			assert(lvwr_mc_held == held);
			assert(group(c[i].in, c[i].dst, c[i].body, c[i].limit) == 0);
			assert(group(c[i].in, c[i].dst, c[i].body, 600) == 0);
			held += 2;
			vital += c[i].limit == 570 ? 2 : 0;
			assert(lvwr_mc_held == held && lvwr_mc_held_prio == vital);
		}
	}
	lvwr_mc_held = lvwr_mc_held_prio = 0;
	for (i = 0; i < 200; i++)
		assert(group(RA0, bcast, &udp, 600) == 0);
	assert(lvwr_mc_held == 200 && !lvwr_mc_held_prio);
	cl_total = 0;	/* unknown: repeated */
	assert(group(RA0, bcast, &udp, 600) == 3);
	cl_total = 600;
	/* not limited: unicast, also to an unknown address, and the device's own frames */
	rx(UP, GW, bcast); clear();
	cl_used = 600;
	rx(RA0, PHONE, GW);
	assert(out[3] == 1 && out[0] + out[1] + out[2] == 0);
	clear(); rx(RA0, PHONE, UNIT2);	/* never seen: to every port */
	assert(out[0] == 1 && out[1] == 0 && out[2] == 1 && out[3] == 1);
	clear(); tx(bcast);
	assert(out[0] + out[1] + out[2] + out[3] == 4);
	assert(lvwr_mc_held == 200);
	cl_used = 0;
	assert(live == 1);	/* only the last frame sent, kept by sent_frame */

	puts("PASS: bridge: group frames not repeated with many clusters in use");
	puts("PASS: bridge: cable on the uplink's network cut and tried again, no false alarms, muted ports, phones changing port");
	return 0;
}
