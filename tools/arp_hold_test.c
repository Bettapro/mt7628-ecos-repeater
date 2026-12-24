/* Host test for the packets kept while an address is resolved (tcpip/sys/netinet/if_ether.c).
 * tools/test_wifi_ui.py cuts the state, arpresolve() and the two places that let a packet go. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/queue.h>

typedef unsigned char u_char;
typedef char *caddr_t;
struct mbuf { int m_flags, id; };
struct ifqueue { int a, b, c, d; };
struct in_addr { unsigned int s_addr; };
struct sockaddr { int sa_family; struct in_addr sin_addr; };
struct sockaddr_dl { int sdl_family, sdl_alen; u_char data[6]; };
struct ifaddr { struct sockaddr *ifa_addr; };
struct rtentry {
	struct { long rmx_expire; } rt_rmx;
	void *rt_llinfo;
	struct sockaddr_dl *rt_gateway;
	struct ifaddr *rt_ifa;
	int rt_flags;
};
struct ifnet { int if_flags; int (*if_output)(struct ifnet *, struct mbuf *, struct sockaddr *, struct rtentry *); };
struct arpcom { struct ifnet ac_if; u_char ac_enaddr[6]; };
#define rt_expire rt_rmx.rmx_expire
#define SIN(s) ((struct sockaddr *)(s))
#define SDL(s) (s)
#define LLADDR(s) ((s)->data)
#define rt_key(r) ((struct sockaddr *)0)
#define M_BCAST 1
#define M_MCAST 2
#define IFF_NOARP 1
#define RTF_REJECT 1
#define AF_LINK 18
#define LOG_DEBUG 0
#define ETHER_MAP_IP_MULTICAST(a, b)
#define log(...)
#define inet_ntoa(a) ""
#define bcopy(a, b, n) memcpy(b, a, n)
#define R_Free(p) free(p)
static u_char etherbroadcastaddr[6];
static long time_second = 1000;
static int arpt_down = 20, arp_maxtries = 5;

#define ENTRIES 600
static int live, freed[ENTRIES * 2], requests, last_sent;
static struct mbuf *packet(int id)
{
	struct mbuf *m = calloc(1, sizeof(*m));

	m->id = id;
	live++;
	return m;
}
static void m_freem(struct mbuf *m) { assert(m); freed[m->id]++; live--; free(m); }
static int output(struct ifnet *ifp, struct mbuf *m, struct sockaddr *d, struct rtentry *r)
{
	last_sent = m->id;
	live--;
	free(m);
	return 0;
}
#define arprequest(a, b, c, d) (requests++)
#define arplookup(a, b, c) NULL

/* IMPLEMENTATION */

static struct rtentry rt[ENTRIES];
static struct sockaddr_dl gate[ENTRIES];
static struct sockaddr own, to;
static struct ifaddr ifa = { &own };
static struct arpcom arpcom = { { 0, output } }, *ac = &arpcom;

static void answered(struct rtentry *rt)
{
	struct llinfo_arp *la = rt->rt_llinfo;

/* ANSWER */
}

static void deleted(struct rtentry *rt)
{
	struct llinfo_arp *la = rt->rt_llinfo;
	struct mbuf *held;

	(void)held;
/* DELETE */
	rt->rt_llinfo = 0;
}

static void send_to(int i, int id)
{
	u_char mac[6];

	if (!rt[i].rt_llinfo) {
		struct llinfo_arp *la = calloc(1, sizeof(*la));

		la->la_rt = &rt[i];
		rt[i].rt_llinfo = la;
		rt[i].rt_gateway = &gate[i];
		rt[i].rt_ifa = &ifa;
		rt[i].rt_expire = 1;
		gate[i].sdl_family = AF_LINK;
	}
	assert(arpresolve(ac, &rt[i], packet(id), &to, mac, &rt[i]) == 0);
}

int main(void)
{
	int i;

	/* a scan: only the last 32 packets are kept, the oldest go first, every address is asked */
	for (i = 0; i < 250; i++) {
		send_to(i, i);
		assert(live <= 32);
	}
	assert(live == 32 && requests == 250);
	for (i = 0; i < 250; i++)
		assert(freed[i] == (i < 250 - 32));

	/* a newer packet for the same address takes the place of its own, and the last turn */
	send_to(218, 300);
	assert(live == 32 && freed[218] == 1 && freed[219] == 0);
	send_to(400, 400);
	assert(live == 32 && freed[219] == 1 && freed[300] == 0);

	/* the reply sends the packet and leaves its place free; one without a packet sends nothing */
	answered(&rt[218]);
	assert(last_sent == 300 && live == 31);
	last_sent = -1;
	answered(&rt[218]);
	answered(&rt[0]);
	assert(last_sent == -1 && live == 31);
	send_to(401, 401);
	assert(live == 32 && freed[220] == 0);

	/* entries deleted by arptimer, in any order: no packet left, none freed twice */
	for (i = ENTRIES - 1; i >= 0; i--)
		if (rt[i].rt_llinfo && i % 2)
			deleted(&rt[i]);
	for (i = 0; i < ENTRIES; i++)
		if (rt[i].rt_llinfo)
			deleted(&rt[i]);
	assert(live == 0);
	for (i = 0; i < ENTRIES * 2; i++)
		assert(freed[i] <= 1);
	send_to(0, 500);
	assert(live == 1);
	deleted(&rt[0]);
	assert(live == 0);
	puts("PASS: packets held for ARP (limit, oldest first, reply, deletion)");
	return 0;
}
