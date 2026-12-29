/* Small DHCP server for the extra (routed) Wi-Fi networks, one pool per
 * interface (ra0..ra6); the main dhcpd keeps serving the LAN. Reuses the
 * dhcpd packet layer: per-interface packet sockets (UDP to port 67),
 * checksum checks, option helpers and raw Ethernet replies.
 * Pool: the configured range (SYS_NETn_POOL), else .100-.199 of the interface
 * network. 1 h leases, 64 per network. */
#include <cyg/kernel/kapi.h>
#include <unistd.h>
#include <network.h>
#include <arpa/inet.h>
#include <sys/mbuf.h>
#include <netinet/ip_var.h>
#include <stdlib.h>
#include <string.h>
#include <sys_status.h>
#include <lib_packet.h>
#include <dhcpd.h>
#include <common_subr.h>
#include <packet.h>
#include <cfg_dns.h>
#include <net_extra.h>
#include <cfg_def.h>
#include <wifi_acl.h>
#include "lvwr_dhcp_lease.h"

extern int LIB_etherpacket_send(struct ifnet *ifp, struct mbuf *m, unsigned char *dst_hwaddr, char *data, int len);
extern struct ifnet *ifunit(const char *name);

#define NETS        7
#define LEASES      64
#define LEASE_SECS  3600
#define LEASE_TIME(n)  ((n)->short_secs ? (n)->short_secs : LEASE_SECS)
#define POOL_FIRST  100
#define POOL_LAST   199

struct lease { unsigned char mac[6]; unsigned long ip; long expires; };
/* addresses a client declined (in use by someone else): not offered for a
 * while; a cap, so that a hostile client cannot empty the pool */
#define QUARANTINE      8
#define QUARANTINE_SECS 600
struct net {
	char ifname[8];
	struct ifnet *ifp;
	unsigned long ip, mask, dns, dns2; /* network byte order */
	unsigned long first, last; /* configured range, host order; first 0: automatic */
	int sock;
	/* the Ethernet port when it is part of this network (same pool and
	 * leases; replies go out on the port the request came in on) */
	char ifname2[8];
	struct ifnet *ifp2;
	int sock2;
	struct lease leases[LEASES];
	unsigned long short_secs; /* lease time while the DNS to announce is unknown, 0: LEASE_SECS */
	struct { unsigned long ip; long until; } bad[QUARANTINE];
};

/* allocated by DHCPS_net_start: nothing is reserved while no routed network exists */
static struct net *nets[NETS];
static int n_nets;
static cyg_mutex_t lock;
/* posted once per request queued on any network (pkt_check): the thread
 * waits on this alone, then polls every queue without blocking */
static cyg_sem_t pkt_sem;
static int started;
static cyg_handle_t thread_handle;
static cyg_thread thread_obj;
#define THREAD_STACK 8192
static char *thread_stack;

static long now(void) { return (long)(cyg_current_time() / 100); }

/* a host address of the network other than the gateway */
static int host_addr(const struct net *n, unsigned long ip)
{
	unsigned long h = ntohl(ip);

	return (ip & n->mask) == (n->ip & n->mask) && ip != n->ip &&
	       h != ntohl(n->ip & n->mask) && h != ntohl(n->ip | ~n->mask);
}

/* first and last address of the pool, host byte order (first > last: no pool) */
static void pool_range(const struct net *n, unsigned long *first, unsigned long *last)
{
	unsigned long base = ntohl(n->ip & n->mask), top = ntohl(n->ip | ~n->mask) - 1;

	if (n->first) {
		*first = n->first;
		*last = n->last;
		return;
	}
	*first = base + POOL_FIRST;
	*last = top;
	/* too small for the usual start: all of it; larger than a /24: up to its end */
	if (*first > top) *first = base + 1;
	else if (ntohl(n->mask) >= 0xffffff00UL && base + POOL_LAST < top) *last = base + POOL_LAST;
}

static int in_pool(struct net *n, unsigned long ip)
{
	unsigned long h = ntohl(ip), first, last;

	pool_range(n, &first, &last);
	return h >= first && h <= last && host_addr(n, ip);
}

