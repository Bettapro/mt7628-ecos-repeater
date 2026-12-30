/* Extra Wi-Fi networks (SSID2..SSID7 on ra1..ra6). A network whose
 * SYS_NETn_IP holds an address/prefix (e.g. 10.0.2.1/24) is routed: it stays
 * out of the LAN bridge, gets that address, its own DHCP pool and NAT to the
 * WAN. An empty SYS_NETn_IP keeps it bridged with the LAN, as before. */
#ifndef NET_EXTRA_HOST_TEST
#include <cyg/kernel/kapi.h>
#include <network.h>
#include <arpa/inet.h>
#include <sys/param.h>
#include <sys/mbuf.h>
#include <net/if.h>
#include <netinet/in_systm.h>
#include <netinet/ip.h>
#include <string.h>
#include <stdlib.h>
#include <cfg_def.h>
#include <cfg_id.h>
#include <cfg_net.h>
#include <cfg_dns.h>
#include <sys_status.h>
#endif
#include "net_extra.h"
#include <ipv4_strict.h>
#include "static_rt.h"

extern int CFG_get_str(int id, char *val);
extern void fw_rules_load(void (*set)(char *));
/* port forwarding (init/port_fwd.c): the targets accept the forwarded connections */
extern void pf_fw_load(void (*set)(char *));
extern cyg_bool_t netif_alias_cfg(const char *intf, struct ip_set *setp);
extern int DHCPS_net_start(const char *ifname, unsigned long ip, unsigned long mask, unsigned long dns, unsigned long dns2, const char *range);
extern int DHCPS_net_add_port(const char *ifname, const char *port);
extern void DHCPS_net_set_dns(const char *ifname, unsigned long dns, unsigned long dns2);
extern void FW_setrule(char *cmdbuf);
/* rescue address in use or still to come (init/lan_start.c, SYS_RESCUE_IP, 192.168.11.1 by default),
 * 0 if there is none: the rules are loaded before it is configured */
extern unsigned long lan_rescue_planned_ip(void);
extern int lan_rescue_active(void);
extern void health_event(const char *fmt, ...);

static const int ip_ids[NET_EXTRA_MAX] = { CFG_SYS_NET1_IP, CFG_SYS_NET2_IP, CFG_SYS_NET3_IP, CFG_SYS_NET4_IP, CFG_SYS_NET5_IP, CFG_SYS_NET6_IP, CFG_SYS_NET7_IP };
static const int reach_ids[NET_EXTRA_MAX] = { CFG_SYS_NET1_REACH, CFG_SYS_NET2_REACH, CFG_SYS_NET3_REACH, CFG_SYS_NET4_REACH, CFG_SYS_NET5_REACH, CFG_SYS_NET6_REACH, CFG_SYS_NET7_REACH };
static const int internet_ids[NET_EXTRA_MAX] = { CFG_SYS_NET1_INTERNET, CFG_SYS_NET2_INTERNET, CFG_SYS_NET3_INTERNET, CFG_SYS_NET4_INTERNET, CFG_SYS_NET5_INTERNET, CFG_SYS_NET6_INTERNET, CFG_SYS_NET7_INTERNET };
static const int via_ids[NET_EXTRA_MAX] = { CFG_SYS_NET1_VIA, CFG_SYS_NET2_VIA, CFG_SYS_NET3_VIA, CFG_SYS_NET4_VIA, CFG_SYS_NET5_VIA, CFG_SYS_NET6_VIA, CFG_SYS_NET7_VIA };

static const int pool_ids[NET_EXTRA_MAX] = { CFG_SYS_NET1_POOL, CFG_SYS_NET2_POOL, CFG_SYS_NET3_POOL, CFG_SYS_NET4_POOL, CFG_SYS_NET5_POOL, CFG_SYS_NET6_POOL, CFG_SYS_NET7_POOL };
static const int dns_ids[NET_EXTRA_MAX] = { CFG_SYS_NET1_DNS, CFG_SYS_NET2_DNS, CFG_SYS_NET3_DNS, CFG_SYS_NET4_DNS, CFG_SYS_NET5_DNS, CFG_SYS_NET6_DNS, CFG_SYS_NET7_DNS };

/* Network n (1..7) sends its Internet traffic through wg0. */
int net_extra_via_wg(int n)
{
	char val[16];
	if (n < 1 || n > NET_EXTRA_MAX) return 0;
	val[0] = 0;
	CFG_get_strn(via_ids[n - 1], val, sizeof val);
	return !strcmp(val, "wg");
}

/* "a.b.c.d/n" -> address and mask (network order); 0 if valid */
int net_extra_parse(const char *s, unsigned long *ip, unsigned long *mask)
{
	char a[20];
	const char *slash = strchr(s, '/');
	struct in_addr in;
	int bits;
	if (!slash || slash - s >= (int)sizeof a) return -1;
	memcpy(a, s, slash - s);
	a[slash - s] = 0;
	bits = atoi(slash + 1);
	if (bits < 8 || bits > 30 || !ipv4_aton_strict(a, &in)) return -1;
	*ip = in.s_addr;
	*mask = htonl(~(0xffffffffUL >> bits));
	if (((*ip) & ~(*mask)) == 0 || ((*ip) | (*mask)) == 0xffffffffUL) return -1; /* network or broadcast */
	return 0;
}

/* This device's address in the tunnel, "a.b.c.d/n", and the tunnel's network. With /8 to /30
 * that is the prefix, which wg0 gets as its connected route. A /31 or /32, as most WireGuard
 * configuration files have, names no network: the /24 around the address stands for it (rules,
 * overlap checks, forwarded packets: see policy_nexthop). wg0 keeps the address and mask as
 * written, so no route is added that a local network could collide with.
 * Returns 0 (prefix), 1 (/31, /32), -1 not usable. */
int net_extra_wg_parse(const char *s, unsigned long *ip, unsigned long *mask)
{
	char a[20];
	const char *slash = strchr(s, '/');
	struct in_addr in;
	if (!net_extra_parse(s, ip, mask)) return 0;
	if (!slash || slash - s >= (int)sizeof a || (strcmp(slash, "/31") && strcmp(slash, "/32"))) return -1;
	memcpy(a, s, slash - s);
	a[slash - s] = 0;
	if (!ipv4_aton_strict(a, &in)) return -1;
	*ip = in.s_addr;
	*mask = htonl(0xffffff00UL);
	return 1;
}

/* DHCP address range "first-last" of the network ip/mask (network order): both inside it, neither its
 * network nor its broadcast address, and not the gateway (ip) alone. first and last in host order,
 * set only if valid (0) */
