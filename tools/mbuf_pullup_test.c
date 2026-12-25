/* Host test of m_pullup2 (tcpip/sys/kern/uipc_mbuf.c): when it fails, every mbuf is freed, the
 * one it allocated too. The function is cut from the source by tools/test_wifi_ui.py and pasted
 * at IMPLEMENTATION. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/types.h>

#define MHLEN 100
#define MCLBYTES 2048
#define M_EXT 1
#define M_PKTHDR 2
#define M_COPYFLAGS M_PKTHDR
#define M_DONTWAIT 1
#define min(a, b) ((a) < (b) ? (a) : (b))
#define mtod(m, t) ((t)(m)->m_data)

struct mbuf {
	struct mbuf *m_next;
	char *m_data;
	int m_len, m_flags, m_type;
	struct { int len; } m_pkthdr;
	struct { char *ext_buf; } m_ext;
	char buf[MCLBYTES];
};

static int live, clusters, MPFail;

static struct mbuf *get(void)
{
	struct mbuf *m = calloc(1, sizeof *m);

	live++;
	m->m_data = m->buf;
	return m;
}
#define MGET(m, how, type) ((m) = get())
#define MCLGET(m, how) do { if (clusters) { (m)->m_flags |= M_EXT; (m)->m_ext.ext_buf = (m)->buf; } } while (0)
static struct mbuf *m_free(struct mbuf *m)
{
	struct mbuf *n = m->m_next;

	free(m);
	live--;
	return n;
}
static void m_freem(struct mbuf *m) { while (m) m = m_free(m); }
static struct mbuf *m_pullup(struct mbuf *n, int len) { (void)len; return n; }

struct mbuf *
/* IMPLEMENTATION */

/* a packet of two mbufs */
static struct mbuf *packet(void)
{
	struct mbuf *a = get(), *b = get();
	int i;

	a->m_flags = M_PKTHDR;
	a->m_len = a->m_pkthdr.len = 50;
	b->m_len = 200;
	a->m_next = b;
	for (i = 0; i < 250; i++)
		if (i < 50)
			a->buf[i] = (char)i;
		else
			b->buf[i - 50] = (char)i;
	return a;
}

int main(void)
{
	struct mbuf *m;
	int i;

	clusters = 1;
	m = m_pullup2(packet(), 150);
	assert(m && m->m_len == 150 && MPFail == 0);
	for (i = 0; i < 150; i++)
		assert(m->m_data[i] == (char)i);
	m_freem(m);
	assert(live == 0);
	/* no cluster left */
	clusters = 0;
	assert(!m_pullup2(packet(), 150) && MPFail == 1 && live == 0);
	puts("PASS: m_pullup2 without a cluster leaks nothing");
	return 0;
}