static struct lease *by_mac(struct net *n, const unsigned char *mac)
{
	int i;
	for (i = 0; i < LEASES; i++)
		if (n->leases[i].ip && !memcmp(n->leases[i].mac, mac, 6)) return &n->leases[i];
	return 0;
}

/* ---------------- reservations ----------------
 * The fixed addresses of the devices list (SYS_DEV keys, init/wifi_acl.c), chosen on the page
 * (Network > Devices). Used here and by the main dhcpd (DHCPD_LoadStaticLeases). Addresses are
 * handled as 4 bytes in network order (dev_fix_*), copied from and to the unsigned long of
 * the interface. */
/* all reservations, read and parsed once */
struct res_tab { int n; struct dev_fix f[DEV_MAX]; };

/* the fixed addresses of network net (1-7), served at ip/mask */
static void res_load(struct res_tab *t, int net, unsigned long ip, unsigned long mask)
{
	unsigned char a[4], m[4];
	unsigned int w = (unsigned int)ip;

	memcpy(a, &w, 4);
	w = (unsigned int)mask;
	memcpy(m, &w, 4);
	t->n = dev_fix_load(t->f, DEV_MAX, net, a, m);
}

static void ip_bytes(unsigned long a, unsigned char b[4])
{
	unsigned int w = (unsigned int)a;

	memcpy(b, &w, 4);
}

static unsigned long bytes_ip(const unsigned char b[4])
{
	unsigned int w;

	memcpy(&w, b, 4);
	return w;
}

/* the fixed addresses of the LAN (network 1) for the main server, which asks for i = 0, 1, ... */
int dhcp_res_get(int i, unsigned long lan_ip, unsigned long lan_mask, unsigned char *mac, unsigned long *ip)
{
	static struct res_tab t;	/* too large for the DHCP thread's stack; used by it alone */

	if (i == 0) {
		t.n = 0;
		/* bridge-based setups: network 1 is not the LAN */
		if (!net_extra_bridge_base())
			res_load(&t, 1, lan_ip, lan_mask);
	}
	if (i < 0 || i >= t.n)
		return -1;
	memcpy(mac, t.f[i].mac, 6);
	*ip = bytes_ip(t.f[i].ip);
	return 0;
}

/* reserved address of mac inside the network net/mask (not its network or broadcast address) */
static int res_find(const struct res_tab *t, const unsigned char *mac, unsigned long net, unsigned long mask, unsigned long *ip)
{
	unsigned char n[4], m[4], a[4];

	ip_bytes(net, n);
	ip_bytes(mask, m);
	if (!dev_fix_find(t->f, t->n, mac, n, m, a))
		return 0;
	*ip = bytes_ip(a);
	return 1;
}

/* 1 if ip is reserved for a device other than mac */
static int res_other(const struct res_tab *t, unsigned long ip, const unsigned char *mac)
{
	unsigned char a[4];

	ip_bytes(ip, a);
	return dev_fix_other(t->f, t->n, a, mac);
}

static int ip_taken(struct net *n, unsigned long ip, const unsigned char *mac)
{
	int i;
	for (i = 0; i < LEASES; i++)
		if (n->leases[i].ip == ip && memcmp(n->leases[i].mac, mac, 6) && n->leases[i].expires > now()) return 1;
	for (i = 0; i < QUARANTINE; i++)
		if (n->bad[i].ip == ip && n->bad[i].until > now()) return 1;
	return 0;
}

/* may be given to mac: not leased to another, not quarantined, not reserved for another */
static int is_free(struct net *n, const struct res_tab *res, unsigned long ip, const unsigned char *mac)
{
	return host_addr(n, ip) && !ip_taken(n, ip, mac) && !res_other(res, ip, mac);
}

/* FNV-1a, 32 bit: every unit of a group starts at the same address for a client */
static unsigned int mac_hash(const unsigned char *mac)
{
	unsigned int h = 2166136261U;
	int i;

	for (i = 0; i < 6; i++)
		h = (h ^ mac[i]) * 16777619U;
	return h;
}

/* a full list gives up its oldest entry */
static void quarantine(struct net *n, unsigned long ip)
{
	int i, slot = 0;
	for (i = 0; i < QUARANTINE; i++) {
		if (n->bad[i].ip == ip) { slot = i; break; }
		if (n->bad[i].until < n->bad[slot].until) slot = i;
	}
	n->bad[slot].ip = ip;
	n->bad[slot].until = now() + QUARANTINE_SECS;
}