int net_extra_pool_parse(const char *s, unsigned long ip, unsigned long mask, unsigned long *first, unsigned long *last)
{
	char a[16];
	const char *dash = strchr(s, '-');
	struct in_addr in;
	unsigned long f, l;
	if (!dash || dash - s >= (int)sizeof a) return -1;
	memcpy(a, s, dash - s);
	a[dash - s] = 0;
	if (!ipv4_aton_strict(a, &in)) return -1;
	f = ntohl(in.s_addr);
	if (!ipv4_aton_strict(dash + 1, &in)) return -1;
	l = ntohl(in.s_addr);
	if (f <= ntohl(ip & mask) || l >= ntohl(ip | ~mask) || f > l || (f == l && f == ntohl(ip))) return -1;
	*first = f;
	*last = l;
	return 0;
}

/* Bridge-based setup (opmode 3): the device is a node of the upstream
 * network; routed networks are translated to its address there. */
int net_extra_bridge_base(void)
{
	char val[8];
	val[0] = 0;
	CFG_get_strn(CFG_SYS_OPMODE, val, sizeof val);
	return atoi(val) == 3;
}

/* Network (2..7) the Ethernet port belongs to, 0 if none: only with a
 * Wi-Fi uplink (opmode 2 or 3: the port is free) and a routed network that
 * is active. The port and raN then form a bridge cluster of their own. */
int net_extra_eth_net(void)
{
	char val[8];
	int n, op, apcli, bss;
	val[0] = 0;
	CFG_get_strn(CFG_SYS_ETH_NET, val, sizeof val);
	n = atoi(val);
	if (n < 2 || n > NET_EXTRA_MAX) return 0;
	val[0] = 0; CFG_get_strn(CFG_SYS_OPMODE, val, sizeof val); op = atoi(val);
	val[0] = 0; CFG_get_strn(CFG_WLN_ApCliEnable, val, sizeof val); apcli = atoi(val);
	val[0] = 0; CFG_get_strn(CFG_WLN_BssidNum, val, sizeof val); bss = atoi(val);
	if ((op != 2 && op != 3) || !apcli || n > bss) return 0;
	return net_extra_routed(n, 0, 0) ? n : 0;
}

/* Network n (1..7) routed? Fills ip/mask when given. Network 1 is routed
 * here only in bridge-based setups; otherwise it is the LAN. */
int net_extra_routed(int n, unsigned long *ip, unsigned long *mask)
{
	char val[64];
	unsigned long i, m;
	if (n < 1 || n > NET_EXTRA_MAX) return 0;
	if (n == 1 && !net_extra_bridge_base()) return 0;
	val[0] = 0;
	CFG_get_strn(ip_ids[n - 1], val, sizeof val);
	if (!val[0] || net_extra_parse(val, &i, &m)) return 0;
	if (ip) *ip = i;
	if (mask) *mask = m;
	return 1;
}

#ifndef NET_EXTRA_HOST_TEST
/* 802.1Q VLAN of network n (2..7) on the Ethernet port, 0 for none (SYS_NETn_VLAN):
 * a bridged (not routed) active network with the cable as uplink (bridged layouts are
 * opmode 3; with the cable the port is the uplink). Its SSID is then bridged with the
 * interface vlanN (eth_ra305x), tagged with the VID on the port, and the main router
 * handles that network. Used by the Ethernet driver at boot, so read from the settings
 * each time. */
int net_vlan_id(int n)
{
	static const int ids[NET_EXTRA_MAX - 1] = { CFG_SYS_NET2_VLAN, CFG_SYS_NET3_VLAN, CFG_SYS_NET4_VLAN,
		CFG_SYS_NET5_VLAN, CFG_SYS_NET6_VLAN, CFG_SYS_NET7_VLAN };
	char val[8], *e;
	long vid;
	if (n < 2 || n > NET_EXTRA_MAX) return 0;
	val[0] = 0; CFG_get_strn(ids[n - 2], val, sizeof val);
	if (!val[0]) return 0;
	vid = strtol(val, &e, 10);
	if (*e || vid < 3 || vid > 4094) return 0;
	val[0] = 0; CFG_get_strn(CFG_SYS_OPMODE, val, sizeof val);
	if (atoi(val) != 3) return 0;
	val[0] = 0; CFG_get_strn(CFG_WLN_ApCliEnable, val, sizeof val);
	if (atoi(val)) return 0;
	val[0] = 0; CFG_get_strn(CFG_WLN_BssidNum, val, sizeof val);
	if (n > atoi(val) || net_extra_routed(n, 0, 0)) return 0;
	return (int)vid;
}
#endif

/* Interface names of the routed networks among the active SSIDs. */
int net_extra_ifnames(char names[][8], int max)
{
	char val[16];
	int bss, n, count = 0;
	val[0] = 0;
	CFG_get_strn(CFG_WLN_BssidNum, val, sizeof val);
	bss = atoi(val);
	for (n = 1; n <= bss && n <= NET_EXTRA_MAX && count < max; n++)
		if (net_extra_routed(n, 0, 0)) {
			strcpy(names[count], "ra0");
			names[count][2] = (char)('0' + n - 1);
			count++;
		}
	return count;
}

/* Policy routing: Internet-bound packets from a network sent through the
 * tunnel leave by the route to the WireGuard server instead of the default
 * route (route-to is compiled out of this IPFilter). */
extern u_long (*ip_policy_nexthop)(struct mbuf *);
extern struct ifnet *ifunit(const char *name);
extern void *ip_fastpath_noif[];
static struct ifnet *wg_src_ifp[NET_EXTRA_MAX], *wg_src_eth;
static u_long wg_nexthop;
/* /31 and /32: the /24 that no route leads to; 0/0 otherwise */
static u_long wg_peers_net, wg_peers_mask;
/* Next hop that never leaves the device: any route matching 0.0.0.1 is a default route (or
 * none), and ip_input.c drops a policy packet for which there is only that. */
#define WG_NOWHERE htonl(1)

static u_long policy_nexthop(struct mbuf *m)
{
	int i;
	for (i = 0; i < NET_EXTRA_MAX; i++)
		if (wg_src_ifp[i] && m->m_pkthdr.rcvif == wg_src_ifp[i])
			return wg_nexthop;
	if (wg_src_eth && m->m_pkthdr.rcvif == wg_src_eth)
		return wg_nexthop;
	/* /31, /32: nothing routes the addresses around the tunnel one to wg0. A packet for them
	 * with no route of its own (the replies of the connections forwarded from the tunnel) goes
	 * there; a local network with those addresses keeps them (ip_input.c asks only for the
	 * packets that would take the default route) */
	if (wg_peers_mask && !((mtod(m, struct ip *)->ip_dst.s_addr ^ wg_peers_net) & wg_peers_mask))
		return wg_nexthop;
	return 0;
}

