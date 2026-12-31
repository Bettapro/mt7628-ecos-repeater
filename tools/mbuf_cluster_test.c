/* Host test for the failed cluster allocations counter (mbstat.m_cldrops): MCLALLOC of sys/mbuf.h
 * and m_clalloc, m_clalloc_wait of uipc_mbuf.c are pasted by tools/test_wifi_ui.py. */
#include <assert.h>
#include <stddef.h>

typedef char *caddr_t;

#define M_DONTWAIT	1
#define M_WAIT		0
#define PVM			0
#define EWOULDBLOCK	35
#define MCLWAKEUP()

union mcluster {
	union mcluster *mcl_next;
	char mcl_buf[64];
};

static struct {
	unsigned long m_clusters, m_clfree, m_wait, m_cldrops;
} mbstat;

static union mcluster pool[2], *mclfree;
static char mclrefcnt[2];
static int pool_left, m_clalloc_wid, mbuf_wait;
/* clusters that become available while a M_WAIT caller sleeps */
static int freed_in_sleep;

#define mtocl(x)	((union mcluster *)(x) - pool)

static int splimp(void) { return 0; }
static void splx(int s) { (void)s; }
static void *cyg_net_cluster_alloc(void) { return pool_left ? &pool[--pool_left] : NULL; }
static int tsleep(void *chan, int pri, const char *msg, int timo)
{
	(void)chan; (void)pri; (void)msg; (void)timo;
	pool_left = freed_in_sleep;
	return 0;
}

/* the reading of the cluster holders (lvwr_bufsnap.h): only the call of MCLALLOC is checked */
static unsigned int lvwr_bufsnap_trip = ~0u, snaps;
static void lvwr_bufsnap_alloc(void) { snaps++; }

int m_clalloc(int ncl, int how);
caddr_t m_clalloc_wait(void);

/* MCLALLOC */

/* IMPLEMENTATION */

static caddr_t get(int how)
{
	caddr_t p;

	MCLALLOC(p, how);
	return p;
}

int main(void)
{
	/* success costs nothing */
	pool_left = 1;
	assert(get(M_DONTWAIT) != NULL && mbstat.m_cldrops == 0);
	/* one count for each failed attempt */
	assert(get(M_DONTWAIT) == NULL && mbstat.m_cldrops == 1);
	assert(get(M_DONTWAIT) == NULL && mbstat.m_cldrops == 2);
	/* a wait that ends with a cluster is not a failure */
	freed_in_sleep = 1;
	assert(get(M_WAIT) != NULL && mbstat.m_cldrops == 2 && mbstat.m_wait == 1);
	/* a wait that ends without one counts once */
	freed_in_sleep = 0;
	assert(get(M_WAIT) == NULL && mbstat.m_cldrops == 3);
	/* never tripped before the supervision starts; then at the level, not below it */
	assert(snaps == 0);
	mbstat.m_clusters = 2;
	mbstat.m_clfree = 0;
	lvwr_bufsnap_trip = 4;
	pool_left = 1;
	mclfree = NULL;
	assert(get(M_DONTWAIT) != NULL && snaps == 0);
	mbstat.m_clusters = 3;
	mbstat.m_clfree = 0;
	pool_left = 1;
	mclfree = NULL;
	assert(get(M_DONTWAIT) != NULL && snaps == 1);
	return 0;
}