/* Lease for mac: existing one, else the requested address, else the first free one from a
 * position of the pool given by the MAC. confirm: the client asks to keep using want
 * (REQUEST without a server id), so any free address of the network will do. */
static struct lease *assign(struct net *n, const unsigned char *mac, unsigned long want, int confirm)
{
	struct lease *l = by_mac(n, mac), *slot = 0;
	unsigned long first, last, ip, rip;
	/* read once per request, not once per address tried; static (server thread only): too large for its stack */
	static struct res_tab res;
	int i;
	res_load(&res, n->ifname[2] - '0' + 1, n->ip, n->mask);	/* "raN" serves network N + 1 */
	/* a reserved address wins, also over a device that holds it now */
	if (res_find(&res, mac, n->ip, n->mask, &rip)) {
		for (i = 0; i < LEASES; i++)
			if (n->leases[i].ip == rip && memcmp(n->leases[i].mac, mac, 6)) n->leases[i].ip = 0;
		for (i = 0; !l && i < LEASES; i++)
			if (!n->leases[i].ip || n->leases[i].expires <= now()) { l = &n->leases[i]; memcpy(l->mac, mac, 6); l->expires = now() + 60; }
		if (!l) return 0;
		l->ip = rip;
		return l;
	}
	/* an address reserved meanwhile for another device: pick a new one */
	if (l && res_other(&res, l->ip, mac)) { l->ip = 0; l = 0; }
	/* an expired lease whose address another device holds now: pick a new one */
	if (l && l->expires <= now() && ip_taken(n, l->ip, mac)) { l->ip = 0; l = 0; }
	if (l) {
		if (confirm && want && l->ip != want && is_free(n, &res, want, mac)) {
			l->ip = want;
			l->expires = now() + 60;
		}
		return l;
	}
	for (i = 0; i < LEASES; i++)
		if (!n->leases[i].ip || n->leases[i].expires <= now()) { slot = &n->leases[i]; break; }
	if (!slot) return 0;
	ip = 0;
	if (want && (confirm || in_pool(n, want)) && is_free(n, &res, want, mac)) ip = want;
	pool_range(n, &first, &last);
	if (!ip && first <= last) {
		/* bounded: a large pool cannot have more addresses in use than this */
		unsigned long size = last - first + 1, off = mac_hash(mac) % size;
		unsigned long tries = LEASES + DEV_MAX + QUARANTINE + 1;

		if (tries > size) tries = size;
		for (; !ip && tries; tries--, off = (off + 1) % size)
			if (is_free(n, &res, htonl(first + off), mac)) ip = htonl(first + off);
	}
	if (!ip) return 0;
	memcpy(slot->mac, mac, 6);
	slot->ip = ip;
	slot->expires = now() + 60; /* offered; extended on ACK */
	return slot;
}