static void policy_setup(char names[][8], int count)
{
	char val[64];
	unsigned long ip, mask, nh;
	struct ifnet *src[NET_EXTRA_MAX], *eth_ifp = 0;
	const char *why = 0;
	int i, any = 0, single = 0, s;
	/* Rebuilt from scratch on every call: a network taken off "via WireGuard"
	 * must not keep its old interface. */
	memset(src, 0, sizeof src);
	/* Without a usable tunnel those networks have no Internet: their packets must never
	 * take the default route of the main router. */
	val[0] = 0;
	CFG_get_strn(CFG_SYS_WG_EN, val, sizeof val);
	if (atoi(val) != 1)
		why = "WireGuard is off";
	else {
		val[0] = 0;
		CFG_get_strn(CFG_SYS_WG_ADDR, val, sizeof val);
		single = net_extra_wg_parse(val, &ip, &mask);
		if (single < 0)
			why = "the tunnel address is not a host IPv4 address with a /8 to /32 prefix";
		else if (!ifunit("wg0"))
			why = "wg0 is not up";	/* net_extra_nat_restore calls again when it is */
	}
	if (why) {
		nh = WG_NOWHERE;
		single = 0;
	} else if (single)
		nh = ip;	/* wg0's only route: to its own address, which selects the interface */
	else {
		/* the server: first host of the tunnel subnet, or the second if that is us */
		nh = (ip & mask) | htonl(1);
		if (nh == ip) nh = (ip & mask) | htonl(2);
	}
	for (i = 0; i < count && i < NET_EXTRA_MAX; i++)
		if (net_extra_via_wg(names[i][2] - '0' + 1) && (src[i] = ifunit(names[i])))
			any = 1;
	/* the Ethernet port of a network sent through the tunnel */
	{
		int e = net_extra_eth_net();
		eth_ifp = e && net_extra_via_wg(e) ? ifunit(NET_EXTRA_ETH) : 0;
		if (eth_ifp) any = 1;
	}
	s = splimp();	/* no packet sees the lists half built */
	memcpy(wg_src_ifp, src, sizeof wg_src_ifp);
	wg_src_eth = eth_ifp;
	/* their NAT sessions stay out of the fast path (ipfilter/ip_fastnat.c):
	 * it would send them by the route cached in the session */
	{
		int k = 0;
		memset(ip_fastpath_noif, 0, (NET_EXTRA_MAX + 1) * sizeof(void *));
		for (i = 0; i < NET_EXTRA_MAX; i++)
			if (wg_src_ifp[i]) ip_fastpath_noif[k++] = wg_src_ifp[i];
		if (wg_src_eth) ip_fastpath_noif[k++] = wg_src_eth;
	}
	wg_nexthop = nh;
	wg_peers_mask = single ? mask : 0;
	wg_peers_net = single ? ip & mask : 0;
	if (single) any = 1;	/* the hook also routes the replies (/31, /32) */
	ip_policy_nexthop = any ? policy_nexthop : NULL;
	splx(s);
	if (any && why)
		diag_printf("net: no Internet for the networks sent through WireGuard: %s\n", why);
}

extern void NAT_setrule(char *cmd);
extern void NAT_delrule(char *cmd);

/* nat_to_bridge's rules now in the NAT table: [1 through wg0, 0 the bridge][source] names the
 * source interface they were loaded for, empty if none. So they are never added twice, and
 * NAT_flush, which deletes every rule, empties this. */
static char nat_loaded[2][NET_EXTRA_MAX + 1][8];

/* The monitor thread (NAT_flush), wg0's start and a Wi-Fi restart change them: one at a time */
#ifndef NET_EXTRA_HOST_TEST
static cyg_mutex_t nat_lock;
static volatile int nat_lock_ready;

static void nat_lock_take(void)
{
	if (!nat_lock_ready) {
		cyg_scheduler_lock();
		if (!nat_lock_ready) {
			cyg_mutex_init(&nat_lock);
			nat_lock_ready = 1;
		}
		cyg_scheduler_unlock();
	}
	cyg_mutex_lock(&nat_lock);
}

static void nat_lock_release(void) { cyg_mutex_unlock(&nat_lock); }
#else
static void nat_lock_take(void) {}
static void nat_lock_release(void) {}
#endif

/* The two rules (TCP/UDP ports, ping ids) of source i through one interface. Rules differing
 * only in fromif count as duplicates: own ranges per source. */
static void nat_pair_rules(void (*change)(char *), const char *out, const char *from, int i)
{
	char cmd[160];
	int plo = 10000 + i * 3500, ilo = 45000 + i * 1400;
	/* TCP through the tunnel: segments that fit its MTU (WG_MTU 1420 in wg/wg_if.c, less the
	 * IP and TCP headers) */
	const char *mss = strcmp(out, "wg0") ? "" : " mssclamp 1380";

	snprintf(cmd, sizeof cmd, "map %s fromif %s 0/0 -> 0/32 portmap tcp/udp %d:%d%s\n", out, from, plo, plo + 3499, mss);
	change(cmd);
	snprintf(cmd, sizeof cmd, "map %s fromif %s 0/0 -> 0/32 icmpidmap icmp %d:%d\n", out, from, ilo, ilo + 1399);
	change(cmd);
}

/* from: the source that needs the rules now, 0 for none */
static void nat_pair(int wg, int i, const char *from)
{
	char *loaded = nat_loaded[wg][i];
	const char *out = wg ? "wg0" : SYS_lan_if;

	if (from && !strcmp(loaded, from)) return;
	/* another source than before (a Wi-Fi restart with other networks): its rules go
	 * first, or the new ones would be refused as duplicates */
	if (loaded[0]) nat_pair_rules(NAT_delrule, out, loaded, i);
	loaded[0] = 0;
	if (!from) return;
	nat_pair_rules(NAT_setrule, out, from, i);
	strcpy(loaded, from);
}

/* Bridge-based setup: routed networks are translated to the device's address on the bridge
 * (upstream network), and to wg0 when sent through the tunnel (their local traffic still
 * leaves by the bridge). Called again when wg0 appears, when the Wi-Fi restarts and after
 * NAT_flush: only what is missing is added. */
static void nat_to_bridge(char names[][8], int count)
{
	int i;
	int e = net_extra_eth_net();

	nat_lock_take();
	for (i = 0; i <= NET_EXTRA_MAX; i++) {
		/* the source after the networks is the Ethernet port of network e */
		const char *from = i < count ? names[i] : i == count && e ? NET_EXTRA_ETH : 0;
		int num = i < count ? names[i][2] - '0' + 1 : e;

		/* without wg0 their Internet traffic is dropped (ip_input.c: no route) */
		nat_pair(1, i, from && net_extra_via_wg(num) && ifunit("wg0") ? from : 0);
		nat_pair(0, i, from);
	}
	nat_lock_release();
}

