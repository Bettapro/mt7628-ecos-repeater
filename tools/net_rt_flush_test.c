/* Host test for the route flushes and the default route (lib/net_rt.c): the walks run with the
 * network locked and without the prune of cloned routes, which frees entries the walk still
 * holds; a default route already there is replaced. The static flush keeps the prune (the clones
 * are not static routes) and starts the walk again after each delete. RT_set_default, ifprt_delete,
 * RT_ifp_flush, ifart_delete, RT_ifa_flush, staticrt_delete and RT_staticrt_flush are cut from the source by tools/test_wifi_ui.py and pasted at
 * IMPLEMENTATION. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef int cyg_bool_t;

struct in_addr { unsigned int s_addr; };
struct sockaddr { char sa_data[16]; };
struct sockaddr_in { struct in_addr sin_addr; };
struct ifnet { int unused; };
struct radix_node { int unused; };
struct rtentry { struct radix_node node; struct sockaddr_in key; struct ifnet *rt_ifp; int rt_flags;
	struct sockaddr *rt_gateway; int parent, gone; };
struct radix_node_head { int (*rnh_walktree)(struct radix_node_head *, int (*)(struct radix_node *, void *), void *); };

#define AF_MAX		2
#define RTM_DELETE	2
#define RTF_CLONING	0x100
#define RTF_LLINFO	0x400
#define RTF_STATIC	0x800
#define RTF_PRCLONING	0x10000
#define rt_key(r)	((struct sockaddr *)&(r)->key)
#define rt_mask(r)	((struct sockaddr *)0)

static struct radix_node_head *rt_tables[AF_MAX + 1];
static struct rtentry tab[4];
static struct ifnet eth, other;
static int level, freed_walked;

static int splnet(void) { return level++; }
static void splx(int s) { level = s; }
static struct ifnet *ifunit(const char *name) { (void)name; return &eth; }

/* like rn_walktree: the next entry is chosen before the function runs */
static int walktree(struct radix_node_head *h, int (*f)(struct radix_node *, void *), void *arg)
{
	int i, next;

	(void)h;
	assert(level > 0);
	for (i = 0; i < 4; i = next) {
		int e = 0;

		for (next = i + 1; next < 4 && tab[next].gone; next++)
			;
		if (!tab[i].gone)
			e = f(&tab[i].node, arg);
		if (e)
			return e;	/* the walk stops here, as rn_walktree does */
		if (next < 4 && tab[next].gone) {
			freed_walked = 1;
			break;
		}
	}
	return 0;
}

/* like rtrequest: deleting a cloning route also deletes the routes cloned from it */
static int rtrequest(int req, struct sockaddr *dst, struct sockaddr *gw, struct sockaddr *mask,
	int flags, void *ret)
{
	struct rtentry *rt = (struct rtentry *)(void *)((char *)dst - offsetof(struct rtentry, key));
	int i;

	(void)gw; (void)mask; (void)flags; (void)ret;
	assert(req == RTM_DELETE && level > 0 && !rt->gone);
	rt->gone = 1;
	if (rt->rt_flags & (RTF_CLONING | RTF_PRCLONING))
		for (i = 0; i < 4; i++)
			if (!tab[i].gone && tab[i].parent == (int)(rt - tab) + 1)
				tab[i].gone = 1;
	return 0;
}

/* one default route */
static unsigned int default_gw, reachable;
static int adds, dels;
static cyg_bool_t RT_add_default(const char *intf, unsigned int gw)
{
	(void)intf;
	adds++;
	if (default_gw || gw != reachable)
		return 0;
	default_gw = gw;
	return 1;
}
static cyg_bool_t RT_del_default(const char *intf, unsigned int gw)
{
	(void)intf; (void)gw;
	dels++;
	if (!default_gw)
		return 0;
	default_gw = 0;
	return 1;
}

/* IMPLEMENTATION */

/* a default route and a network route, both cloning, each with a route cloned from it */
static void table(void)
{
	static const int flags[4] = { RTF_PRCLONING, 0, RTF_CLONING, 0 };
	static const int parent[4] = { 0, 1, 0, 3 };
	int i;

	memset(tab, 0, sizeof tab);
	for (i = 0; i < 4; i++) {
		tab[i].rt_ifp = &eth;
		tab[i].rt_flags = flags[i];
		tab[i].parent = parent[i];
		tab[i].key.sin_addr.s_addr = i;
	}
	freed_walked = 0;
}

int main(void)
{
	static struct radix_node_head head = { walktree };
	int i;

	rt_tables[AF_MAX] = &head;

	table();
	RT_ifp_flush("eth0");
	assert(!freed_walked && !level);
	for (i = 0; i < 4; i++)
		assert(tab[i].gone);

	/* routes of another interface stay */
	table();
	tab[2].rt_ifp = tab[3].rt_ifp = &other;
	RT_ifp_flush("eth0");
	assert(!freed_walked && tab[0].gone && tab[1].gone && !tab[2].gone && !tab[3].gone);

	table();
	RT_ifa_flush(1);
	assert(!level && tab[1].gone && !tab[0].gone && !tab[2].gone);

	/* static routes, each with a route cloned from it: all gone, their clones too */
	table();
	tab[0].rt_flags |= RTF_STATIC;
	tab[2].rt_flags |= RTF_STATIC;
	RT_staticrt_flush();
	assert(!freed_walked && !level);
	for (i = 0; i < 4; i++)
		assert(tab[i].gone);
	/* the others stay, the link layer entries too */
	table();
	tab[1].rt_flags |= RTF_STATIC | RTF_LLINFO;
	tab[2].rt_flags |= RTF_STATIC;
	RT_staticrt_flush();
	assert(!tab[0].gone && !tab[1].gone && tab[2].gone && tab[3].gone);

	/* no default route yet: added, nothing removed */
	reachable = 7;
	assert(RT_set_default("eth0", 7) && default_gw == 7 && adds == 1 && !dels);
	/* a new gateway with the old route still there: replaced */
	reachable = 9; adds = dels = 0;
	assert(RT_set_default("eth0", 9) && default_gw == 9 && adds == 2 && dels == 1);
	/* it cannot be added for another reason and there is no old route: one try */
	default_gw = 0; adds = dels = 0;
	assert(!RT_set_default("eth0", 5) && !default_gw && adds == 1 && dels == 1);

	puts("net_rt_flush_test: all checks passed");
	return 0;
}