static void reply(struct net *n, const struct dhcpd *req, int type, unsigned long yiaddr, struct ifnet *out)
{
	struct udp_dhcp_packet p;
	struct dhcpd *d = &p.data;
	unsigned long lease = htonl(LEASE_TIME(n)), dst;
	unsigned char t = (unsigned char)type, *dst_mac;
	memset(&p, 0, sizeof p);
	d->op = BOOTREPLY;
	d->htype = 1;
	d->hlen = 6;
	d->xid = req->xid;
	d->flags = req->flags;
	d->ciaddr = req->ciaddr;
	d->yiaddr = yiaddr;
	d->siaddr = n->ip;
	memcpy(d->chaddr, req->chaddr, 16);
	d->cookie = htonl(DHCP_MAGIC);
	d->options[0] = DHCP_END;
	dhcpd_add_option(d->options, DHCP_MESSAGE_TYPE, 1, &t);
	dhcpd_add_option(d->options, DHCP_SERVER_ID, 4, &n->ip);
	if (type != DHCPNAK) {
		if (type != DHCPACK || yiaddr) dhcpd_add_option(d->options, DHCP_LEASE_TIME, 4, &lease);
		dhcpd_add_option(d->options, DHCP_SUBNET, 4, &n->mask);
		dhcpd_add_option(d->options, DHCP_ROUTER, 4, &n->ip);
		/* upstream DNS as of now: at boot the WAN may not have a lease yet */
		{
			unsigned long dns[2];

			dns[0] = n->dns ? n->dns : net_extra_dns();
			dns[1] = n->dns ? n->dns2 : net_extra_dns2();
			if (dns[0]) dhcpd_add_option(d->options, DHCP_DNS_SERVER, dns[1] ? 8 : 4, dns);
		}
	}
	if (type != DHCPNAK && req->ciaddr) { dst = req->ciaddr; dst_mac = (unsigned char *)req->chaddr; }
	else { dst = INADDR_BROADCAST; dst_mac = MAC_BCAST_ADDR; }

	p.ip.ip_p = IPPROTO_UDP;
	p.ip.ip_src.s_addr = n->ip;
	p.ip.ip_dst.s_addr = dst;
	p.udp.uh_sport = htons(SERVER_PORT);
	p.udp.uh_dport = htons(CLIENT_PORT);
	p.udp.uh_ulen = htons(sizeof(p.udp) + sizeof(struct dhcpd));
	p.ip.ip_len = p.udp.uh_ulen; /* pseudo-header for the UDP checksum */
	p.udp.uh_sum = DHCPD_checksum(&p, sizeof p);
	p.ip.ip_len = htons(sizeof p);
	p.ip.ip_hl = sizeof(p.ip) >> 2;
	p.ip.ip_v = IPVERSION;
	p.ip.ip_ttl = IPDEFTTL;
	p.ip.ip_sum = DHCPD_checksum(&p.ip, sizeof(p.ip));
	{
		int rc = LIB_etherpacket_send(out, NULL, dst_mac, (char *)&p, sizeof p);
		if (!rc)
			diag_printf("dhcps %s: send of type %d to %s failed rc=%d\n", n->ifname, type, inet_ntoa(*(struct in_addr *)&yiaddr), rc);
	}
}

static void handle(struct net *n, struct dhcpd *req, struct ifnet *out)
{
	unsigned char type = 0;
	unsigned long want = 0, server = 0;
	struct lease *l;
	if (req->op != BOOTREQUEST || req->hlen != 6) return;
	if (!dhcpd_pickup_opt(req, DHCP_MESSAGE_TYPE, sizeof type, &type)) return;
	dhcpd_pickup_opt(req, DHCP_REQUESTED_IP, sizeof want, &want);
	dhcpd_pickup_opt(req, DHCP_SERVER_ID, sizeof server, &server);
	switch (type) {
	case DHCPDISCOVER:
		if ((l = assign(n, req->chaddr, want, 0))) reply(n, req, DHCPOFFER, l->ip, out);
		else diag_printf("dhcps %s: %02x:%02x:%02x:%02x:%02x:%02x no free address\n", n->ifname, req->chaddr[0], req->chaddr[1],
		                 req->chaddr[2], req->chaddr[3], req->chaddr[4], req->chaddr[5]);
		break;
	case DHCPREQUEST:
		if (server && server != n->ip) { l = by_mac(n, req->chaddr); if (l) l->ip = 0; break; } /* chose another server */
		if (!want) want = req->ciaddr; /* renewing */
		l = assign(n, req->chaddr, want, !server);
		if (!l || l->ip != want) {
			diag_printf("dhcps %s: %02x:%02x:%02x:%02x:%02x:%02x -> %s (NAK)\n", n->ifname, req->chaddr[0], req->chaddr[1],
			            req->chaddr[2], req->chaddr[3], req->chaddr[4], req->chaddr[5], inet_ntoa(*(struct in_addr *)&want));
			reply(n, req, DHCPNAK, 0, out);
			break;
		}
		l->expires = now() + LEASE_TIME(n);
		reply(n, req, DHCPACK, l->ip, out);
		diag_printf("dhcps %s: %02x:%02x:%02x:%02x:%02x:%02x -> %s (ACK)\n", n->ifname, req->chaddr[0], req->chaddr[1],
		            req->chaddr[2], req->chaddr[3], req->chaddr[4], req->chaddr[5], inet_ntoa(*(struct in_addr *)&l->ip));
		break;
	case DHCPRELEASE:
		if ((l = by_mac(n, req->chaddr))) l->ip = 0;
		break;
	case DHCPDECLINE:
		if (!(l = by_mac(n, req->chaddr))) break;
		/* only the address this server gave to that client */
		if (!want || want == l->ip) {
			quarantine(n, l->ip);
			diag_printf("dhcps %s: %02x:%02x:%02x:%02x:%02x:%02x declined %s: already in use\n", n->ifname,
			            req->chaddr[0], req->chaddr[1], req->chaddr[2], req->chaddr[3], req->chaddr[4], req->chaddr[5],
			            inet_ntoa(*(struct in_addr *)&l->ip));
		}
		l->ip = 0;
		break;
	case DHCPINFORM:
		reply(n, req, DHCPACK, 0, out);
		break;
	}
}