/* NAT_flush (ipfilter/natcmd.c) deleted every rule */
void net_extra_nat_forget(void)
{
	nat_lock_take();
	memset(nat_loaded, 0, sizeof nat_loaded);
	nat_lock_release();
}

/* DNS for networks sent through the tunnel */
static unsigned long wg_dns(int n);	/* below, after the check of the servers */

/* The DNS servers DHCP offers in NAT network n: the network's own ones (SYS_NETn_DNS); without
 * them, dns 0: offer the upstream DNS current at each reply (reachable through NAT); through the
 * tunnel the home router's DNS is not reachable, so those networks get SYS_WG_DNS (default
 * 1.1.1.1, see wg_dns) */
static void dhcp_dns(int n, unsigned long *dns)
{
	if (!net_extra_own_dns(n, dns) && net_extra_via_wg(n)) dns[0] = wg_dns(n);
}

/* Which own servers can be used depends on the addresses of the LAN and of the uplink: chosen
 * again for the running DHCP servers when one of them changes. Takes the pool lock (a mutex):
 * not under splimp. */
void net_extra_dns_refresh(void)
{
	char names[NET_EXTRA_MAX][8];
	int i, count = net_extra_ifnames(names, NET_EXTRA_MAX);

	for (i = 0; i < count; i++) {
		unsigned long dns[NET_DNS_MAX];

		dhcp_dns(names[i][2] - '0' + 1, dns);
		DHCPS_net_set_dns(names[i], dns[0], dns[1]);
	}
}

void net_extra_apply(void)
{
#ifndef NET_EXTRA_HOST_TEST
	{
		/* frames from the port and from the Wi-Fi interface bridged with it keep
		 * their receiving interface (if_ethersubr.c): the network's rules, DHCP and
		 * routing through WireGuard match on it */
		extern struct ifnet *net_extra_port, *net_extra_port_ra;
		int en = net_extra_eth_net();
		char ra[8];
		snprintf(ra, sizeof ra, "ra%d", en - 1);
		net_extra_port = en ? ifunit(NET_EXTRA_ETH) : 0;
		net_extra_port_ra = en ? ifunit(ra) : 0;
	}
#endif
	char names[NET_EXTRA_MAX][8];
	int i, count = net_extra_ifnames(names, NET_EXTRA_MAX);
	for (i = 0; i < count; i++) {
		struct ip_set set;
		unsigned long ip, mask;
		char range[40];
		net_extra_routed(names[i][2] - '0' + 1, &ip, &mask);
		range[0] = 0;
		CFG_get_strn(pool_ids[names[i][2] - '0'], range, sizeof range);
		memset(&set, 0, sizeof set);
		set.ip = ip;
		set.netmask = mask;
		if (!netif_alias_cfg(names[i], &set)) diag_printf("net: %s address failed\n", names[i]);
		{
			unsigned long dns[NET_DNS_MAX];

			dhcp_dns(names[i][2] - '0' + 1, dns);
			DHCPS_net_start(names[i], ip, mask, dns[0], dns[1], range);
		}
		if (net_extra_eth_net() == names[i][2] - '0' + 1)
			DHCPS_net_add_port(names[i], NET_EXTRA_ETH);
	}
	/* Wi-Fi is up: isolation rules may be loaded now (no-op if the
	 * firewall already has them); later firewall reloads add them again. */
#ifndef NET_EXTRA_HOST_TEST
	policy_setup(names, count);
#endif
	if (count && net_extra_bridge_base()) {
		nat_to_bridge(names, count);
#ifndef NET_EXTRA_HOST_TEST
		{
			/* port forwarding from the LAN bridge to the routed networks */
			extern void pf_nat_sync(void);
			pf_nat_sync();
		}
		{
			/* the NAT fast path (main.c leaves it off in this mode): for the
			 * sessions of these networks on the LAN bridge, not those of wg0 */
			extern void *ip_fastpath_lan;
			extern void ip_fastpath_init(void);
			ip_fastpath_lan = ifunit(SYS_lan_if);
			ip_fastpath_init();
		}
#endif
	}
	net_extra_fw_ready();
	/* also without routed networks: the traffic rules may filter network 1 */
	net_extra_fw_rules(FW_setrule);
#ifndef NET_EXTRA_HOST_TEST
	{
		/* sessions already in the fast path skip the filter: back through the
		 * rules just added */
		extern void flush_fcache(void);
		int s = splimp();
		flush_fcache();
		splx(s);
	}
#endif
}

/* Isolation rules are loaded once per firewall generation and only after the
 * Wi-Fi interfaces are up: running this from the monitor thread while the
 * driver initialises shifted the boot timing enough to expose a driver race
 * (TX before the BSS is ready -> crash in ParseTxSPacket). */
static volatile int wifi_ready, fw_applied;
/* First upstream DNS server: DHCP announces it to the routed networks, and
 * their isolation rules must let it through. */
unsigned long net_extra_dns(void) { return DNS_group_get(0); }
/* The second one, 0 if there is none or it repeats the first: announced and let
 * through too, so names still resolve when the first server is dead. */
unsigned long net_extra_dns2(void)
{
	unsigned long a = DNS_group_get(1);

	return net_extra_dns() && a != net_extra_dns() ? a : 0;
}
void net_extra_fw_ready(void) { wifi_ready = 1; }

/* The translation of the routed networks of a bridge-based setup, as at boot: after NAT_flush
 * (a lost LAN lease, init/mon_task.c) and when wg0 appears (wg/wg_ecos.c), which in every mode
 * also sets the route through the tunnel. Nothing before the Wi-Fi is up: net_extra_apply does
 * it then. */
void net_extra_nat_restore(void)
{
	char names[NET_EXTRA_MAX][8];
	int count;

	if (!wifi_ready) return;
	count = net_extra_ifnames(names, NET_EXTRA_MAX);
	policy_setup(names, count);	/* every mode: wg0 may be there now */
	if (count && net_extra_bridge_base()) nat_to_bridge(names, count);
}

/* Address and mask the main router gave this device (LAN lease in a bridge-based setup, WAN
 * address in the router modes); 0 if there is none now. The rescue address is our own. */
int net_extra_upstream(unsigned long *ip, unsigned long *mask)
{
	if (net_extra_bridge_base()) {
		if (lan_rescue_active()) return 0;
		*ip = SYS_lan_ip;
		*mask = SYS_lan_mask;
	} else {
		if (SYS_wan_up != CONNECTED) return 0;
		*ip = SYS_wan_ip;
		*mask = SYS_wan_mask;
	}
	return *ip != 0 && *ip != 0xffffffffUL && *mask != 0;
}

