/* Static routes of the page (see static_rt.h for the formats). The first part
 * (parsing and checking) has no firmware dependencies and is built on the host
 * by tools/static_rt_test.c with -DSTATIC_RT_HOST_TEST; the second part adds
 * and removes the routes with the SDK helpers of lib/net_rt.c. */
#ifndef STATIC_RT_HOST_TEST
#include <cyg/kernel/kapi.h>
#include <cyg/infra/diag.h>
#include <network.h>
#include <sys/param.h>
#include <net/route.h>
#include <cfg_def.h>
#include <cfg_id.h>
#include <cfg_net.h>
#endif
#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <static_rt.h>
#include <ipv4_strict.h>

/* ---------------- parsing and checking ---------------- */

static int rt_err(char *err, int errlen, const char *msg)
{
	if (err && errlen > 0)
		snprintf(err, errlen, "%s", msg);
	return -1;
}

/* "a.b.c.d" (strict: inet_aton also takes "10.1" and hex), network order */
static int rt_addr(const char *s, size_t len, unsigned long *ip)
{
	char a[16];
	struct in_addr in;
	size_t i;
	int dots = 0, digits = 0;

	if (len == 0 || len >= sizeof a)
		return -1;
	for (i = 0; i < len; i++) {
		if (s[i] == '.') {
			if (!digits)
				return -1;
			dots++;
			digits = 0;
		} else if (s[i] >= '0' && s[i] <= '9') {
			if (++digits > 3)
				return -1;
		} else
			return -1;
	}
	if (dots != 3 || !digits)
		return -1;
	memcpy(a, s, len);
	a[len] = 0;
	/* no leading zero in an octet: inet_aton would read it as octal */
	if (!ipv4_aton_strict(a, &in))
		return -1;
	*ip = in.s_addr;
	return 0;
}

static int rt_bits(unsigned long mask)
{
	unsigned long m = ntohl(mask);
	int bits = 0;

	while (m & 0x80000000UL) {
		bits++;
		m = (m << 1) & 0xffffffffUL;	/* unsigned long may have 64 bits (host test) */
	}
	return m ? -1 : bits;	/* -1: not contiguous */
}

/* dst, mask and gw of r are usable; 0 or -1 with a message */
static int rt_check(struct rt_route *r, char *err, int errlen)
{
	unsigned long d, g = ntohl(r->gw);

	r->dst &= r->mask;
	d = ntohl(r->dst);
	if (!r->mask)
		return rt_err(err, errlen, "destination prefix must be 1-32 (the default route belongs to the mode)");
	if ((d >> 24) == 127 || (d >> 24) >= 224)
		return rt_err(err, errlen, "destination must be a unicast network");
	if ((g >> 24) == 0 || (g >> 24) == 127 || (g >> 24) >= 224 || g == 0xffffffffUL)
		return rt_err(err, errlen, "gateway must be a host address");
	if ((r->gw & r->mask) == r->dst)
		return rt_err(err, errlen, "the gateway cannot be inside the destination");
	return 0;
}

int rt_route_parse(const char *line, struct rt_route *r, char *err, int errlen)
{
	const char *a = strchr(line, ';'), *b = a ? strchr(a + 1, ';') : 0, *slash;
	char *end;
	long bits;

	memset(r, 0, sizeof *r);
	if (!a || !b || strchr(b + 1, ';'))
		return rt_err(err, errlen, "3 fields expected, separated by ';'");
	if (a - line != 1 || (line[0] != '1' && line[0] != '0'))
		return rt_err(err, errlen, "on must be 1 or 0");
	r->on = line[0] == '1';
	slash = memchr(a + 1, '/', b - a - 1);
	if (!slash || rt_addr(a + 1, slash - a - 1, &r->dst))
		return rt_err(err, errlen, "destination must be a.b.c.d/prefix");
	if (slash[1] < '0' || slash[1] > '9')
		return rt_err(err, errlen, "destination must be a.b.c.d/prefix");
	bits = strtol(slash + 1, &end, 10);
	if (end != b || bits < 0 || bits > 32)
		return rt_err(err, errlen, "destination must be a.b.c.d/prefix");
	r->mask = bits ? htonl(0xffffffffUL << (32 - bits)) : 0;
	if (rt_addr(b + 1, strlen(b + 1), &r->gw))
		return rt_err(err, errlen, "gateway must be a.b.c.d");
	return rt_check(r, err, errlen);
}

int rt_route_format(const struct rt_route *r, char *out, int size)
{
	char d[16];
	struct in_addr a;

	a.s_addr = r->dst;
	snprintf(d, sizeof d, "%s", inet_ntoa(a));
	a.s_addr = r->gw;
	return snprintf(out, size, "%d;%s/%d;%s", r->on, d, rt_bits(r->mask), inet_ntoa(a));
}

int rt_route_entry(const struct rt_route *r, char *out, int size)
{
	char d[16], m[16];
	struct in_addr a;

	a.s_addr = r->dst;
	snprintf(d, sizeof d, "%s", inet_ntoa(a));
	a.s_addr = r->mask;
	snprintf(m, sizeof m, "%s", inet_ntoa(a));
	a.s_addr = r->gw;
	return snprintf(out, size, "%s;%s;%s;;;%d", d, m, inet_ntoa(a), r->on);
}

