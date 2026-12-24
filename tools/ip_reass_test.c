/* Host test for the limit of the fragments kept for reassembly (tcpip/sys/netinet/ip_input.c).
 * tools/test_wifi_ui.py cuts the state, ip_reass(), ip_freef() and ip_reass_room(). */
#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned char u_char;
typedef unsigned short u_short;
#define register
struct in_addr { unsigned int s_addr; };
struct ip { u_char ip_vhl, ip_p; u_short ip_id; int ip_len, ip_off; struct in_addr ip_src, ip_dst; };
struct mbuf {
	struct mbuf *m_next, *m_nextpkt;
	char *m_data;
	int m_len, m_flags;
	struct { void *header; int len, csum_flags, csum_data; } m_pkthdr;
	char dat[128];
};
#define M_FRAG 1
#define M_PKTHDR 2
#define M_DONTWAIT 0
#define MT_FTABLE 0
#define IPFRAGTTL 60
#define IP_MAXPACKET 65535
#define IP_VHL_HL(v) ((v) & 15)
#define mtod(m, t) ((t)(m)->m_data)
#define dtom(p) ((struct mbuf *)((char *)(p) - offsetof(struct mbuf, dat)))

static int live;
static struct mbuf *m_get(int how, int type)
{
	struct mbuf *m = calloc(1, sizeof(*m));

	m->m_data = m->dat;
	live++;
	return m;
}
static struct mbuf *m_free(struct mbuf *m) { live--; free(m); return NULL; }
static void m_freem(struct mbuf *m)
{
	while (m) {
		struct mbuf *n = m->m_next;

		m_free(m);
		m = n;
	}
}
/* lengths only: the data past the header is not there */
static void m_adj(struct mbuf *m, int n) { m->m_len -= n; }
static void m_cat(struct mbuf *m, struct mbuf *n)
{
	while (m->m_next)
		m = m->m_next;
	m->m_next = n;
}

/* STRUCT_IPQ */
static void insque(struct ipq *e, struct ipq *at)
{
	e->next = at->next;
	e->prev = at;
	at->next->prev = e;
	at->next = e;
}
static void remque(struct ipq *e) { e->prev->next = e->next; e->next->prev = e->prev; }
static struct { int ips_toolong, ips_fragdropped, ips_fragtimeout; } ipstat;
#define IPREASS_NHASH 64
static struct ipq ipq[IPREASS_NHASH];

/* IMPLEMENTATION */

/* one fragment, as ip_input() hands it over: 1 if it completes a datagram */
static int frag(int id, int off, int len, int more)
{
	struct ipq *head = &ipq[id % IPREASS_NHASH], *fp;
	struct mbuf *m = m_get(0, 0);
	struct ip *ip = mtod(m, struct ip *);

	ip->ip_vhl = 0x45;
	ip->ip_p = 17;
	ip->ip_id = id;
	ip->ip_off = off;
	ip->ip_len = len;
	m->m_len = 20 + len;
	m->m_flags = M_PKTHDR | (more ? M_FRAG : 0);
	m->m_pkthdr.header = ip;
	for (fp = head->next; fp != head; fp = fp->next)
		if (fp->ipq_id == id)
			break;
	m = ip_reass(m, fp == head ? 0 : fp, head);
	if (!m)
		return 0;
	assert(mtod(m, struct ip *)->ip_len == m->m_pkthdr.len - 20);
	m_freem(m);
	return 1;
}

static int datagram(int id, int size)
{
	int off, done = 0;

	for (off = 0; off < size; off += 1480)
		done += frag(id, off, size - off > 1480 ? 1480 : size - off, size - off > 1480);
	return done;
}

static void half_second(void)
{
	struct ipq *q;
	int i;

	for (i = 0; i < IPREASS_NHASH; i++)
		for (q = ipq[i].next; q != &ipq[i]; q = q->next)
			q->ipq_ttl--;
}

static void empty(void)
{
	int i;

	for (i = 0; i < IPREASS_NHASH; i++)
		while (ipq[i].next != &ipq[i])
			ip_freef(ipq[i].next);
	assert(nipq == 0 && live == 0);
}

/* mbufs in use: one for each fragment and one for the head of each datagram */
#define KEPT (live - nipq)

int main(void)
{
	int i, k, done;

	for (i = 0; i < IPREASS_NHASH; i++)
		ipq[i].next = ipq[i].prev = &ipq[i];

	/* legitimate datagrams, the largest too, one after the other: nothing is lost or left */
	for (i = 1; i <= 200; i++)
		assert(datagram(i, i % 2 ? 8192 : 65500) == 1);
	assert(live == 0 && nipq == 0 && ipstat.ips_fragdropped == 0);
	/* backwards and with overlaps: the count follows the fragments that are covered or refused */
	for (i = 1; i <= 200; i++) {
		for (k = 5; k > 0; k--)
			assert(!frag(i, k * 1480, 1480, k < 5));
		assert(!frag(i, 1480, 1480, 1));	/* again: refused */
		assert(!frag(i, 1480, 2960, 1));	/* begins like the first, goes on: trimmed */
		assert(!frag(i, 2000, 4000, 1));	/* covers the one at 2960 */
		assert(frag(i, 0, 1480, 1));
		assert(live == 0 && nipq == 0);
	}

	/* a host that never completes: many datagrams, then one of tiny fragments */
	for (i = 0; i < 1000; i++) {
		frag(i, 1480, 1480, 1);
		assert(KEPT <= 64);
	}
	assert(KEPT == 64);
	for (k = 1; k < 1000; k++) {
		frag(2000, k * 16, 8, 1);
		assert(KEPT <= 64);
	}
	/* and a legitimate one still gets through, whole */
	assert(datagram(3000, 65500) == 1);
	empty();

	/* the oldest goes first, whatever its list; the one being received is not touched */
	for (i = 0; i < 8; i++) {
		int id = 100 + (i * 37) % 64;

		for (k = 1; k <= 8; k++)
			frag(id, k * 1480, 1480, k < 8);
		half_second();
	}
	assert(KEPT == 64 && nipq == 8);
	frag(100, 0, 1480, 1);		/* completes the oldest one: the second is freed */
	done = 0;
	for (i = 1; i < 8; i++)
		done += frag(100 + (i * 37) % 64, 0, 1480, 1) << i;
	assert(done == 0xfc);
	empty();
	puts("PASS: fragments kept for reassembly (limit, large datagrams, overlaps, oldest first)");
	return 0;
}