/* 1 if the two ranges share addresses */
int net_extra_same_range(unsigned long ip, unsigned long mask, unsigned long ip2, unsigned long mask2)
{
	return ((ip ^ ip2) & mask & mask2) == 0;
}

/* NAT networks that use addresses of the main router's network (bit n - 1 = network n): the
 * route stays on raN, so the main router cannot be reached */
unsigned net_extra_upstream_overlap(void)
{
	unsigned long up, upmask, ip, mask;
	char names[NET_EXTRA_MAX][8];
	unsigned set = 0;
	int i, n, count;

	if (!net_extra_upstream(&up, &upmask)) return 0;
	count = net_extra_ifnames(names, NET_EXTRA_MAX);
	for (i = 0; i < count; i++) {
		n = names[i][2] - '0' + 1;
		if (net_extra_routed(n, &ip, &mask) && net_extra_same_range(ip, mask, up, upmask))
			set |= 1U << (n - 1);
	}
	return set;
}

/* First active NAT network with addresses of the range ip/mask, meant for the rescue address; 0 if
 * there is none. With the same range on the LAN, the replies to the clients of that network do not
 * come back to it. bridge: for a bridge-based setup, where network 1 counts too; in the router
 * modes it is the LAN itself, which may have the range of the rescue address. */
int net_extra_rescue_net_in(int bridge, unsigned long ip, unsigned long mask)
{
	unsigned long nip, nmask;
	char val[64];
	int n, bss;

	val[0] = 0;
	CFG_get_strn(CFG_WLN_BssidNum, val, sizeof val);
	bss = atoi(val);
	for (n = bridge ? 1 : 2; n <= bss && n <= NET_EXTRA_MAX; n++) {
		val[0] = 0;
		CFG_get_strn(ip_ids[n - 1], val, sizeof val);
		if (val[0] && !net_extra_parse(val, &nip, &nmask) && net_extra_same_range(nip, nmask, ip, mask))
			return n;
	}
	return 0;
}

/* the same for the saved mode */
int net_extra_rescue_net(unsigned long ip, unsigned long mask)
{
	return net_extra_rescue_net_in(net_extra_bridge_base(), ip, mask);
}

/* 1 if the main router's network meets the tunnel network (WireGuard on). A save refuses it,
 * but the uplink may change afterwards: the connected route of wg0 then keeps those addresses
 * from the uplink, or the uplink keeps them from the tunnel. */
static int wg_upstream_overlap(void)
{
	unsigned long up, upmask, ip, mask;
	char val[64];

	val[0] = 0;
	CFG_get_strn(CFG_SYS_WG_EN, val, sizeof val);
	if (atoi(val) != 1 || !net_extra_upstream(&up, &upmask)) return 0;
	val[0] = 0;
	CFG_get_strn(CFG_SYS_WG_ADDR, val, sizeof val);
	return net_extra_wg_parse(val, &ip, &mask) >= 0 && net_extra_same_range(ip, mask, up, upmask);
}

/* after each address from the main router: one event for each network that gets into conflict */
void net_extra_upstream_check(void)
{
	static const int ssid_ids[NET_EXTRA_MAX] = { CFG_WLN_SSID1, CFG_WLN_SSID2, CFG_WLN_SSID3, CFG_WLN_SSID4, CFG_WLN_SSID5, CFG_WLN_SSID6, CFG_WLN_SSID7 };
	static unsigned told;
	static int told_wg;
	unsigned set = net_extra_upstream_overlap();
	int wg = wg_upstream_overlap();
	char ssid[64];
	int n;

	for (n = 0; n < NET_EXTRA_MAX; n++)
		if ((set & ~told) >> n & 1) {
			ssid[0] = 0;
			CFG_get_strn(ssid_ids[n], ssid, sizeof ssid);
			health_event("Network %d (%.32s): same addresses as the main router, change them", n + 1, ssid);
		}
	told = set;
	if (wg && !told_wg)
		health_event("WireGuard: same addresses as the main router, change the tunnel address");
	told_wg = wg;
}

extern void FW_flush(void);
extern void FW_init(void);
extern void fw_reload_lock(void);
extern void fw_reload_unlock(void);
extern void flush_fcache(void);
extern void pf_nat_sync(void);
extern void fr_lstate_flush(void);
extern void wlan_apply_runtime(void);
extern void sched_net_apply(void);

/* The LAN address is part of the isolation rules and of the DNS choice; in bridge-based
 * setups it is a DHCP lease that arrives after both were made: make them again. */
void net_extra_lan_changed(void)
{
	char names[NET_EXTRA_MAX][8];
	int s, val = 1;
	if (!wifi_ready || !net_extra_ifnames(names, NET_EXTRA_MAX)) return;
	diag_printf("net: network settings or LAN address changed, reloading isolation rules\n");
	fw_reload_lock();	/* fw_rules.c: one firewall reload at a time */
	/* as fw_rules_reload: no packet passes while the rule list is empty, and the
	 * connections in the NAT fast path go back through the filter */
	CFG_get(CFG_FW_EN, &val);
	if (val == 0) {
		s = splimp();
		FW_flush();
		FW_init();
		flush_fcache();
		splx(s);
	} else {
		FW_flush();
		FW_init();
		s = splimp();
		flush_fcache();
		/* an entry checked while the rules were half loaded is checked again (ip_state.c) */
		fr_lstate_flush();
		splx(s);
	}
	fw_reload_unlock();
	/* the forwarded connections arrive at the new address */
	pf_nat_sync();
	net_extra_dns_refresh();
}

void net_extra_fw_flushed(void) { fw_applied = 0; }

void live_apply(unsigned groups)
{
	/* Wi-Fi first; the rules and DNS also for the networks a schedule brought up */
	if (groups & LIVE_WIFI) wlan_apply_runtime();
	if (groups & LIVE_SCHED) sched_net_apply();
	/* the new rules also reach the open connections (FW_flush, flush_fcache) */
	if (groups & LIVE_NET) net_extra_lan_changed();
}

/* comma list membership, e.g. has("lan,wg", "wg") */
static int has(const char *list, const char *item)
{
	size_t n = strlen(item);
	const char *p = list;
	while ((p = strstr(p, item))) {
		if ((p == list || p[-1] == ',') && (p[n] == 0 || p[n] == ',')) return 1;
		p += n;
	}
	return 0;
}