/* DHCPD_PktCheck with a log line per DHCP packet seen (diagnostics) */
static int pkt_check(struct ifnet *ifp, char *head, struct mbuf *m, struct eth_input_func *hn)
{
	int r, i;
	/* a request on the Ethernet port goes into its network's own queue; the
	 * arrival interface travels with it and the reply goes out there */
	for (i = 0; i < n_nets; i++)
		if (nets[i]->sock2 && nets[i]->sock && ((struct pktsocket *)nets[i]->sock2)->handler == hn) {
			hn = ((struct pktsocket *)nets[i]->sock)->handler;
			break;
		}
	r = DHCPD_PktCheck(ifp, head, m, hn);
	if (r == 2) /* queued: wake the server thread */
		cyg_semaphore_post(&pkt_sem);
	return r;
}

static void server_thread(cyg_addrword_t arg)
{
	struct timeval tv;
	struct dhcpInfo info;
	int i, k, fd, more = 0;
	static struct lvwr_dns_gap dns_gap;
	unsigned long short_secs;
	(void)arg;
	for (;;) {
		/* One wait for all networks, without the lock: a request on any of
		 * them wakes the thread at once. The 1 s timeout still creates the
		 * sockets that are missing (interface not up yet, port added later). */
		if (!more)
			cyg_semaphore_timed_wait(&pkt_sem, cyg_current_time() + 100);
		more = 0;
		cyg_mutex_lock(&lock);
		/* looked at on every pass, so that the loss of the DNS is dated when it happens */
		short_secs = lvwr_dhcp_short_lease(&dns_gap, net_extra_dns() != 0, now());
		for (i = 0; i < n_nets; i++) {
			struct net *n = nets[i];
			/* a network with a DNS of its own does not wait for the uplink one */
			n->short_secs = n->dns ? 0 : short_secs;
			if (!n->sock) {
				n->sock = LIB_pktsocket_create(n->ifname, pkt_check);
				diag_printf("dhcps %s: packet socket %s\n", n->ifname, n->sock ? "ready" : "FAILED");
			}
			if (n->ifp2 && !n->sock2) {
				/* only registers the port's hook; its packets land in n->sock */
				n->sock2 = LIB_pktsocket_create(n->ifname2, pkt_check);
				diag_printf("dhcps %s: hook on %s %s\n", n->ifname, n->ifname2, n->sock2 ? "ready" : "FAILED");
			}
			if (!n->sock) continue;
			/* Drain the queue without blocking: this thread is its only reader,
			 * so once peek sees a packet DHCPD_rcv returns it at once (the
			 * timeout is never reached; LIB_pktsocket_deQ only honours tv_sec
			 * and 0 would never return a packet). At most 8 per network per
			 * pass, then the next pass starts without waiting. */
			for (k = 0; cyg_mbox_peek(((struct pktsocket *)n->sock)->Qhandler) > 0; k++) {
				if (k == 8) { more = 1; break; }
				tv.tv_sec = 1;
				tv.tv_usec = 0;
				fd = DHCPD_rcv(n->sock, &tv, 0);
				if (fd == -1) diag_printf("dhcps %s: dropped (checksum/length)\n", n->ifname);
				/* fd is a pointer (0x80... on this SoC, negative as an int): only 0
				 * (nothing) and -1 (dropped) mean no packet */
				if (fd != 0 && fd != -1) {
					/* reply on the interface the request came in on (raN or the port) */
					if (DHCPD_ReadPacket(&info, fd) > 0)
						handle(n, &info.payload, info.rcv_ifp ? (struct ifnet *)info.rcv_ifp : n->ifp);
					LIB_rcvinfo_close(fd);
				}
			}
		}
		cyg_mutex_unlock(&lock);
	}
}