int rt_entry_parse(const char *entry, struct rt_route *r)
{
	char buf[100], *f[8], *p;
	int n = 0;

	memset(r, 0, sizeof *r);
	if (strlen(entry) >= sizeof buf)
		return -1;
	strcpy(buf, entry);
	for (p = buf, f[n++] = p; *p; p++)
		if (*p == ';') {
			if (n == 8)
				return -1;
			*p = 0;
			f[n++] = p + 1;
		}
	if (n != 3 && n != 4 && n != 6)
		return -1;
	r->on = n != 6 || !strcmp(f[5], "1");	/* as RT_staticrt_parse: no enable field = on */
	if (rt_addr(f[0], strlen(f[0]), &r->dst) || rt_addr(f[1], strlen(f[1]), &r->mask) ||
	    rt_addr(f[2], strlen(f[2]), &r->gw) || rt_bits(r->mask) < 0)
		return -1;
	return rt_check(r, 0, 0);
}

/* ---------------- firmware side ---------------- */

#ifndef STATIC_RT_HOST_TEST
extern int RT_add_staticrt(char *rtent);
extern int RT_del_staticrt(char *rtent);

int rt_routes_get(int i, struct rt_route *r)
{
	char v[CFG_STR_MAX_SZ + 1];

	if (i < 0 || i >= RT_ROUTES_MAX)
		return -1;
	v[0] = 0;
	if (CFG_get_strn(CFG_RT_ENTRY + i + 1, v, sizeof v) < 0 || !v[0])
		return -1;
	return rt_entry_parse(v, r);
}

/* the route of r in the table (static, same destination, mask and gateway) */
static const struct rt_route *rt_find_want;
static int rt_find_hit;
static int rt_find_one(struct radix_node *rn, void *arg)
{
	struct rtentry *rt = (struct rtentry *)rn;
	struct sockaddr_in *d = (struct sockaddr_in *)rt_key(rt), *m = (struct sockaddr_in *)rt_mask(rt);
	struct sockaddr_in *g = (struct sockaddr_in *)rt->rt_gateway;

	(void)arg;
	if ((rt->rt_flags & (RTF_UP | RTF_STATIC | RTF_GATEWAY)) != (RTF_UP | RTF_STATIC | RTF_GATEWAY))
		return 0;
	if (!d || d->sin_family != AF_INET || !g || g->sin_family != AF_INET)
		return 0;
	if (d->sin_addr.s_addr != rt_find_want->dst || g->sin_addr.s_addr != rt_find_want->gw)
		return 0;
	if ((m ? m->sin_addr.s_addr : 0xffffffffUL) != rt_find_want->mask)
		return 0;
	rt_find_hit = 1;
	return 0;
}

static int rt_present(const struct rt_route *r)
{
	struct radix_node_head *rnh = rt_tables[AF_INET];
	int s, hit;

	if (!rnh)
		return 0;
	s = splnet();
	rt_find_want = r;
	rt_find_hit = 0;
	rnh->rnh_walktree(rnh, rt_find_one, 0);
	hit = rt_find_hit;	/* shared: read before another thread can walk again */
	splx(s);
	return hit;
}

/* the gateway is on a directly connected network (or a host route) */
static int rt_gw_reachable(unsigned long gw)
{
	struct sockaddr_in sin;
	struct rtentry *rt;
	int ok, s;

	memset(&sin, 0, sizeof sin);
	sin.sin_len = sizeof sin;
	sin.sin_family = AF_INET;
	sin.sin_addr.s_addr = gw;
	s = splnet();
	rt = rtalloc1((struct sockaddr *)&sin, 0, 0UL);
	ok = rt && !(rt->rt_flags & RTF_GATEWAY) && rt->rt_ifp && (rt->rt_ifp->if_flags & IFF_UP);
	if (rt)
		RTFREE(rt);
	splx(s);
	return ok;
}

const char *rt_routes_status(const struct rt_route *r)
{
	if (!r->on)
		return "off";
	if (rt_present(r))
		return "active";
	return rt_gw_reachable(r->gw) ? "not added" : "gateway not reachable";
}

void rt_routes_remove(void)
{
	struct rt_route r;
	char e[64];
	int i;

	for (i = 0; i < RT_ROUTES_MAX; i++)
		if (rt_routes_get(i, &r) == 0 && r.on && rt_present(&r)) {
			rt_route_entry(&r, e, sizeof e);
			RT_del_staticrt(e);
		}
}

void rt_routes_apply(void)
{
	struct rt_route r;
	char e[64];
	int i;

	for (i = 0; i < RT_ROUTES_MAX; i++) {
		if (rt_routes_get(i, &r) || !r.on || rt_present(&r) || !rt_gw_reachable(r.gw))
			continue;
		rt_route_entry(&r, e, sizeof e);
		RT_add_staticrt(e);
		if (rt_present(&r)) {
			rt_route_format(&r, e, sizeof e);
			diag_printf("route: %s added\n", e);
		}
	}
}
#endif