/* 1 if routed network n (1..7) lists item in its REACH (e.g. "device") */
int net_extra_reaches(int n, const char *item)
{
	char reach[96];	/* the longest list, "device,lan,net1,...,net7,wg", is 45 characters */
	if (n < 1 || n > NET_EXTRA_MAX) return 0;
	reach[0] = 0;
	CFG_get_strn(reach_ids[n - 1], reach, sizeof reach);
	return has(reach, item);
}

static int prefix(unsigned long mask)
{
	unsigned long m = ntohl(mask);
	int n = 0;
	while (m & 0x80000000UL) { n++; m <<= 1; }
	return n;
}

static void rule(void (*set)(char *), const char *fmt, const char *ifn, unsigned long ip, int len)
{
	char buf[160], a[16];
	/* an address not known yet (bridge-based LAN before its DHCP lease)
	 * would turn into "to any" and block everything */
	if (len == 0) return;
	strcpy(a, inet_ntoa(*(struct in_addr *)&ip));
	snprintf(buf, sizeof buf, fmt, ifn, a, len);
	set(buf);
}

/* 1 if the clients of network n (1..7) are isolated from each other: item n of the
 * driver's ';' list, 0 when missing */
static int isolated(int n)
{
	char list[64];
	const char *p = list;

	list[0] = 0;
	CFG_get_strn(CFG_WLN_NoForwarding, list, sizeof list);
	while (--n > 0) {
		p = strchr(p, ';');
		if (!p) return 0;
		p++;
	}
	return atoi(p) != 0;
}

/* DNS servers of a NAT network: one IPv4 unicast address, or two separated by a comma. Returns
 * their number, with them in a (network order); -1 if s is not that. */
int net_extra_dns_parse(const char *s, unsigned long *a)
{
	int n;

	for (n = 0; n < NET_DNS_MAX; n++) {
		const char *comma = strchr(s, ',');
		size_t len = comma ? (size_t)(comma - s) : strlen(s);
		char item[16];
		struct in_addr in;
		unsigned long h;

		if (len >= sizeof item) return -1;
		memcpy(item, s, len);
		item[len] = 0;
		if (!ipv4_aton_strict(item, &in)) return -1;
		h = ntohl(in.s_addr);
		/* not this network, loopback, multicast and reserved, link-local */
		if (h >> 24 == 0 || h >> 24 == 127 || h >> 24 >= 224 || h >> 16 == 0xa9fe) return -1;
		a[n] = in.s_addr;
		if (!comma) return n + 1;
		s = comma + 1;
	}
	return -1;
}

static int in_range(unsigned long a, unsigned long ip, unsigned long mask)
{
	return mask && !((a ^ ip) & mask);
}

/* The tunnel's address and network for the rules; -1 (and 0/0) without a usable address. The /24
 * of a /31 or /32 counts only with WireGuard on, and shrinks to the address alone where it meets
 * a local network, which must keep its own rules. */
int net_extra_wg_net(unsigned long *ip, unsigned long *mask)
{
	char val[64], names[NET_EXTRA_MAX][8];
	unsigned long a, m;
	int kind, n, meets = 0;

	val[0] = 0;
	CFG_get_strn(CFG_SYS_WG_ADDR, val, sizeof val);
	kind = net_extra_wg_parse(val, ip, mask);
	if (kind < 0) *ip = *mask = 0;
	if (kind <= 0) return kind;
	val[0] = 0;
	CFG_get_strn(CFG_SYS_WG_EN, val, sizeof val);
	if (atoi(val) != 1) meets = 1;
	if (SYS_lan_ip && SYS_lan_mask && net_extra_same_range(*ip, *mask, SYS_lan_ip, SYS_lan_mask)) meets = 1;
	if (net_extra_upstream(&a, &m) && net_extra_same_range(*ip, *mask, a, m)) meets = 1;
	n = net_extra_ifnames(names, NET_EXTRA_MAX);
	while (n-- > 0)
		if (net_extra_routed(names[n][2] - '0' + 1, &a, &m) && net_extra_same_range(*ip, *mask, a, m)) meets = 1;
	if (meets) *mask = 0xffffffffUL;
	return kind;
}

/* Why the clients of NAT network n (1..7) cannot use the DNS server a, NULL if they can. Their
 * queries pass the isolation rules (port 53 only) when the network has Internet; without it
 * the server must be where "May reach" lets them go; through WireGuard it must be one the
 * device sends into the tunnel (only what has no route of its own takes it). */
const char *net_extra_dns_refused(const struct net_dns_site *s, int n, unsigned long a, int internet, int via_wg, int isolated, const char *reach)
{
	unsigned long ip = s->ip[n - 1], mask = s->mask[n - 1];
	char key[8] = "";
	int i, routed = 0;	/* 1: reached by a route of the device, not by the default one */

	for (i = 0; i < NET_EXTRA_MAX; i++)
		if (a == s->ip[i]) break;
	if (i < NET_EXTRA_MAX || a == s->lan || a == s->wan || a == s->wg || a == s->rescue)
		return "is an address of this device, which is not a DNS server";
	if (in_range(a, ip, mask)) {
		if (!(a & ~mask) || (a | mask) == 0xffffffffUL) return "is not a host address of this network";
		/* same link: nothing to pass */
		return isolated ? "is in this network, whose clients cannot see each other" : 0;
	}
	for (i = 0; i < NET_EXTRA_MAX; i++)
		if (in_range(a, s->ip[i], s->mask[i])) {
			snprintf(key, sizeof key, "net%d", i + 1);
			routed = 1;
		}
	if (!key[0] && in_range(a, s->lan, s->lan_mask)) {
		strcpy(key, "lan");
		routed = 1;
	}
	if (in_range(a, s->wan, s->wan_mask)) routed = 1;
	if (!key[0] && in_range(a, s->wg, s->wg_mask)) strcpy(key, "wg");
	for (i = 0; i < RT_ROUTES_MAX; i++) {
		struct rt_route r;

		if (!rt_routes_get(i, &r) && r.on && in_range(a, r.dst, r.mask) && !in_range(r.gw, s->wg, s->wg_mask))
			routed = 1;
	}
	if (!internet) {
		/* "net1" names the LAN when network 1 is the LAN */
		if (key[0] && (has(reach, key) || (!strcmp(key, "lan") && !s->ip[0] && has(reach, "net1")))) return 0;
		return "cannot be reached: this network has no Internet and may not reach it";
	}
	if (via_wg)
		return routed ? "is outside the WireGuard tunnel, which the DNS queries of this network must take" : 0;
	if (!strcmp(key, "wg") && !has(reach, "wg"))
		return "is in the WireGuard network, which this network may not reach";
	return 0;
}