/* the configured range ("first-last"; empty or unusable: the automatic pool) */
static void set_range(struct net *n, const char *range)
{
	n->first = n->last = 0;
	if (range[0] && net_extra_pool_parse(range, n->ip, n->mask, &n->first, &n->last))
		diag_printf("dhcps %s: address range outside the network, using the default\n", n->ifname);
}

/* Serve ifname (already configured with ip/mask). dns: offered DNS server,
 * 0 for the upstream ones, dns2: a second one after dns (0: none); range: see set_range.
 * Calling again for the same interface updates it. */
int DHCPS_net_start(const char *ifname, unsigned long ip, unsigned long mask, unsigned long dns, unsigned long dns2, const char *range)
{
	struct net *n = 0;
	int i;
	if (!started) {
		thread_stack = malloc(THREAD_STACK);
		if (!thread_stack) { diag_printf("dhcps %s: not started (memory)\n", ifname); return -1; }
		cyg_mutex_init(&lock);
		cyg_semaphore_init(&pkt_sem, 0);
		cyg_thread_create(13, server_thread, 0, "dhcps net", thread_stack, THREAD_STACK, &thread_handle, &thread_obj);
		cyg_thread_resume(thread_handle);
		started = 1;
	}
	cyg_mutex_lock(&lock);
	for (i = 0; i < n_nets; i++) if (!strcmp(nets[i]->ifname, ifname)) n = nets[i];
	if (!n && n_nets < NETS && (n = calloc(1, sizeof *n)) != NULL) {
		strncpy(n->ifname, ifname, sizeof n->ifname - 1);
		/* pkt_check reads nets[] without the lock: the entry is stored before the
		 * count that makes it visible (compiler barrier keeps the order) */
		nets[n_nets] = n;
		__asm__ __volatile__("" ::: "memory");
		n_nets++;
	}
	if (n) {
		n->ifp = ifunit(ifname);
		if (n->ip != ip || n->mask != mask) memset(n->leases, 0, sizeof n->leases);
		n->ip = ip;
		n->mask = mask;
		n->dns = dns;
		n->dns2 = dns2;
		set_range(n, range);
	}
	cyg_mutex_unlock(&lock);
	if (!n || !n->ifp) { diag_printf("dhcps %s: not started\n", ifname); return -1; }
	diag_printf("dhcps %s: serving %s\n", ifname, inet_ntoa(*(struct in_addr *)&ip));
	return 0;
}

/* Other DNS servers (as in DHCPS_net_start) for a pool already running; the leases stay. */
void DHCPS_net_set_dns(const char *ifname, unsigned long dns, unsigned long dns2)
{
	int i;

	if (!started) return;	/* no pool, and the lock is not there yet */
	cyg_mutex_lock(&lock);
	for (i = 0; i < n_nets; i++)
		if (!strcmp(nets[i]->ifname, ifname)) {
			nets[i]->dns = dns;
			nets[i]->dns2 = dns2;
		}
	cyg_mutex_unlock(&lock);
}

/* The pool of ifname (started with DHCPS_net_start) also serves port, an
 * interface bridged with it (the Ethernet port in that network). */
int DHCPS_net_add_port(const char *ifname, const char *port)
{
	int i, rc = -1;
	cyg_mutex_lock(&lock);
	for (i = 0; i < n_nets; i++)
		if (!strcmp(nets[i]->ifname, ifname)) {
			strncpy(nets[i]->ifname2, port, sizeof nets[i]->ifname2 - 1);
			nets[i]->ifp2 = ifunit(port);
			rc = nets[i]->ifp2 ? 0 : -1;
		}
	cyg_mutex_unlock(&lock);
	diag_printf("dhcps %s: %s %s\n", ifname, port, rc ? "not added" : "added");
	return rc;
}
