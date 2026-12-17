/* Static routes of the page (init/static_rt.c).
 *
 * Stored in the SDK's RT_ENTRY1..16 (lib/net_rt.c, RT_staticrt_allset) as
 *   destination;netmask;gateway;metric;interface;enable
 * with metric and interface empty, e.g. 10.9.0.0;255.255.0.0;192.168.1.2;;;1
 * The page and POST /routes_apply.html use one line per route:
 *   on;destination/prefix;gateway     e.g. 1;10.9.0.0/16;192.168.1.2
 * The interface is the one that reaches the gateway (a directly connected
 * network); a route whose gateway is not reachable yet is added as soon as it
 * is (the sched thread checks every 30 s).
 */
#ifndef STATIC_RT_H
#define STATIC_RT_H

#define RT_ROUTES_MAX	16

struct rt_route {
	int on;
	unsigned long dst, mask, gw;	/* network order; dst is the network */
};

/* Parses and checks one page line. Returns 0, or -1 with a message in err. */
int rt_route_parse(const char *line, struct rt_route *r, char *err, int errlen);
/* The page line for r; returns its length. */
int rt_route_format(const struct rt_route *r, char *out, int size);
/* The RT_ENTRY value for r; returns its length. */
int rt_route_entry(const struct rt_route *r, char *out, int size);
/* An RT_ENTRY value back (also one written by other tools: 3, 4 or 6 fields). 0 if valid. */
int rt_entry_parse(const char *entry, struct rt_route *r);

#ifndef STATIC_RT_HOST_TEST
int rt_routes_get(int i, struct rt_route *r);	/* stored route i (0..15), 0 if present and valid */
const char *rt_routes_status(const struct rt_route *r);	/* active, off, gateway not reachable */
void rt_routes_remove(void);			/* before a save: the stored routes go */
void rt_routes_apply(void);			/* add the stored routes that are missing */
#endif

#endif