/* net_extra_dns_refused for NAT network n with the settings and addresses of now */
static const char *dns_refused_now(int n, unsigned long a)
{
	struct net_dns_site s;
	char names[NET_EXTRA_MAX][8], val[64], reach[64];
	int i, k, internet;

	memset(&s, 0, sizeof s);
	i = net_extra_ifnames(names, NET_EXTRA_MAX);
	while (i-- > 0) {
		k = names[i][2] - '0';
		net_extra_routed(k + 1, &s.ip[k], &s.mask[k]);
	}
	s.lan = SYS_lan_ip;
	s.lan_mask = SYS_lan_mask;
	if (!net_extra_bridge_base() && !net_extra_upstream(&s.wan, &s.wan_mask)) s.wan = s.wan_mask = 0;
	net_extra_wg_net(&s.wg, &s.wg_mask);
	s.rescue = lan_rescue_planned_ip();
	val[0] = 0;
	CFG_get_strn(internet_ids[n - 1], val, sizeof val);
	internet = strcmp(val, "0") != 0;
	reach[0] = 0;
	CFG_get_strn(reach_ids[n - 1], reach, sizeof reach);
	return net_extra_dns_refused(&s, n, a, internet, net_extra_via_wg(n), isolated(n), reach);
}

/* The DNS servers set for NAT network n (SYS_NETn_DNS) that its clients can use, in a
 * (NET_DNS_MAX items, unused ones 0): their number, 0 when the default applies. */
int net_extra_own_dns(int n, unsigned long *a)
{
	char val[64];
	unsigned long set[NET_DNS_MAX];
	int i, count, got = 0;

	memset(a, 0, NET_DNS_MAX * sizeof *a);
	if (n < 1 || n > NET_EXTRA_MAX) return 0;
	val[0] = 0;
	CFG_get_strn(dns_ids[n - 1], val, sizeof val);
	count = val[0] ? net_extra_dns_parse(val, set) : 0;
	for (i = 0; i < count; i++)
		if (!dns_refused_now(n, set[i]) && !(got && a[0] == set[i]))
			a[got++] = set[i];
	return got;
}

/* The DNS server of NAT network n, sent through the tunnel, without own ones: SYS_WG_DNS, or
 * 1.1.1.1 when it is not set or the clients could not use it (for example an address of the
 * main router's network: DHCP would offer it and the rules would refuse it) */
static unsigned long wg_dns(int n)
{
	char val[20];
	unsigned long a;

	val[0] = 0;
	CFG_get_strn(CFG_SYS_WG_DNS, val, sizeof val);
	a = inet_addr(val);
	return val[0] && a != 0xffffffffUL && a && !dns_refused_now(n, a) ? a : inet_addr("1.1.1.1");
}

/* IPFilter rules for routed networks (called from FW_basic_rule):
 * others (the LAN, the device) may open connections into a routed network
 * and get replies through state; a routed network reaches only what its
 * REACH list names, plus the Internet unless INTERNET is 0. Private addresses
 * beyond the main router (the provider's modem) are not the Internet. */
void net_extra_fw_rules(void (*set)(char *))
{
	/* one entry more than the networks: the Ethernet port */
	char names[NET_EXTRA_MAX + 1][8], reach[NET_EXTRA_MAX + 1][64], val[64], buf[160];
	unsigned long ip[NET_EXTRA_MAX + 1], mask[NET_EXTRA_MAX + 1], wg_ip = 0, wg_mask = 0;
	int internet[NET_EXTRA_MAX + 1], num[NET_EXTRA_MAX + 1], via_wg[NET_EXTRA_MAX + 1];
	int i, j, count;
	const unsigned long rescue = lan_rescue_planned_ip();
	unsigned long dns, dns2, wan_ip = 0;
	int rm_port = 0;

	if (!wifi_ready || fw_applied) return;
	fw_applied = 1;
	/* port forwarding first: a forwarded connection opens a light state entry
	 * towards its target, so its replies pass whatever the rules below say */
	pf_fw_load(set);
	/* traffic rules of the page (init/fw_rules.c) next: they may allow or
	 * block before the isolation below */
	fw_rules_load(set);
	count = net_extra_ifnames(names, NET_EXTRA_MAX);
	dns = net_extra_dns();
	dns2 = net_extra_dns2();
	/* router modes: the WAN address is one of this device's addresses too
	 * (a repeater has no WAN). The port of the remote management, when on,
	 * stays open: httpd applies its own address restriction there. */
	if (!net_extra_bridge_base() && SYS_wan_ip != 0xffffffffUL)
		wan_ip = SYS_wan_ip;
	val[0] = 0;
	CFG_get_strn(CFG_SYS_RM_EN, val, sizeof val);
	if (atoi(val) == 1) {
		val[0] = 0;
		CFG_get_strn(CFG_SYS_RM_PORT, val, sizeof val);
		rm_port = atoi(val);
	}

	net_extra_wg_net(&wg_ip, &wg_mask);
	for (i = 0; i < count; i++) {
		num[i] = names[i][2] - '0' + 1;
		net_extra_routed(num[i], &ip[i], &mask[i]);
		reach[i][0] = 0;
		CFG_get_strn(reach_ids[num[i] - 1], reach[i], sizeof reach[i]);
		val[0] = 0;
		CFG_get_strn(internet_ids[num[i] - 1], val, sizeof val);
		internet[i] = strcmp(val, "0") != 0;
		via_wg[i] = net_extra_via_wg(num[i]);
	}
	/* "net1" names the LAN when network 1 is the main LAN (not routed here) */
	for (i = 0; i < count; i++)
		if (!net_extra_routed(1, 0, 0) && has(reach[i], "net1") && !has(reach[i], "lan") && strlen(reach[i]) + 5 < sizeof reach[i])
			strcat(reach[i], reach[i][0] ? ",lan" : "lan");
	if (count) diag_printf("net: isolation rules for %d routed network(s)\n", count);
	{
		/* the Ethernet port in a routed network gets that network's rules */
		int e = net_extra_eth_net();
		for (i = 0; i < count; i++)
			if (num[i] == e) {
				strcpy(names[count], NET_EXTRA_ETH);
				num[count] = num[i]; ip[count] = ip[i]; mask[count] = mask[i];
				strcpy(reach[count], reach[i]); internet[count] = internet[i]; via_wg[count] = via_wg[i];
				count++;
				break;
			}
	}
	for (i = 0; i < count; i++) {
		const char *x = names[i];
		snprintf(buf, sizeof buf, "pass out quick on %s from any to any keep state\n", x);
		set(buf);
		if (internet[i]) {
			/* the DNS server is usually inside the LAN range blocked below. The network's
			 * own servers replace the upstream ones; one inside the network itself is on
			 * the same link and needs no rule. */
			unsigned long own[NET_DNS_MAX];
			const int nown = net_extra_own_dns(num[i], own);

			for (j = 0; j < nown; j++)
				if ((own[j] ^ ip[i]) & mask[i])
					rule(set, "pass in quick on %s proto tcp/udp from any to %s/%d port = 53\n", x, own[j], 32);
			if (!nown && via_wg[i] && wg_ip) {
				/* the tunnel's DNS server inside the tunnel network, closed below to a
				 * network that may not reach WireGuard */
				const unsigned long d = wg_dns(num[i]);

				if (!((d ^ wg_ip) & wg_mask))
					rule(set, "pass in quick on %s proto tcp/udp from any to %s/%d port = 53\n", x, d, 32);
			}
			if (!nown && !via_wg[i] && dns) {
				rule(set, "pass in quick on %s proto tcp/udp from any to %s/%d port = 53\n", x, dns, 32);
				if (dns2) rule(set, "pass in quick on %s proto tcp/udp from any to %s/%d port = 53\n", x, dns2, 32);
			}
		}
		if (!has(reach[i], "device")) {
			rule(set, "block in quick on %s from any to %s/%d\n", x, ip[i], 32);
			rule(set, "block in quick on %s from any to %s/%d\n", x, SYS_lan_ip, 32);
			if (rescue) rule(set, "block in quick on %s from any to %s/%d\n", x, rescue, 32);
			if (wg_ip) rule(set, "block in quick on %s from any to %s/%d\n", x, wg_ip, 32);
			if (wan_ip) {
				if (rm_port > 0 && rm_port < 65536) {
					snprintf(buf, sizeof buf, "pass in quick on %s proto tcp from any to %s/32 port = %d\n",
					         x, inet_ntoa(*(struct in_addr *)&wan_ip), rm_port);
					set(buf);
				}
				rule(set, "block in quick on %s from any to %s/%d\n", x, wan_ip, 32);
			}
			for (j = 0; j < count; j++)
				if (num[j] != num[i]) rule(set, "block in quick on %s from any to %s/%d\n", x, ip[j], 32);
			} else {
			/* every address of the device, ahead of the blocks of the ranges they are in. The
			 * uplink's is a lease: net_extra_lan_changed reloads the rules when it changes. */
			rule(set, "pass in quick on %s from any to %s/%d\n", x, ip[i], 32);
			if (SYS_lan_ip) rule(set, "pass in quick on %s from any to %s/%d\n", x, SYS_lan_ip, 32);
			if (rescue) rule(set, "pass in quick on %s from any to %s/%d\n", x, rescue, 32);
			if (wg_ip) rule(set, "pass in quick on %s from any to %s/%d\n", x, wg_ip, 32);
			if (wan_ip) rule(set, "pass in quick on %s from any to %s/%d\n", x, wan_ip, 32);
			for (j = 0; j < count; j++)
				if (num[j] != num[i]) rule(set, "pass in quick on %s from any to %s/%d\n", x, ip[j], 32);
		}
		if (isolated(num[i])) {
			/* the driver keeps isolated clients apart on the air, but a packet sent to
			 * the gateway's MAC for another client would be routed back to it */
			rule(set, "block in quick on %s from any to %s/%d\n", x, ip[i] & mask[i], prefix(mask[i]));
		}
		if (!has(reach[i], "lan"))
			rule(set, "block in quick on %s from any to %s/%d\n", x, SYS_lan_ip & SYS_lan_mask, prefix(SYS_lan_mask));
		for (j = 0; j < count; j++) {
			char key[8];
			snprintf(key, sizeof key, "net%d", num[j]);
			if (num[j] != num[i] && !has(reach[i], key))
				rule(set, "block in quick on %s from any to %s/%d\n", x, ip[j] & mask[j], prefix(mask[j]));
		}
		if (wg_ip && !has(reach[i], "wg"))
			rule(set, "block in quick on %s from any to %s/%d\n", x, wg_ip & wg_mask, prefix(wg_mask));
		if (internet[i] && via_wg[i]) {
			/* allowed local destinations stay local; everything else is
			 * routed into the WireGuard tunnel (NAT to the wg0 address) */
			if (has(reach[i], "lan")) rule(set, "pass in quick on %s from any to %s/%d\n", x, SYS_lan_ip & SYS_lan_mask, prefix(SYS_lan_mask));
			for (j = 0; j < count; j++) {
				char key[8];
				snprintf(key, sizeof key, "net%d", num[j]);
				if (num[j] != num[i] && has(reach[i], key))
					rule(set, "pass in quick on %s from any to %s/%d\n", x, ip[j] & mask[j], prefix(mask[j]));
			}
			snprintf(buf, sizeof buf, "pass in quick on %s to wg0 from any to any\n", x);
			set(buf);
		}
		if (internet[i] && !via_wg[i] && !has(reach[i], "lan")) {
			/* what is allowed among the private addresses, then no other of them. The DNS
			 * servers, which may be there too, passed above. */
			if (!isolated(num[i])) rule(set, "pass in quick on %s from any to %s/%d\n", x, ip[i] & mask[i], prefix(mask[i]));
			if (wg_ip && has(reach[i], "wg")) rule(set, "pass in quick on %s from any to %s/%d\n", x, wg_ip & wg_mask, prefix(wg_mask));
			for (j = 0; j < count; j++) {
				char key[8];
				snprintf(key, sizeof key, "net%d", num[j]);
				if (num[j] != num[i] && has(reach[i], key))
					rule(set, "pass in quick on %s from any to %s/%d\n", x, ip[j] & mask[j], prefix(mask[j]));
			}
			rule(set, "block in quick on %s from any to %s/%d\n", x, inet_addr("10.0.0.0"), 8);
			rule(set, "block in quick on %s from any to %s/%d\n", x, inet_addr("172.16.0.0"), 12);
			rule(set, "block in quick on %s from any to %s/%d\n", x, inet_addr("192.168.0.0"), 16);
		}
		if (!internet[i]) {
			/* only the allowed local destinations, nothing beyond */
			if (has(reach[i], "lan")) rule(set, "pass in quick on %s from any to %s/%d\n", x, SYS_lan_ip & SYS_lan_mask, prefix(SYS_lan_mask));
			if (wg_ip && has(reach[i], "wg")) rule(set, "pass in quick on %s from any to %s/%d\n", x, wg_ip & wg_mask, prefix(wg_mask));
			for (j = 0; j < count; j++) {
				char key[8];
				snprintf(key, sizeof key, "net%d", num[j]);
				if (num[j] != num[i] && has(reach[i], key))
					rule(set, "pass in quick on %s from any to %s/%d\n", x, ip[j] & mask[j], prefix(mask[j]));
			}
			snprintf(buf, sizeof buf, "block in quick on %s all\n", x);
			set(buf);
		}
	}
}
