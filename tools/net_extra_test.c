/* Host test for init/net_extra.c: routed-network detection and the IPFilter
 * isolation rules. Built by tools/test_wifi_ui.py with -DNET_EXTRA_HOST_TEST. */
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/ip.h>
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define diag_printf printf

enum { CFG_SYS_NET2_IP = 1, CFG_SYS_NET3_IP, CFG_SYS_NET4_IP, CFG_SYS_NET2_REACH, CFG_SYS_NET3_REACH, CFG_SYS_NET4_REACH,
       CFG_SYS_NET2_INTERNET, CFG_SYS_NET3_INTERNET, CFG_SYS_NET4_INTERNET, CFG_SYS_NET2_VIA, CFG_SYS_NET3_VIA, CFG_SYS_NET4_VIA, CFG_SYS_NET5_IP, CFG_SYS_NET6_IP, CFG_SYS_NET7_IP, CFG_SYS_NET5_REACH, CFG_SYS_NET6_REACH, CFG_SYS_NET7_REACH, CFG_SYS_NET5_INTERNET, CFG_SYS_NET6_INTERNET, CFG_SYS_NET7_INTERNET, CFG_SYS_NET5_VIA, CFG_SYS_NET6_VIA, CFG_SYS_NET7_VIA, CFG_SYS_NET1_IP, CFG_SYS_NET1_REACH, CFG_SYS_NET1_INTERNET, CFG_SYS_NET1_VIA, CFG_SYS_OPMODE, CFG_SYS_WG_DNS, CFG_SYS_ETH_NET, CFG_WLN_ApCliEnable, CFG_WLN_BssidNum, CFG_SYS_NET1_POOL, CFG_SYS_NET2_POOL, CFG_SYS_NET3_POOL, CFG_SYS_NET4_POOL, CFG_SYS_NET5_POOL, CFG_SYS_NET6_POOL, CFG_SYS_NET7_POOL, CFG_SYS_NET1_DNS, CFG_SYS_NET2_DNS, CFG_SYS_NET3_DNS, CFG_SYS_NET4_DNS, CFG_SYS_NET5_DNS, CFG_SYS_NET6_DNS, CFG_SYS_NET7_DNS, CFG_SYS_WG_ADDR, CFG_SYS_WG_EN, CFG_SYS_RM_EN, CFG_SYS_RM_PORT,
       CFG_WLN_SSID1, CFG_WLN_SSID2, CFG_WLN_SSID3, CFG_WLN_SSID4, CFG_WLN_SSID5, CFG_WLN_SSID6, CFG_WLN_SSID7, CFG_WLN_NoForwarding, CFG_FW_EN, CFG_MAX };
static char cfg[CFG_MAX][64];
static int CFG_get_str(int id, char *val) { strcpy(val, cfg[id]); return 0; }
static int CFG_get_strn(int id, char *val, int sz) { snprintf(val, sz, "%s", cfg[id]); return 0; }
static char *user_rule;
static void fw_rules_load(void (*set)(char *)) { if (user_rule) set(user_rule); } /* init/fw_rules.c, tested by fw_rules_test.c */
#define PORT_FWD_HOST_TEST
#include "port_fwd.c"
/* pf_fw_load of init/port_fwd.c with one rule, against pf_env */
static const char *pf_line;
static struct pf_env pf_env;
static void pf_fw_load(void (*set)(char *))
{
	struct pf_rule r;

	if (pf_line) {
		assert(!pf_rule_parse(pf_line, &r, 0, 0));
		pf_rule_fw_lines(&r, &pf_env, set);
	}
}
struct ip_set { unsigned long ip, netmask; };
static struct ip_set primary_lan_ip_set;
#define SYS_lan_ip   (primary_lan_ip_set.ip)
#define SYS_lan_mask (primary_lan_ip_set.netmask)
static unsigned long test_wan_ip;
#define SYS_wan_ip   test_wan_ip
static unsigned long test_wan_mask;
static int test_wan_up, test_rescue, nevents;
#define SYS_wan_mask test_wan_mask
#define SYS_wan_up   test_wan_up
#define CONNECTED    1
static int lan_rescue_active(void) { return test_rescue; }
static char event[96];	/* HEALTH_EVENT_TEXT_MAX */
static void health_event(const char *fmt, ...)
{
	va_list ap;
	nevents++;
	va_start(ap, fmt);
	assert(vsnprintf(event, sizeof event, fmt, ap) < (int)sizeof event);
	va_end(ap);
}
typedef int cyg_bool_t;
static cyg_bool_t netif_alias_cfg(const char *intf, struct ip_set *setp) { (void)intf; (void)setp; return 1; }
static char ranges[8][40]; /* range handed to the DHCP server of raN */
static unsigned long handed[8][2]; /* DNS servers handed to the DHCP server of raN */
static int DHCPS_net_start(const char *ifname, unsigned long ip, unsigned long mask, unsigned long dns, unsigned long dns2, const char *range) { (void)ip; (void)mask; handed[ifname[2] - '0'][0] = dns; handed[ifname[2] - '0'][1] = dns2; strcpy(ranges[ifname[2] - '0'], range); return 0; }
/* the static routes of the page (init/static_rt.c) */
#include "static_rt.h"
static struct rt_route test_route;
int rt_routes_get(int i, struct rt_route *r) { if (i || !test_route.dst) return -1; *r = test_route; return 0; }
static int DHCPS_net_add_port(const char *ifname, const char *port) { (void)ifname; (void)port; return 0; }
static unsigned long test_dns, test_dns2;
static unsigned long DNS_group_get(int i) { return i == 0 ? test_dns : i == 1 ? test_dns2 : 0; }
static void FW_setrule(char *r) { (void)r; }
static int no_rescue;	/* its range belongs to a NAT network */
static unsigned long lan_rescue_planned_ip(void) { return no_rescue ? 0 : inet_addr("192.168.11.1"); }
#define SYS_lan_if "br0"
struct ifnet;
static int no_wg0;	/* the tunnel's interface is not there yet */
static struct ifnet *ifunit(const char *name)
{
	static char ifs[16][8];	/* one address for each name, as for an interface */
	int i;

	if (no_wg0 && !strcmp(name, "wg0")) return 0;
	for (i = 0; ifs[i][0] && strcmp(ifs[i], name); i++) ;
	assert(i < 16);
	strcpy(ifs[i], name);
	return (struct ifnet *)ifs[i];
}
/* the NAT table as IPFilter keeps it: a rule differing only in fromif is a duplicate, refused
 * when added and taken for the same when deleted */
static char nat[64][160];
static int nnat, nat_refused, nat_deleted;
static int nat_find(const char *r)
{
	const char *f = strstr(r, " fromif "), *t = strstr(r, " 0/0 ");
	int i;

	assert(f && t);
	for (i = 0; i < nnat; i++) {
		const char *g = strstr(nat[i], " fromif "), *u = strstr(nat[i], " 0/0 ");

		if (f - r == g - nat[i] && !strncmp(nat[i], r, f - r) && !strcmp(u, t)) return i;
	}
	return -1;
}
static void NAT_setrule(char *r)
{
	if (nat_find(r) >= 0) { nat_refused++; return; }
	assert(nnat < 64);
	strcpy(nat[nnat++], r);
}
static void NAT_delrule(char *r)
{
	int i = nat_find(r);

	assert(i >= 0);
	nat_deleted++;
	memmove(nat[i], nat[i + 1], (--nnat - i) * sizeof nat[0]);
}
#define extern static /* the file's extern declarations refer to the stubs above */
/* the policy routing of net_extra.c: the mbuf field it reads and the hooks it sets */
struct mbuf { struct { struct ifnet *rcvif; } m_pkthdr; char *m_data; };
#define mtod(m, t) ((t)((m)->m_data))
static u_long (*ip_policy_nexthop)(struct mbuf *);
static void *ip_fastpath_noif[8];
static int spl;	/* splimp nesting */
static int splimp(void) { return spl++; }
static void splx(int s) { spl = s; }
/* what net_extra_lan_changed calls: the firewall reload collects the rules as load() does */
static int reloads;
static int CFG_get(int id, int *val) { *val = atoi(cfg[id]); return 0; }
static void fw_reload_lock(void) {}
static void fw_reload_unlock(void) {}
static char applied[16];	/* what live_apply ran, in order */
static void note(char c) { size_t n = strlen(applied); if (n + 1 < sizeof applied) applied[n] = c; }
static int rechecks;
static void FW_flush(void) { note('n'); }
static void fr_lstate_flush(void) { assert(spl); rechecks++; }
static void wlan_apply_runtime(void) { note('w'); }
static void sched_net_apply(void) { note('s'); }
static void load(void);
static void FW_init(void) { reloads++; load(); }
static void flush_fcache(void) {}
static void pf_nat_sync(void) {}
/* the running DHCP pools: their lock is a mutex, never taken under splimp */
static void DHCPS_net_set_dns(const char *ifname, unsigned long dns, unsigned long dns2) { assert(!spl); handed[ifname[2] - '0'][0] = dns; handed[ifname[2] - '0'][1] = dns2; }
#include "net_extra.c"
#undef extern

static char rules[512][160];
static int nrules;
static void collect(char *r) { assert(nrules < 512); strcpy(rules[nrules++], r); }
static int find(const char *r) { int i; for (i = 0; i < nrules; i++) if (!strcmp(rules[i], r)) return i; return -1; }

/* what the rules do with a packet of ifn: 1 passed, 0 blocked (first match wins) */
static int passes(const char *ifn, const char *to, int port)
{
	unsigned long dst = ntohl(inet_addr(to));
	int i;

	for (i = 0; i < nrules; i++) {
		char act[8], on[8], addr[32], *p = strstr(rules[i], " to "), *q;
		int len = 32;
		unsigned long net;

		if (sscanf(rules[i], "%7s in quick on %7s", act, on) != 2 || strcmp(on, ifn)) continue;
		if (strstr(rules[i], " all\n") || strstr(rules[i], " to wg0 ")) return act[0] == 'p';
		if ((q = strstr(rules[i], "port = ")) && atoi(q + 7) != port) continue;
		assert(p && sscanf(p + 4, "%31[0-9.]/%d", addr, &len) >= 1);
		net = ntohl(inet_addr(addr));
		if (((dst ^ net) >> (32 - len)) == 0) return act[0] == 'p';
	}
	return 1;
}

static void load(void);

/* A forwarded connection from a closed network. passes() gets the packet as the filter does:
 * fr_check translates it first (ip_natin), so the destination is the target's address. */
static void port_forward(void)
{
	int i, iso, inet;

	strcpy(cfg[CFG_SYS_OPMODE], "2");
	strcpy(cfg[CFG_WLN_BssidNum], "3");
	strcpy(cfg[CFG_SYS_NET2_IP], "10.0.2.1/24");
	strcpy(cfg[CFG_SYS_NET3_IP], "10.0.3.1/24");
	cfg[CFG_SYS_NET2_REACH][0] = cfg[CFG_SYS_NET3_REACH][0] = cfg[CFG_SYS_NET2_VIA][0] = cfg[CFG_SYS_NET3_VIA][0] = 0;
	memset(&pf_env, 0, sizeof pf_env);
	strcpy(pf_env.in_if, "apcli0");
	pf_env.in_ip = inet_addr("192.168.50.2");
	for (i = 0; i < 2; i++) {
		struct pf_net *x = &pf_env.net[pf_env.nnet++];
		x->id = i + 2;
		x->ip = inet_addr(i ? "10.0.3.1" : "10.0.2.1");
		x->mask = inet_addr("255.255.255.0");
		strcpy(x->ifn[x->nif++], i ? "ra2" : "ra1");
		x->present = 1;
	}
	for (iso = 0; iso < 2; iso++)
		for (inet = 0; inet < 2; inet++) {
			strcpy(cfg[CFG_WLN_NoForwarding], iso ? "0;1;1" : "0;0;0");
			strcpy(cfg[CFG_SYS_NET2_INTERNET], inet ? "1" : "0");
			strcpy(cfg[CFG_SYS_NET3_INTERNET], inet ? "1" : "0");
			/* choice off: closed as without the rule */
			pf_line = "1;NAS;tcp;8080;10.0.3.50;80";
			load();
			assert(!passes("ra1", "10.0.3.50", 80));
			pf_line = "1;NAS;tcp;8080;10.0.3.50;80;wg";
			load();
			assert(!passes("ra1", "10.0.3.50", 80));
			/* on: that port of that device, nothing else */
			pf_line = "1;NAS;tcp;8080;10.0.3.50;80;nets";
			load();
			assert(passes("ra1", "10.0.3.50", 80));
			assert(!passes("ra1", "10.0.3.50", 81) && !passes("ra1", "10.0.3.50", 8080) && !passes("ra1", "10.0.3.51", 80));
			assert(!passes("ra1", "10.0.2.1", 80) && !passes("ra1", "10.0.3.1", 80) && !passes("ra1", "192.168.50.1", 80));
			/* the target's network gets no way into the other one; its replies go by
			 * the state this rule opens, loaded before the isolation */
			assert(!passes("ra2", "10.0.2.50", 80));
			assert(find("pass out quick on ra2 proto tcp from any to 10.0.3.50/32 port = 80 keep state\n") == 0);
		}
	pf_line = NULL;
	cfg[CFG_WLN_NoForwarding][0] = 0;
	cfg[CFG_SYS_NET3_IP][0] = cfg[CFG_SYS_NET3_INTERNET][0] = 0;
	strcpy(cfg[CFG_SYS_NET2_INTERNET], "1");
	strcpy(cfg[CFG_SYS_OPMODE], "3");
}

/* "device" in REACH opens every address of the unit, the uplink's lease too, and nothing else of the
 * ranges they are in; without it none. The uplink address changes: the rules follow the new one. */
static void unit_addresses(void)
{
	static const char *const own[] = { "10.0.2.1", "10.0.3.1", "192.168.11.1", "10.8.0.30" };
	unsigned long sip = SYS_lan_ip, smask = SYS_lan_mask;
	int dev, iso, inet, via, k;
	char wg[64], net3[64];

	strcpy(wg, cfg[CFG_SYS_WG_ADDR]);
	strcpy(net3, cfg[CFG_SYS_NET3_IP]);
	strcpy(cfg[CFG_SYS_OPMODE], "3");
	strcpy(cfg[CFG_SYS_WG_ADDR], "10.8.0.30/24");
	strcpy(cfg[CFG_SYS_NET2_IP], "10.0.2.1/24");
	strcpy(cfg[CFG_SYS_NET3_IP], "10.0.3.1/24");
	SYS_lan_mask = inet_addr("255.255.254.0");
	for (dev = 0; dev < 2; dev++) for (iso = 0; iso < 2; iso++) for (inet = 0; inet < 2; inet++) for (via = 0; via < 2; via++) {
		strcpy(cfg[CFG_SYS_NET2_REACH], dev ? "device" : "");
		strcpy(cfg[CFG_WLN_NoForwarding], iso ? "0;1" : "0;0");
		strcpy(cfg[CFG_SYS_NET2_INTERNET], inet ? "1" : "0");
		strcpy(cfg[CFG_SYS_NET2_VIA], via ? "wg" : "");
		SYS_lan_ip = inet_addr("10.50.254.100");
		load();
		for (k = 0; k < 4; k++) assert(passes("ra1", own[k], 80) == dev);
		assert(passes("ra1", "10.50.254.100", 80) == dev && passes("ra1", "10.50.254.100", 23) == dev);
		assert(!passes("ra1", "10.50.254.1", 80) && !passes("ra1", "10.50.254.101", 80) && !passes("ra1", "10.50.255.9", 80));
		assert(!passes("ra1", "10.0.3.9", 80) && !passes("ra1", "10.8.0.1", 80));
		/* a new lease */
		SYS_lan_ip = inet_addr("10.50.254.77");
		load();
		assert(passes("ra1", "10.50.254.77", 80) == dev && !passes("ra1", "10.50.254.100", 80));
		/* no lease yet */
		SYS_lan_ip = 0;
		load();
		for (k = 0; k < nrules; k++) assert(strncmp(rules[k], "pass in", 7) || !strstr(rules[k], " 0.0.0.0/"));
	}
	SYS_lan_ip = sip; SYS_lan_mask = smask;
	strcpy(cfg[CFG_SYS_WG_ADDR], wg);
	strcpy(cfg[CFG_SYS_NET3_IP], net3);
	strcpy(cfg[CFG_SYS_NET2_INTERNET], "1");
	cfg[CFG_SYS_NET2_REACH][0] = cfg[CFG_SYS_NET2_VIA][0] = cfg[CFG_WLN_NoForwarding][0] = 0;
}

static void load(void)
{
	nrules = 0;
	net_extra_fw_flushed();
	net_extra_fw_rules(collect);
}

/* a network without the LAN: private addresses beyond the main router are closed */
static void private_ranges(void)
{
	unsigned long wan = test_wan_ip;
	char wg[64];

	strcpy(cfg[CFG_SYS_OPMODE], "2");
	strcpy(cfg[CFG_WLN_BssidNum], "3");
	strcpy(wg, cfg[CFG_SYS_WG_ADDR]);
	strcpy(cfg[CFG_SYS_WG_ADDR], "10.8.0.30/24");
	strcpy(cfg[CFG_SYS_NET2_IP], "10.0.2.1/24");
	strcpy(cfg[CFG_SYS_NET2_INTERNET], "1");
	cfg[CFG_SYS_NET2_REACH][0] = cfg[CFG_SYS_NET2_VIA][0] = cfg[CFG_WLN_NoForwarding][0] = 0;
	test_wan_ip = inet_addr("192.168.50.2");
	test_dns = inet_addr("192.168.1.1"); /* the modem, beyond the main router */
	test_dns2 = inet_addr("10.0.1.54");

	load();
	assert(passes("ra1", "192.168.1.1", 53) && passes("ra1", "10.0.1.54", 53));
	assert(!passes("ra1", "192.168.1.1", 80) && !passes("ra1", "192.168.50.1", 80) && !passes("ra1", "10.200.1.1", 80));
	assert(!passes("ra1", "172.16.0.1", 80) && !passes("ra1", "172.31.255.1", 80) && !passes("ra1", "10.0.3.9", 80));
	assert(passes("ra1", "8.8.8.8", 443) && passes("ra1", "172.32.0.1", 443) && passes("ra1", "192.169.0.1", 443) && passes("ra1", "11.0.0.1", 443));
	/* its own range is in 10/8; the device stays closed */
	assert(passes("ra1", "10.0.2.77", 80) && !passes("ra1", "10.0.2.1", 80) && !passes("ra1", "192.168.50.2", 80) && !passes("ra1", "192.168.11.1", 80));
	/* connections opened into the network (port forwarding too): their answers go by state */
	assert(find("pass out quick on ra1 from any to any keep state\n") >= 0);
	strcpy(cfg[CFG_WLN_NoForwarding], "0;1");
	load();
	assert(!passes("ra1", "10.0.2.77", 80) && !passes("ra1", "192.168.1.1", 80) && passes("ra1", "8.8.8.8", 443));

	/* a rule of the user that accepts comes first */
	user_rule = "pass in quick on ra1 from any to 192.168.1.1/32\n";
	load();
	assert(passes("ra1", "192.168.1.1", 80) && !passes("ra1", "192.168.1.2", 80));
	user_rule = NULL;

	/* what REACH lists stays open, isolated or not */
	{
		int iso;

		for (iso = 0; iso < 2; iso++) {
			strcpy(cfg[CFG_WLN_NoForwarding], iso ? "0;1" : "0;0");
			strcpy(cfg[CFG_SYS_NET2_REACH], "device,net3,wg");
			load();
			assert(passes("ra1", "10.0.2.1", 80) && passes("ra1", "192.168.50.2", 80) && passes("ra1", "192.168.11.1", 80));
			assert(passes("ra1", "10.0.3.9", 80) && passes("ra1", "10.8.0.1", 80));
			assert(!passes("ra1", "192.168.1.1", 80) && !passes("ra1", "192.168.50.1", 80) && !passes("ra1", "10.0.1.9", 80));
			strcpy(cfg[CFG_SYS_NET2_REACH], "lan");
			load();
			assert(passes("ra1", "192.168.1.1", 80) && passes("ra1", "10.0.1.9", 80) && !passes("ra1", "10.0.3.9", 80));
			assert(find("block in quick on ra1 from any to 10.0.0.0/8\n") < 0);
		}
		cfg[CFG_WLN_NoForwarding][0] = 0;
	}

	/* through WireGuard: private addresses at the other end are reached */
	cfg[CFG_SYS_NET2_REACH][0] = 0;
	strcpy(cfg[CFG_SYS_NET2_VIA], "wg");
	load();
	assert(passes("ra1", "192.168.77.1", 80) && !passes("ra1", "10.0.1.9", 80) && find("block in quick on ra1 from any to 192.168.0.0/16\n") < 0);
	cfg[CFG_SYS_NET2_VIA][0] = 0;

	/* no Internet: everything is closed already */
	strcpy(cfg[CFG_SYS_NET2_INTERNET], "0");
	load();
	assert(!passes("ra1", "192.168.1.1", 80) && !passes("ra1", "192.168.1.1", 53) && !passes("ra1", "8.8.8.8", 443));
	assert(find("block in quick on ra1 from any to 10.0.0.0/8\n") < 0);

	strcpy(cfg[CFG_SYS_NET2_INTERNET], "1");
	strcpy(cfg[CFG_SYS_WG_ADDR], wg);
	strcpy(cfg[CFG_SYS_OPMODE], "3");
	test_wan_ip = wan;
	test_dns = test_dns2 = 0;
}

/* the table holds exactly these rules, in any order */
static void nat_is(const char *const *want, int n)
{
	int i, j;

	assert(nnat == n);
	for (i = 0; i < n; i++) {
		for (j = 0; j < nnat && strcmp(nat[j], want[i]); j++) ;
		assert(j < nnat);
	}
}

/* The translation of the NAT networks of a bridge setup in the order the device starts: the
 * Wi-Fi first, wg0 after it; then a Wi-Fi restart and a NAT_flush (a lost LAN lease) */
static void nat_start_order(void)
{
	static const char *const want[] = {
		"map wg0 fromif ra1 0/0 -> 0/32 portmap tcp/udp 10000:13499 mssclamp 1380\n",
		"map wg0 fromif ra1 0/0 -> 0/32 icmpidmap icmp 45000:46399\n",
		"map br0 fromif ra1 0/0 -> 0/32 portmap tcp/udp 10000:13499\n",
		"map br0 fromif ra1 0/0 -> 0/32 icmpidmap icmp 45000:46399\n",
		"map br0 fromif ra2 0/0 -> 0/32 portmap tcp/udp 13500:16999\n",
		"map br0 fromif ra2 0/0 -> 0/32 icmpidmap icmp 46400:47799\n",
		"map wg0 fromif eth1 0/0 -> 0/32 portmap tcp/udp 17000:20499 mssclamp 1380\n",
		"map wg0 fromif eth1 0/0 -> 0/32 icmpidmap icmp 47800:49199\n",
		"map br0 fromif eth1 0/0 -> 0/32 portmap tcp/udp 17000:20499\n",
		"map br0 fromif eth1 0/0 -> 0/32 icmpidmap icmp 47800:49199\n",
	};
	static const char *const alone[] = {	/* network 3 alone, then network 2 alone */
		"map br0 fromif ra2 0/0 -> 0/32 portmap tcp/udp 10000:13499\n",
		"map br0 fromif ra2 0/0 -> 0/32 icmpidmap icmp 45000:46399\n",
	};
	int i;

	memset(cfg, 0, sizeof cfg);
	strcpy(cfg[CFG_SYS_OPMODE], "3");
	strcpy(cfg[CFG_WLN_BssidNum], "3");
	strcpy(cfg[CFG_SYS_NET2_IP], "10.0.2.1/24");
	strcpy(cfg[CFG_SYS_NET2_VIA], "wg");
	strcpy(cfg[CFG_SYS_NET3_IP], "10.0.3.1/24");
	nnat = nat_refused = nat_deleted = 0;
	net_extra_nat_forget();
	/* nothing before the Wi-Fi is up */
	wifi_ready = 0;
	net_extra_nat_restore();
	assert(nnat == 0);
	/* start-up: no wg0, so no rule names it */
	no_wg0 = 1;
	net_extra_apply();
	assert(nnat == 4);
	for (i = 0; i < nnat; i++) assert(!strncmp(nat[i], "map br0 ", 8));
	/* wg0 appears */
	no_wg0 = 0;
	net_extra_nat_restore();
	nat_is(want, 6);
	/* a Wi-Fi restart */
	net_extra_apply();
	nat_is(want, 6);
	/* NAT_flush: every rule gone */
	nnat = 0;
	net_extra_nat_forget();
	net_extra_nat_restore();
	nat_is(want, 6);
	/* the rules in use are never taken away and put back, and none is added twice */
	assert(!nat_refused && !nat_deleted);
	/* the Ethernet port in network 2, through the tunnel too */
	strcpy(cfg[CFG_SYS_ETH_NET], "2");
	strcpy(cfg[CFG_WLN_ApCliEnable], "1");
	net_extra_apply();
	nat_is(want, 10);
	cfg[CFG_SYS_ETH_NET][0] = 0;
	net_extra_apply();
	nat_is(want, 6);
	/* a Wi-Fi restart with other networks: their rules change with them */
	cfg[CFG_SYS_NET2_IP][0] = 0;
	net_extra_apply();
	nat_is(alone, 2);
	strcpy(cfg[CFG_SYS_NET2_IP], "10.0.2.1/24");
	net_extra_apply();
	nat_is(want, 6);
	assert(!nat_refused);
	/* the router modes translate towards the WAN (ipfilter/natcmd.c) */
	strcpy(cfg[CFG_SYS_OPMODE], "2");
	nnat = 0;
	net_extra_nat_forget();
	net_extra_nat_restore();
	assert(nnat == 0);
	strcpy(cfg[CFG_SYS_OPMODE], "3");
}

/* DNS servers of a NAT network (SYS_NETn_DNS): parsing, which of them the clients can use,
 * what DHCP hands out, and the exact rules: port 53 to those addresses and nothing else */
#define DNS_RULE(ifn, a) "pass in quick on " ifn " proto tcp/udp from any to " a "/32 port = 53\n"
static char base_rules[512][160];
static int nbase;
static void rules_base(void)
{
	load();
	memcpy(base_rules, rules, sizeof rules);
	nbase = nrules;
}
/* the rules are the base ones with the line gone (or 0) replaced by the lines of add */
static void rules_are(const char *gone, const char *const *add, int nadd)
{
	int i, j = 0, k;

	load();
	for (i = 0; i < nbase; i++) {
		if (gone && !strcmp(base_rules[i], gone)) {
			for (k = 0; k < nadd; k++) assert(j < nrules && !strcmp(rules[j++], add[k]));
			continue;
		}
		assert(j < nrules && !strcmp(rules[j++], base_rules[i]));
	}
	assert(j == nrules);
}
static void set_dns(const char *list)
{
	strcpy(cfg[CFG_SYS_NET2_DNS], list);
	memset(handed, 0, sizeof handed);
	net_extra_apply();
}
static void default_dns(void)
{
	assert(!handed[1][0] && !handed[1][1]);
	rules_are(0, 0, 0);
}
static void custom_dns(void)
{
	static const char *const bad[] = { "", "9.9.9.9,", ",9.9.9.9", "9.9.9.9, 1.1.1.1", "1.1.1.1,2.2.2.2,3.3.3.3", "9.9.9.9;1.1.1.1",
		"0.1.2.3", "127.0.0.1", "224.0.0.1", "255.255.255.255", "169.254.1.1", "09.9.9.9", "9.9.9", "dns", "1.1.1.1111111111111" };
	const char *const up = DNS_RULE("ra1", "192.168.1.1");
	const char *const one[] = { DNS_RULE("ra1", "192.168.1.53") };
	const char *const two[] = { DNS_RULE("ra1", "9.9.9.9"), DNS_RULE("ra1", "149.112.112.112") };
	const char *const pub[] = { DNS_RULE("ra1", "9.9.9.9") };
	const char *const tun[] = { DNS_RULE("ra1", "10.8.0.1") };
	const char *const net3[] = { DNS_RULE("ra1", "10.0.3.53") };
	unsigned long a[NET_DNS_MAX];
	unsigned i;

	for (i = 0; i < sizeof bad / sizeof bad[0]; i++) assert(net_extra_dns_parse(bad[i], a) == -1);
	assert(net_extra_dns_parse("223.255.255.255", a) == 1 && a[0] == inet_addr("223.255.255.255"));
	assert(net_extra_dns_parse("9.9.9.9,149.112.112.112", a) == 2 && a[1] == inet_addr("149.112.112.112"));

	memset(cfg, 0, sizeof cfg);
	test_rescue = 0;
	no_rescue = 0;
	strcpy(cfg[CFG_SYS_OPMODE], "3");
	strcpy(cfg[CFG_WLN_BssidNum], "3");
	strcpy(cfg[CFG_SYS_NET2_IP], "10.0.2.1/24");
	strcpy(cfg[CFG_SYS_NET3_IP], "10.0.3.1/24");
	strcpy(cfg[CFG_SYS_WG_ADDR], "10.8.0.30/24");
	SYS_lan_ip = inet_addr("192.168.1.50");
	SYS_lan_mask = inet_addr("255.255.255.0");
	test_dns = inet_addr("192.168.1.1");
	test_dns2 = 0;

	/* a private server in the main router's network: instead of the upstream one, port 53 only */
	rules_base();
	assert(find(up) >= 0);
	set_dns("192.168.1.53");
	assert(handed[1][0] == inet_addr("192.168.1.53") && !handed[1][1] && !handed[2][0]);
	rules_are(up, one, 1);
	assert(passes("ra1", "192.168.1.53", 53) && !passes("ra1", "192.168.1.53", 80) && !passes("ra1", "192.168.1.1", 53) && !passes("ra1", "192.168.1.54", 53));
	assert(find(one[0]) < find("block in quick on ra1 from any to 192.168.0.0/16\n") && find(one[0]) < find("block in quick on ra1 from any to 192.168.1.0/24\n"));
	assert(find(DNS_RULE("ra2", "192.168.1.1")) >= 0 && find(DNS_RULE("ra2", "192.168.1.53")) < 0);
	set_dns("9.9.9.9,149.112.112.112");
	assert(handed[1][0] == inet_addr("9.9.9.9") && handed[1][1] == inet_addr("149.112.112.112"));
	rules_are(up, two, 2);
	set_dns("9.9.9.9,9.9.9.9");
	assert(handed[1][0] == inet_addr("9.9.9.9") && !handed[1][1]);
	rules_are(up, pub, 1);
	/* not usable, or not a list: as if empty */
	{
		static const char *const unusable[] = { "junk", "10.0.2.1", "10.0.3.1", "192.168.1.50", "10.8.0.30", "192.168.11.1",
			"10.0.2.0", "10.0.2.255", "10.8.0.1" };
		for (i = 0; i < sizeof unusable / sizeof unusable[0]; i++) {
			set_dns(unusable[i]);
			default_dns();
		}
		/* one of the two usable: that one alone */
		set_dns("10.0.2.1,9.9.9.9");
		assert(handed[1][0] == inet_addr("9.9.9.9") && !handed[1][1]);
		rules_are(up, pub, 1);
	}
	/* in the network itself: the same link, no rule; not with isolated clients */
	set_dns("10.0.2.53");
	assert(handed[1][0] == inet_addr("10.0.2.53"));
	rules_are(up, 0, 0);
	strcpy(cfg[CFG_WLN_NoForwarding], "0;1;0");
	cfg[CFG_SYS_NET2_DNS][0] = 0;
	rules_base();
	set_dns("10.0.2.53");
	default_dns();
	cfg[CFG_WLN_NoForwarding][0] = 0;
	/* another NAT network: port 53 only, May reach or not */
	cfg[CFG_SYS_NET2_DNS][0] = 0;
	rules_base();
	set_dns("10.0.3.53");
	rules_are(up, net3, 1);
	assert(passes("ra1", "10.0.3.53", 53) && !passes("ra1", "10.0.3.53", 80));
	/* the WireGuard network, only when it may be reached */
	strcpy(cfg[CFG_SYS_NET2_REACH], "wg");
	cfg[CFG_SYS_NET2_DNS][0] = 0;
	rules_base();
	set_dns("10.8.0.1");
	assert(handed[1][0] == inet_addr("10.8.0.1"));
	rules_are(up, tun, 1);
	cfg[CFG_SYS_NET2_REACH][0] = 0;

	/* through WireGuard: the network's server takes the place of SYS_WG_DNS and must be in the tunnel */
	strcpy(cfg[CFG_SYS_NET2_VIA], "wg");
	cfg[CFG_SYS_NET2_DNS][0] = 0;
	rules_base();
	assert(find(up) < 0 && find("pass in quick on ra1 to wg0 from any to any\n") >= 0);
	set_dns("");
	assert(handed[1][0] == inet_addr("1.1.1.1") && !handed[1][1]);
	strcpy(cfg[CFG_SYS_WG_DNS], "8.8.4.4");
	set_dns("");
	assert(handed[1][0] == inet_addr("8.8.4.4"));
	set_dns("9.9.9.9");
	assert(handed[1][0] == inet_addr("9.9.9.9") && !handed[1][1]);
	load();
	assert(find(pub[0]) == find("pass out quick on ra1 from any to any keep state\n") + 1 && nrules == nbase + 1);
	set_dns("10.8.0.1");	/* the server's own resolver: its range is closed, port 53 passes */
	assert(handed[1][0] == inet_addr("10.8.0.1"));
	load();
	assert(passes("ra1", "10.8.0.1", 53));
	assert(find(tun[0]) < find("block in quick on ra1 from any to 10.8.0.0/24\n"));
	{
		static const char *const outside[] = { "192.168.1.1", "192.168.1.53", "10.0.3.53" };
		for (i = 0; i < 3; i++) {
			set_dns(outside[i]);
			assert(handed[1][0] == inet_addr("8.8.4.4"));
			rules_are(0, 0, 0);
		}
		strcpy(cfg[CFG_SYS_NET2_REACH], "lan");	/* even where the network may go: it would leave outside */
		set_dns("192.168.1.53");
		assert(handed[1][0] == inet_addr("8.8.4.4"));
		cfg[CFG_SYS_NET2_REACH][0] = 0;
	}
	/* a static route has its own way, unless it goes through the tunnel */
	test_route.on = 1;
	test_route.dst = inet_addr("172.20.0.0");
	test_route.mask = inet_addr("255.255.0.0");
	test_route.gw = inet_addr("192.168.1.2");
	set_dns("172.20.0.53");
	assert(handed[1][0] == inet_addr("8.8.4.4"));
	test_route.gw = inet_addr("10.8.0.1");
	set_dns("172.20.0.53");
	assert(handed[1][0] == inet_addr("172.20.0.53"));
	test_route.gw = inet_addr("192.168.1.2");
	test_route.on = 0;
	set_dns("172.20.0.53");
	assert(handed[1][0] == inet_addr("172.20.0.53"));
	memset(&test_route, 0, sizeof test_route);
	cfg[CFG_SYS_NET2_VIA][0] = cfg[CFG_SYS_WG_DNS][0] = 0;

	/* no Internet: only a server where May reach lets the clients go, and no rule of its own */
	strcpy(cfg[CFG_SYS_NET2_INTERNET], "0");
	cfg[CFG_SYS_NET2_DNS][0] = 0;
	rules_base();
	set_dns("9.9.9.9");
	default_dns();
	set_dns("192.168.1.53");
	default_dns();
	strcpy(cfg[CFG_SYS_NET2_REACH], "lan");
	cfg[CFG_SYS_NET2_DNS][0] = 0;
	rules_base();
	set_dns("192.168.1.53");
	assert(handed[1][0] == inet_addr("192.168.1.53"));
	rules_are(0, 0, 0);
	assert(passes("ra1", "192.168.1.53", 53) && !passes("ra1", "9.9.9.9", 53));
	cfg[CFG_SYS_NET2_REACH][0] = cfg[CFG_SYS_NET2_INTERNET][0] = 0;

	/* the Ethernet port of the network gets the same rule */
	strcpy(cfg[CFG_SYS_ETH_NET], "2");
	strcpy(cfg[CFG_WLN_ApCliEnable], "1");
	set_dns("192.168.1.53");
	load();
	assert(find(DNS_RULE("eth1", "192.168.1.53")) >= 0 && find(DNS_RULE("eth1", "192.168.1.1")) < 0);
	cfg[CFG_SYS_ETH_NET][0] = cfg[CFG_WLN_ApCliEnable][0] = 0;

	/* router mode: the network on the Internet side is outside the tunnel too */
	strcpy(cfg[CFG_SYS_OPMODE], "2");
	test_wan_up = CONNECTED;
	test_wan_ip = inet_addr("192.168.50.2");
	test_wan_mask = inet_addr("255.255.255.0");
	strcpy(cfg[CFG_SYS_NET2_VIA], "wg");
	set_dns("192.168.50.1");
	assert(handed[1][0] == inet_addr("1.1.1.1"));
	set_dns("192.168.50.2");
	assert(handed[1][0] == inet_addr("1.1.1.1"));
	cfg[CFG_SYS_NET2_VIA][0] = 0;
	set_dns("192.168.50.1");
	assert(handed[1][0] == inet_addr("192.168.50.1"));
	test_wan_up = 0;
	test_wan_ip = test_wan_mask = 0;
	memset(cfg, 0, sizeof cfg);
	test_dns = 0;
	puts("PASS: DNS per NAT network: parsing, usable servers, DHCP precedence, port 53 rules exactly, none outside the tunnel");
}

/* next hop of a packet for dst received on rcvif */
static u_long hop_dst(struct ifnet *rcvif, const char *dst)
{
	static struct ip ip;
	struct mbuf m;

	ip.ip_dst.s_addr = inet_addr(dst);
	m.m_pkthdr.rcvif = rcvif;
	m.m_data = (char *)&ip;
	return ip_policy_nexthop ? ip_policy_nexthop(&m) : 0;
}

/* where a packet from interface ifn goes: 0 as the routing table says */
static u_long hop(const char *ifn)
{
	int i;

	/* the interface names policy_setup was given are gone: find its pointer by name */
	for (i = 0; i < NET_EXTRA_MAX; i++)
		if (wg_src_ifp[i] && !strcmp((const char *)wg_src_ifp[i], ifn))
			return hop_dst(wg_src_ifp[i], "8.8.8.8");
	return 0;
}

/* A network sent through WireGuard never leaves by the main router: without a usable tunnel
 * its packets get a next hop that only the default route matches, which ip_input.c drops */
static void policy_drop(void)
{
	static char names[2][8] = { "ra1", "ra2" };
	char ifs[2][8];
	const u_long server = inet_addr("10.8.0.1"), nowhere = htonl(1);
	static const struct { const char *en, *addr; int no_wg0; } bad[] = {
		{ "1", "", 0 },			/* no tunnel address */
		{ "1", "10.8.0.0/24", 0 },	/* the network address of its prefix */
		{ "1", "10.8.0.30/33", 0 },
		{ "1", "not an address", 0 },
		{ "0", "10.8.0.30/24", 0 },	/* WireGuard off */
		{ "", "10.8.0.30/24", 0 },
		{ "1", "10.8.0.30/24", 1 },	/* wg0 missing */
	};
	int i;

	memcpy(ifs, names, sizeof ifs);
	strcpy(cfg[CFG_SYS_OPMODE], "2");
	strcpy(cfg[CFG_SYS_ETH_NET], "");
	strcpy(cfg[CFG_WLN_BssidNum], "3");
	strcpy(cfg[CFG_SYS_NET2_IP], "10.0.2.1/24");
	strcpy(cfg[CFG_SYS_NET3_IP], "10.0.3.1/24");
	strcpy(cfg[CFG_SYS_NET2_VIA], "wg");
	strcpy(cfg[CFG_SYS_NET3_VIA], "");
	strcpy(cfg[CFG_SYS_WG_EN], "1");
	strcpy(cfg[CFG_SYS_WG_ADDR], "10.8.0.30/24");
	no_wg0 = 0;
	policy_setup(ifs, 2);
	assert(hop("ra1") == server && hop("ra2") == 0);
	for (i = 0; i < (int)(sizeof bad / sizeof *bad); i++) {
		policy_setup(ifs, 2);
		strcpy(cfg[CFG_SYS_WG_EN], bad[i].en);
		strcpy(cfg[CFG_SYS_WG_ADDR], bad[i].addr);
		no_wg0 = bad[i].no_wg0;
		policy_setup(ifs, 2);
		assert(hop("ra1") == nowhere && hop("ra2") == 0);
		/* and no fast path: it would follow the route cached in the session */
		assert(ip_fastpath_noif[0] && !strcmp((const char *)ip_fastpath_noif[0], "ra1"));
	}
	/* wg0 appears after the Wi-Fi (net_extra_nat_restore, from wg/wg_ecos.c), in the
	 * router modes too */
	wifi_ready = 1;
	strcpy(cfg[CFG_SYS_WG_EN], "1");
	strcpy(cfg[CFG_SYS_WG_ADDR], "10.8.0.30/24");
	no_wg0 = 0;
	net_extra_nat_restore();
	assert(hop("ra1") == server);
	/* no network through the tunnel: the hook stays off, also without a tunnel */
	strcpy(cfg[CFG_SYS_NET2_VIA], "");
	strcpy(cfg[CFG_SYS_WG_EN], "0");
	net_extra_nat_restore();
	assert(!ip_policy_nexthop && !ip_fastpath_noif[0]);
	puts("PASS networks through WireGuard have no Internet without a usable tunnel");
}

/* The tunnel address as configuration files write it: /32 and /31 name no network, and the /24
 * around the address stands for it. Last octets 0, 1, 3 and 255. */
static void tunnel_prefixes(void)
{
	static const struct { const char *s; int kind; const char *ip, *mask; } t[] = {
		{ "10.8.0.0/32", 1, "10.8.0.0", "255.255.255.0" }, { "10.8.0.1/32", 1, "10.8.0.1", "255.255.255.0" },
		{ "10.8.0.3/32", 1, "10.8.0.3", "255.255.255.0" }, { "10.8.0.255/32", 1, "10.8.0.255", "255.255.255.0" },
		{ "10.8.0.0/31", 1, "10.8.0.0", "255.255.255.0" }, { "10.8.0.1/31", 1, "10.8.0.1", "255.255.255.0" },
		{ "10.8.0.3/31", 1, "10.8.0.3", "255.255.255.0" }, { "10.8.0.255/31", 1, "10.8.0.255", "255.255.255.0" },
		{ "10.8.0.1/30", 0, "10.8.0.1", "255.255.255.252" }, { "10.8.0.1/24", 0, "10.8.0.1", "255.255.255.0" },
		{ "10.8.0.3/24", 0, "10.8.0.3", "255.255.255.0" },
		{ "10.8.0.0/30", -1, 0, 0 }, { "10.8.0.3/30", -1, 0, 0 }, { "10.8.0.255/30", -1, 0, 0 },
		{ "10.8.0.0/24", -1, 0, 0 }, { "10.8.0.255/24", -1, 0, 0 },
		{ "10.8.0.1", -1, 0, 0 }, { "10.8.0.1/33", -1, 0, 0 }, { "10.8.0.1/320", -1, 0, 0 },
		{ "10.8.0.256/32", -1, 0, 0 }, { "10.8.0/32", -1, 0, 0 }, { "", -1, 0, 0 },
	};
	static char names[2][8] = { "ra1", "ra2" };
	char ifs[2][8], saved_wg[64];
	struct ifnet *other = (struct ifnet *)"br0";	/* any interface that is not a source */
	const u_long nowhere = htonl(1);
	unsigned long ip, mask, sip = SYS_lan_ip, smask = SYS_lan_mask;
	int i, k;

	for (i = 0; i < (int)(sizeof t / sizeof *t); i++) {
		ip = mask = 0;
		assert(net_extra_wg_parse(t[i].s, &ip, &mask) == t[i].kind);
		if (t[i].kind >= 0)
			assert(ip == inet_addr(t[i].ip) && mask == inet_addr(t[i].mask));
		/* a NAT network still needs a prefix up to /30 */
		if (t[i].kind == 1) assert(net_extra_parse(t[i].s, &ip, &mask));
	}

	memcpy(ifs, names, sizeof ifs);
	strcpy(saved_wg, cfg[CFG_SYS_WG_ADDR]);
	strcpy(cfg[CFG_SYS_OPMODE], "2");
	strcpy(cfg[CFG_SYS_ETH_NET], "");
	strcpy(cfg[CFG_WLN_BssidNum], "3");
	strcpy(cfg[CFG_SYS_NET2_IP], "10.0.2.1/24");
	strcpy(cfg[CFG_SYS_NET3_IP], "10.0.3.1/24");
	strcpy(cfg[CFG_SYS_NET2_VIA], "wg");
	strcpy(cfg[CFG_SYS_NET3_VIA], "");
	strcpy(cfg[CFG_SYS_WG_EN], "1");
	no_wg0 = 0;
	for (k = 0; k < 2; k++) {
		static const char *const octet[] = { "0", "1", "3", "255" };

		for (i = 0; i < 4; i++) {
			char own[20], addr[24];

			snprintf(own, sizeof own, "10.8.0.%s", octet[i]);
			snprintf(addr, sizeof addr, "%s/%d", own, k ? 31 : 32);
			strcpy(cfg[CFG_SYS_WG_ADDR], addr);
			policy_setup(ifs, 2);
			/* the network through the tunnel: next hop on wg0's only route, its own address */
			assert(hop("ra1") == inet_addr(own));
			/* replies of the connections forwarded from the tunnel, from any other
			 * interface, and nothing outside the /24 */
			assert(hop_dst(other, "10.8.0.2") == inet_addr(own) && hop_dst(other, "10.8.0.200") == inet_addr(own));
			assert(hop_dst(other, "10.8.1.2") == 0 && hop_dst(other, "8.8.8.8") == 0);
		}
	}
	/* also without a network through the tunnel (port forwarding), but then nothing else */
	strcpy(cfg[CFG_SYS_NET2_VIA], "");
	strcpy(cfg[CFG_SYS_WG_ADDR], "10.8.0.30/32");
	policy_setup(ifs, 2);
	assert(hop_dst(other, "10.8.0.2") == inet_addr("10.8.0.30") && !ip_fastpath_noif[0]);
	/* tunnel off or wg0 missing: nothing is sent towards it */
	strcpy(cfg[CFG_SYS_WG_EN], "0");
	policy_setup(ifs, 2);
	assert(!ip_policy_nexthop);
	strcpy(cfg[CFG_SYS_WG_EN], "1");
	no_wg0 = 1;
	policy_setup(ifs, 2);
	assert(!ip_policy_nexthop);
	no_wg0 = 0;
	/* /30 and /24: wg0 has the route, the next hop is the server's usual address as before */
	strcpy(cfg[CFG_SYS_NET2_VIA], "wg");
	for (k = 0; k < 2; k++) {
		strcpy(cfg[CFG_SYS_WG_ADDR], k ? "10.8.0.1/24" : "10.8.0.1/30");
		policy_setup(ifs, 2);
		assert(hop("ra1") == inet_addr("10.8.0.2") && hop_dst(other, "10.8.0.2") == 0);
		strcpy(cfg[CFG_SYS_WG_ADDR], k ? "10.8.0.3/24" : "10.8.0.2/30");
		policy_setup(ifs, 2);
		assert(hop("ra1") == inet_addr("10.8.0.1") && hop_dst(other, "10.8.0.1") == 0);
		strcpy(cfg[CFG_SYS_WG_ADDR], k ? "10.8.0.255/24" : "10.8.0.3/30");
		policy_setup(ifs, 2);
		assert(hop("ra1") == nowhere);
	}

	/* the rules: with /32 as with /24, "May reach: WireGuard" means the /24 */
	strcpy(cfg[CFG_SYS_WG_ADDR], "10.8.0.30/32");
	strcpy(cfg[CFG_SYS_NET2_INTERNET], "1");
	cfg[CFG_SYS_NET2_REACH][0] = cfg[CFG_SYS_NET2_VIA][0] = cfg[CFG_WLN_NoForwarding][0] = 0;
	SYS_lan_ip = inet_addr("192.168.1.5");
	SYS_lan_mask = inet_addr("255.255.255.0");
	load();
	assert(!passes("ra1", "10.8.0.1", 80) && !passes("ra1", "10.8.0.30", 80) && passes("ra1", "10.8.1.1", 80) == 0);
	strcpy(cfg[CFG_SYS_NET2_REACH], "wg");
	load();
	assert(passes("ra1", "10.8.0.1", 80) && !passes("ra1", "10.8.0.30", 80));
	/* through the tunnel, without reaching WireGuard: its DNS server inside the tunnel
	 * network still answers, port 53 only */
	cfg[CFG_SYS_NET2_REACH][0] = 0;
	strcpy(cfg[CFG_SYS_NET2_VIA], "wg");
	strcpy(cfg[CFG_SYS_WG_DNS], "10.8.0.1");
	load();
	assert(passes("ra1", "10.8.0.1", 53) && !passes("ra1", "10.8.0.1", 80) && !passes("ra1", "10.8.0.2", 53));
	/* one outside it needs no rule of its own */
	strcpy(cfg[CFG_SYS_WG_DNS], "9.9.9.9");
	load();
	assert(find("pass in quick on ra1 proto tcp/udp from any to 9.9.9.9/32 port = 53\n") < 0);
	cfg[CFG_SYS_WG_DNS][0] = cfg[CFG_SYS_NET2_VIA][0] = 0;
	/* a local network inside that /24 keeps its own rules: only the address is left */
	SYS_lan_ip = inet_addr("10.8.0.5");
	strcpy(cfg[CFG_SYS_NET2_REACH], "lan");
	load();
	assert(passes("ra1", "10.8.0.9", 80));
	strcpy(cfg[CFG_SYS_NET2_REACH], "wg");
	load();
	assert(!passes("ra1", "10.8.0.9", 80) && passes("ra1", "10.8.0.30", 80) == 0);
	assert(net_extra_wg_net(&ip, &mask) == 1 && mask == inet_addr("255.255.255.255") && ip == inet_addr("10.8.0.30"));
	SYS_lan_ip = inet_addr("192.168.1.5");
	strcpy(cfg[CFG_SYS_WG_ADDR], "10.0.3.200/32");	/* inside NAT network 3 */
	assert(net_extra_wg_net(&ip, &mask) == 1 && mask == inet_addr("255.255.255.255"));
	strcpy(cfg[CFG_SYS_WG_ADDR], "10.8.0.30/32");
	assert(net_extra_wg_net(&ip, &mask) == 1 && mask == inet_addr("255.255.255.0"));
	/* WireGuard off: the /24 is not claimed; a written prefix stays */
	strcpy(cfg[CFG_SYS_WG_EN], "0");
	assert(net_extra_wg_net(&ip, &mask) == 1 && mask == inet_addr("255.255.255.255"));
	strcpy(cfg[CFG_SYS_WG_ADDR], "10.8.0.30/24");
	assert(net_extra_wg_net(&ip, &mask) == 0 && mask == inet_addr("255.255.255.0"));
	strcpy(cfg[CFG_SYS_WG_ADDR], "10.8.0.0/24");
	assert(net_extra_wg_net(&ip, &mask) == -1 && !ip && !mask);

	SYS_lan_ip = sip; SYS_lan_mask = smask;
	strcpy(cfg[CFG_SYS_WG_ADDR], saved_wg);
	cfg[CFG_SYS_NET2_REACH][0] = cfg[CFG_SYS_NET2_VIA][0] = cfg[CFG_SYS_WG_EN][0] = 0;
	ip_policy_nexthop = NULL;
	puts("PASS tunnel address /32 and /31: routed networks, replies to the VPN, rules and DNS as with a /24");
}

/* The DHCP servers are running when the address of the LAN changes: their DNS choice follows,
 * with the rules (rescue address, then the lease; other network upstream; lease lost) */
static void lan_dns(void)
{
	const unsigned long own = inet_addr("192.168.1.53"), tun = inet_addr("10.8.0.1");

	memset(cfg, 0, sizeof cfg);
	test_rescue = 0;
	no_rescue = 0;
	strcpy(cfg[CFG_SYS_OPMODE], "3");
	strcpy(cfg[CFG_WLN_BssidNum], "3");
	strcpy(cfg[CFG_SYS_NET2_IP], "10.0.2.1/24");	/* own server in the main router's network */
	strcpy(cfg[CFG_SYS_NET2_DNS], "192.168.1.53");
	strcpy(cfg[CFG_SYS_NET2_INTERNET], "0");
	strcpy(cfg[CFG_SYS_NET2_REACH], "lan");
	strcpy(cfg[CFG_SYS_NET3_IP], "10.0.3.1/24");	/* through WireGuard, own server in the tunnel */
	strcpy(cfg[CFG_SYS_NET3_VIA], "wg");
	strcpy(cfg[CFG_SYS_NET3_DNS], "10.8.0.1");
	strcpy(cfg[CFG_SYS_WG_ADDR], "10.8.0.30/24");
	test_dns = test_dns2 = 0;

	/* Wi-Fi start: the rescue address, no lease yet */
	test_rescue = 1;
	SYS_lan_ip = inet_addr("192.168.11.1");
	SYS_lan_mask = inet_addr("255.255.255.0");
	memset(handed, 0, sizeof handed);
	net_extra_apply();
	assert(!handed[1][0] && handed[2][0] == tun);
	reloads = 0;

	/* the lease */
	test_rescue = 0;
	SYS_lan_ip = inet_addr("192.168.1.50");
	net_extra_lan_changed();
	assert(reloads == 1 && handed[1][0] == own && !handed[1][1] && handed[2][0] == tun && passes("ra1", "192.168.1.53", 53));

	/* another network upstream: the server is not there any more */
	SYS_lan_ip = inet_addr("172.20.0.5");
	net_extra_lan_changed();
	assert(!handed[1][0] && handed[2][0] == tun && !passes("ra1", "192.168.1.53", 53));

	/* and one with the tunnel's addresses: the server in the tunnel cannot be used */
	SYS_lan_ip = inet_addr("10.8.0.5");
	net_extra_lan_changed();
	assert(handed[2][0] == inet_addr("1.1.1.1"));

	SYS_lan_ip = inet_addr("192.168.1.50");
	net_extra_lan_changed();
	assert(handed[1][0] == own && handed[2][0] == tun);

	/* lease lost: the rescue address again */
	test_rescue = 1;
	SYS_lan_ip = inet_addr("192.168.11.1");
	net_extra_lan_changed();
	assert(!handed[1][0] && handed[2][0] == tun && !passes("ra1", "192.168.1.53", 53) && reloads == 5);

	/* lease lost and no rescue address (SYS_RESCUE_WAIT "off"): no address at all */
	test_rescue = 0;
	no_rescue = 1;
	SYS_lan_ip = SYS_lan_mask = 0;
	net_extra_lan_changed();
	assert(!handed[1][0] && handed[2][0] == tun && !passes("ra1", "192.168.1.53", 53));
	no_rescue = 0;

	/* no own servers: SYS_WG_DNS, unless the clients could not use it */
	SYS_lan_ip = inet_addr("192.168.1.50");
	SYS_lan_mask = inet_addr("255.255.255.0");
	cfg[CFG_SYS_NET3_DNS][0] = 0;
	strcpy(cfg[CFG_SYS_WG_DNS], "192.168.1.1");	/* the main router's network: the rules refuse it */
	net_extra_lan_changed();
	assert(handed[2][0] == inet_addr("1.1.1.1") && !handed[2][1]);
	assert(!passes("ra2", "192.168.1.1", 53) && passes("ra2", "1.1.1.1", 53));
	strcpy(cfg[CFG_SYS_WG_DNS], "10.0.2.9");	/* another NAT network: outside the tunnel */
	net_extra_lan_changed();
	assert(handed[2][0] == inet_addr("1.1.1.1"));
	strcpy(cfg[CFG_SYS_WG_DNS], "10.8.0.1");	/* in the tunnel network */
	net_extra_lan_changed();
	assert(handed[2][0] == tun && passes("ra2", "10.8.0.1", 53));
	strcpy(cfg[CFG_SYS_WG_DNS], "9.9.9.9");
	net_extra_lan_changed();
	assert(handed[2][0] == inet_addr("9.9.9.9"));
	cfg[CFG_SYS_WG_DNS][0] = 0;
	strcpy(cfg[CFG_SYS_NET3_DNS], "10.8.0.1");

	/* router mode, the uplink is the WAN (wan_start.c calls the refresh alone) */
	strcpy(cfg[CFG_SYS_OPMODE], "2");
	test_rescue = 0;
	SYS_lan_ip = inet_addr("192.168.5.1");
	test_wan_up = CONNECTED;
	test_wan_ip = inet_addr("192.168.60.2");
	test_wan_mask = inet_addr("255.255.255.0");
	strcpy(cfg[CFG_SYS_NET3_DNS], "192.168.60.1");
	net_extra_dns_refresh();
	assert(handed[2][0] == inet_addr("1.1.1.1"));	/* outside the tunnel */
	cfg[CFG_SYS_NET3_VIA][0] = 0;
	net_extra_dns_refresh();
	assert(handed[2][0] == inet_addr("192.168.60.1"));
	test_wan_up = 0;
	test_wan_ip = test_wan_mask = 0;
	memset(cfg, 0, sizeof cfg);
	puts("PASS: DNS of the running DHCP pools follows the LAN address: rescue, lease, new network, lease lost, WAN");
}

/* settings saved without a restart: only the changed groups, in order; the rules and the DNS again */
static void live_groups(void)
{
	int before;

	memset(cfg, 0, sizeof cfg);
	strcpy(cfg[CFG_SYS_OPMODE], "3");
	strcpy(cfg[CFG_WLN_BssidNum], "2");
	strcpy(cfg[CFG_SYS_NET2_IP], "10.0.2.1/24");
	wifi_ready = 1;
	applied[0] = 0; live_apply(0); assert(!applied[0]);
	memset(applied, 0, sizeof applied); live_apply(LIVE_WIFI); assert(!strcmp(applied, "w"));
	memset(applied, 0, sizeof applied); live_apply(LIVE_SCHED); assert(!strcmp(applied, "s"));
	before = reloads; rechecks = 0;
	memset(applied, 0, sizeof applied); live_apply(LIVE_NET); assert(!strcmp(applied, "n") && reloads == before + 1);
	/* with the firewall on the light state entries are checked again after the reload */
	strcpy(cfg[CFG_FW_EN], "1"); rechecks = 0; live_apply(LIVE_NET); assert(rechecks == 1 && !spl);
	memset(applied, 0, sizeof applied); live_apply(LIVE_NET | LIVE_SCHED | LIVE_WIFI); assert(!strcmp(applied, "wsn"));
	puts("PASS: settings applied without a restart: Wi-Fi, schedules, rules and DNS, in this order");
}

/* all 7 networks in NAT: the Ethernet port still gets the rules of its network */
static void eth_port_full(void)
{
	static const int ids[7] = { CFG_SYS_NET1_IP, CFG_SYS_NET2_IP, CFG_SYS_NET3_IP, CFG_SYS_NET4_IP, CFG_SYS_NET5_IP, CFG_SYS_NET6_IP, CFG_SYS_NET7_IP };
	char names[NET_EXTRA_MAX][8], text[96];
	int n, m;

	strcpy(cfg[CFG_SYS_OPMODE], "3"); /* network 1 is routed only here */
	strcpy(cfg[CFG_WLN_ApCliEnable], "1");
	strcpy(cfg[CFG_WLN_BssidNum], "7");
	for (n = 1; n <= NET_EXTRA_MAX; n++)
		snprintf(cfg[ids[n - 1]], sizeof cfg[0], "10.0.%d.1/24", n + 10);
	assert(net_extra_ifnames(names, NET_EXTRA_MAX) == NET_EXTRA_MAX);
	for (n = 2; n <= NET_EXTRA_MAX; n++) {
		snprintf(cfg[CFG_SYS_ETH_NET], sizeof cfg[0], "%d", n);
		load();
		assert(find("pass out quick on eth1 from any to any keep state\n") >= 0);
		for (m = 1; m <= NET_EXTRA_MAX; m++) {
			snprintf(text, sizeof text, "block in quick on eth1 from any to 10.0.%d.0/24\n", m + 10);
			if (m != n) assert(find(text) >= 0);
		}
	}
	cfg[CFG_SYS_ETH_NET][0] = 0;
	puts("PASS: Ethernet port isolation with all 7 networks in NAT");
}

int main(void)
{
	unsigned long ip, mask;
	char names[3][8];
	assert(!net_extra_parse("10.0.2.1/24", &ip, &mask) && ip == inet_addr("10.0.2.1") && mask == inet_addr("255.255.255.0"));
	assert(net_extra_parse("10.0.2.0/24", &ip, &mask) && net_extra_parse("10.0.2.255/24", &ip, &mask));
	assert(net_extra_parse("10.0.2.1", &ip, &mask) && net_extra_parse("10.0.2.1/31", &ip, &mask));

	primary_lan_ip_set.ip = inet_addr("10.0.1.1");
	primary_lan_ip_set.netmask = inet_addr("255.255.255.0");
	strcpy(cfg[CFG_WLN_BssidNum], "3");
	strcpy(cfg[CFG_SYS_NET2_IP], "10.0.2.1/24"); /* IoT: internet only */
	strcpy(cfg[CFG_SYS_NET2_INTERNET], "1");
	strcpy(cfg[CFG_SYS_NET3_IP], "10.0.3.1/24"); /* reaches IoT, no Internet */
	strcpy(cfg[CFG_SYS_NET3_REACH], "net2");
	strcpy(cfg[CFG_SYS_NET3_INTERNET], "0");
	strcpy(cfg[CFG_SYS_NET4_IP], "10.0.4.1/24"); /* inactive: BssidNum 3 */
	strcpy(cfg[CFG_SYS_WG_ADDR], "10.8.0.30/24");
	assert(net_extra_ifnames(names, 3) == 2 && !strcmp(names[0], "ra1") && !strcmp(names[1], "ra2"));

	net_extra_fw_rules(collect);
	assert(nrules == 0); /* not before the Wi-Fi is up */
	net_extra_fw_ready();
	test_dns = inet_addr("10.0.1.53"); /* upstream DNS inside the LAN range */
	assert(net_extra_dns() == test_dns);
	net_extra_fw_rules(collect);
	/* replies to connections others open into each network */
	assert(find("pass out quick on ra1 from any to any keep state\n") >= 0);
	/* IoT reaches neither the device, the LAN, the other network nor WireGuard */
	assert(find("block in quick on ra1 from any to 10.0.2.1/32\n") >= 0);
	assert(find("block in quick on ra1 from any to 10.0.1.1/32\n") >= 0);
	assert(find("block in quick on ra1 from any to 192.168.11.1/32\n") >= 0);
	assert(find("block in quick on ra1 from any to 10.8.0.30/32\n") >= 0);
	assert(find("block in quick on ra1 from any to 10.0.1.0/24\n") >= 0);
	assert(find("block in quick on ra1 from any to 10.0.3.0/24\n") >= 0);
	assert(find("block in quick on ra1 from any to 10.8.0.0/24\n") >= 0);
	assert(find("block in quick on ra1 all\n") < 0); /* Internet allowed */
	/* DNS of the upstream network: reachable on port 53 despite the LAN block (the pass comes first) */
	{
		int pass_dns = find("pass in quick on ra1 proto tcp/udp from any to 10.0.1.53/32 port = 53\n"), block_lan = find("block in quick on ra1 from any to 10.0.1.0/24\n");
		assert(pass_dns > find("pass out quick on ra1 from any to any keep state\n") && block_lan > pass_dns);
	}
	/* no Internet: no DNS pass */
	assert(find("pass in quick on ra2 proto tcp/udp from any to 10.0.1.53/32 port = 53\n") < 0);
	/* net3 reaches net2 and nothing else, no Internet */
	assert(find("block in quick on ra2 from any to 10.0.2.0/24\n") < 0);
	assert(find("pass in quick on ra2 from any to 10.0.2.0/24\n") >= 0);
	assert(find("block in quick on ra2 from any to 10.0.1.0/24\n") >= 0);
	assert(find("block in quick on ra2 all\n") > find("pass in quick on ra2 from any to 10.0.2.0/24\n"));
	/* the network 4 settings are ignored while its SSID is off */
	{ int i; for (i = 0; i < nrules; i++) assert(!strstr(rules[i], "ra3") && !strstr(rules[i], "10.0.4.")); }

	/* device access and lan in the list */
	nrules = 0;
	net_extra_fw_rules(collect);
	assert(nrules == 0); /* once per firewall generation */
	net_extra_fw_flushed();
	strcpy(cfg[CFG_SYS_NET2_REACH], "device,lan");
	net_extra_fw_rules(collect);
	assert(find("block in quick on ra1 from any to 10.0.2.1/32\n") < 0);
	assert(find("block in quick on ra1 from any to 10.0.1.0/24\n") < 0);
	assert(find("block in quick on ra1 from any to 10.0.3.0/24\n") >= 0);
	assert(find("block in quick on ra1 from any to 10.8.0.0/24\n") >= 0);
	/* "lan" must not match "lanx" */
	nrules = 0;
	net_extra_fw_flushed();
	strcpy(cfg[CFG_SYS_NET2_REACH], "lanx,wgx");
	net_extra_fw_rules(collect);
	assert(find("block in quick on ra1 from any to 10.0.1.0/24\n") >= 0 && find("block in quick on ra1 from any to 10.8.0.0/24\n") >= 0);
	/* Internet through the WireGuard tunnel: local rules first, then route-to wg0 */
	nrules = 0;
	net_extra_fw_flushed();
	strcpy(cfg[CFG_SYS_NET2_REACH], "lan");
	strcpy(cfg[CFG_SYS_NET2_VIA], "wg");
	strcpy(cfg[CFG_SYS_NET3_VIA], "wg"); /* no Internet: no route-to */
	net_extra_fw_rules(collect);
	assert(net_extra_via_wg(2) && net_extra_via_wg(3) && !net_extra_via_wg(4));
	{
		int pass_lan = find("pass in quick on ra1 from any to 10.0.1.0/24\n"), to_wg = find("pass in quick on ra1 to wg0 from any to any\n");
		int block_dev = find("block in quick on ra1 from any to 10.0.2.1/32\n"), block_n3 = find("block in quick on ra1 from any to 10.0.3.0/24\n");
		assert(pass_lan >= 0 && to_wg > pass_lan && block_dev >= 0 && block_dev < to_wg && block_n3 < to_wg);
	}
	assert(find("pass in quick on ra2 to wg0 from any to any\n") < 0);
	/* through WireGuard the DNS goes through the tunnel: no port 53 pass */
	assert(find("pass in quick on ra1 proto tcp/udp from any to 10.0.1.53/32 port = 53\n") < 0);
	/* DNS not known yet: no pass; known again: pass */
	{
		int k;
		test_dns = 0;
		strcpy(cfg[CFG_SYS_NET2_VIA], "");
		nrules = 0;
		net_extra_fw_flushed();
		net_extra_fw_rules(collect);
		assert(nrules > 0);
		for (k = 0; k < nrules; k++) assert(!strstr(rules[k], "port = 53"));
		test_dns = inet_addr("10.0.1.53");
		nrules = 0;
		net_extra_fw_flushed();
		net_extra_fw_rules(collect);
		assert(find("pass in quick on ra1 proto tcp/udp from any to 10.0.1.53/32 port = 53\n") >= 0);
		strcpy(cfg[CFG_SYS_NET2_VIA], "wg");
	}
	/* a second server gets the same port 53 pass and nothing else; a repeated or
	 * lone second one adds nothing */
	{
		int k, n53 = 0, one;
		strcpy(cfg[CFG_SYS_NET2_VIA], "");
		nrules = 0;
		net_extra_fw_flushed();
		net_extra_fw_rules(collect);
		one = nrules;
		for (k = 0; k < nrules; k++) n53 += !!strstr(rules[k], "port = 53\n");
		assert(n53 > 0);
		test_dns2 = test_dns;
		assert(!net_extra_dns2());
		nrules = 0;
		net_extra_fw_flushed();
		net_extra_fw_rules(collect);
		assert(nrules == one);
		test_dns2 = inet_addr("10.0.1.54");
		assert(net_extra_dns2() == test_dns2);
		nrules = 0;
		net_extra_fw_flushed();
		net_extra_fw_rules(collect);
		assert(nrules == one + n53);
		assert(find("pass in quick on ra1 proto tcp/udp from any to 10.0.1.54/32 port = 53\n") ==
		       find("pass in quick on ra1 proto tcp/udp from any to 10.0.1.53/32 port = 53\n") + 1);
		for (k = find("pass in quick on ra1 proto tcp/udp from any to 10.0.1.54/32 port = 53\n") - 1; k >= 0; k--)
			assert(strncmp(rules[k], "block in quick on ra1 ", 22));
		for (k = 0; k < nrules; k++) assert(!strstr(rules[k], "10.0.1.54") || strstr(rules[k], "port = 53\n"));
		{
			unsigned long first = test_dns;
			test_dns = 0;
			assert(!net_extra_dns2());
			test_dns = first;
		}
		test_dns2 = 0;
		strcpy(cfg[CFG_SYS_NET2_VIA], "wg");
	}
	/* LAN address not known yet (bridge-based LAN before its lease): no "/0" blocks */
	{
		unsigned long sip = SYS_lan_ip, smask = SYS_lan_mask;
		int k;
		SYS_lan_ip = 0; SYS_lan_mask = 0;
		nrules = 0;
		net_extra_fw_flushed();
		net_extra_fw_rules(collect);
		assert(nrules > 0);
		for (k = 0; k < nrules; k++) assert(!strstr(rules[k], "/0\n"));
		SYS_lan_ip = sip; SYS_lan_mask = smask;
	}
	/* the Ethernet port in routed network 2 (Wi-Fi uplink): same rules on eth1 */
	strcpy(cfg[CFG_SYS_OPMODE], "2"); strcpy(cfg[CFG_WLN_ApCliEnable], "1"); strcpy(cfg[CFG_SYS_ETH_NET], "2");
	assert(net_extra_eth_net() == 2);
	nrules = 0;
	net_extra_fw_flushed();
	net_extra_fw_rules(collect);
	assert(find("pass out quick on eth1 from any to any keep state\n") >= 0);
	/* the port is the same network: never blocked from its own range */
	assert(find("block in quick on eth1 from any to 10.0.2.0/24\n") < 0 && find("block in quick on ra1 from any to 10.0.2.0/24\n") < 0);
	assert(find("pass out quick on ra1 from any to any keep state\n") >= 0);
	strcpy(cfg[CFG_SYS_NET2_IP], ""); assert(net_extra_eth_net() == 0);   /* bridged network: no */
	strcpy(cfg[CFG_SYS_NET2_IP], "10.0.2.1/24");
	strcpy(cfg[CFG_SYS_OPMODE], "1"); assert(net_extra_eth_net() == 0);   /* cable uplink: the port is the WAN */
	strcpy(cfg[CFG_SYS_OPMODE], "2"); strcpy(cfg[CFG_SYS_ETH_NET], "");
	/* network 1 is routed only in bridge-based setups (opmode 3) */
	strcpy(cfg[CFG_SYS_NET1_IP], "10.0.9.1/24");
	strcpy(cfg[CFG_SYS_OPMODE], "2");
	assert(!net_extra_routed(1, 0, 0));
	strcpy(cfg[CFG_SYS_OPMODE], "3");
	assert(net_extra_routed(1, 0, 0) && net_extra_bridge_base());
	assert(net_extra_ifnames(names, 7) >= 1 && !strcmp(names[0], "ra0"));
	strcpy(cfg[CFG_SYS_NET1_IP], "");
	assert(!net_extra_routed(1, 0, 0));
	/* router mode: the WAN address is the device too */
	strcpy(cfg[CFG_SYS_OPMODE], "2");
	strcpy(cfg[CFG_SYS_NET2_REACH], "");
	test_wan_ip = inet_addr("203.0.113.7");
	nrules = 0; net_extra_fw_flushed(); net_extra_fw_rules(collect);
	assert(find("block in quick on ra1 from any to 203.0.113.7/32\n") >= 0);
	{ int i; for (i = 0; i < nrules; i++) assert(!strstr(rules[i], "203.0.113.7") || !strncmp(rules[i], "block", 5)); }
	/* remote management on: its port stays open, ahead of the block */
	strcpy(cfg[CFG_SYS_RM_EN], "1"); strcpy(cfg[CFG_SYS_RM_PORT], "8080");
	nrules = 0; net_extra_fw_flushed(); net_extra_fw_rules(collect);
	{
		int p = find("pass in quick on ra1 proto tcp from any to 203.0.113.7/32 port = 8080\n");
		assert(p >= 0 && find("block in quick on ra1 from any to 203.0.113.7/32\n") > p);
	}
	strcpy(cfg[CFG_SYS_RM_EN], "0");
	/* a network with "device" keeps the access */
	strcpy(cfg[CFG_SYS_NET2_REACH], "device");
	nrules = 0; net_extra_fw_flushed(); net_extra_fw_rules(collect);
	assert(find("block in quick on ra1 from any to 203.0.113.7/32\n") < 0);
	strcpy(cfg[CFG_SYS_NET2_REACH], "");
	/* no address yet, and repeater mode: no rule */
	test_wan_ip = 0xffffffffUL;
	nrules = 0; net_extra_fw_flushed(); net_extra_fw_rules(collect);
	{ int i; for (i = 0; i < nrules; i++) assert(!strstr(rules[i], "255.255.255.255")); }
	test_wan_ip = inet_addr("203.0.113.7");
	strcpy(cfg[CFG_SYS_OPMODE], "3");
	nrules = 0; net_extra_fw_flushed(); net_extra_fw_rules(collect);
	assert(nrules > 0);
	{ int i; for (i = 0; i < nrules; i++) assert(!strstr(rules[i], "203.0.113.7")); }
	/* NAT rules of a bridge setup: the network through WireGuard is also
	 * translated on the bridge, ping included */
	{
		char two[2][8] = { "ra1", "ra2" };

		strcpy(cfg[CFG_SYS_NET2_VIA], "wg");
		strcpy(cfg[CFG_SYS_NET3_VIA], "");
		nat_to_bridge(two, 2);
		assert(nnat == 6);
		/* TCP through the tunnel is clamped to what wg0 carries */
		assert(!strcmp(nat[0], "map wg0 fromif ra1 0/0 -> 0/32 portmap tcp/udp 10000:13499 mssclamp 1380\n"));
		assert(!strcmp(nat[1], "map wg0 fromif ra1 0/0 -> 0/32 icmpidmap icmp 45000:46399\n"));
		assert(!strcmp(nat[2], "map br0 fromif ra1 0/0 -> 0/32 portmap tcp/udp 10000:13499\n"));
		assert(!strcmp(nat[3], "map br0 fromif ra1 0/0 -> 0/32 icmpidmap icmp 45000:46399\n"));
		assert(!strncmp(nat[4], "map br0 fromif ra2 ", 19) && !strncmp(nat[5], "map br0 fromif ra2 ", 19));
	}
	/* clients isolated from each other: not through the gateway either */
	{
		static const char *const reach[] = { "", "device", "lan", "device,lan" };
		int r, inet, via, i;

		strcpy(cfg[CFG_SYS_OPMODE], "2");
		strcpy(cfg[CFG_WLN_BssidNum], "3");
		assert(!isolated(1) && !isolated(7));
		strcpy(cfg[CFG_WLN_NoForwarding], "0;1;0;0");
		assert(!isolated(1) && isolated(2) && !isolated(3) && !isolated(7));
		for (r = 0; r < 4; r++) for (inet = 0; inet < 2; inet++) for (via = 0; via < 2; via++) {
			int net, unit;

			strcpy(cfg[CFG_SYS_NET2_REACH], reach[r]);
			strcpy(cfg[CFG_SYS_NET2_INTERNET], inet ? "1" : "0");
			strcpy(cfg[CFG_SYS_NET2_VIA], via ? "wg" : "");
			strcpy(cfg[CFG_WLN_NoForwarding], "0;1;0;0");
			nrules = 0; net_extra_fw_flushed(); net_extra_fw_rules(collect);
			net = find("block in quick on ra1 from any to 10.0.2.0/24\n");
			assert(net >= 0 && find("block in quick on ra2 from any to 10.0.3.0/24\n") < 0);
			/* the device's own address comes first, open or closed */
			unit = find(strstr(reach[r], "device") ? "pass in quick on ra1 from any to 10.0.2.1/32\n" : "block in quick on ra1 from any to 10.0.2.1/32\n");
			assert(unit >= 0 && unit < net);
			if (strstr(reach[r], "device")) assert(find("block in quick on ra1 from any to 10.0.2.1/32\n") < 0);
			/* nothing that lets everything through before it */
			for (i = 0; i < net; i++)
				assert(strncmp(rules[i], "pass in quick on ra1 to wg0", 27) && strcmp(rules[i], "block in quick on ra1 all\n"));
			if (!inet) assert(find("block in quick on ra1 all\n") > net);
			/* not isolated: the same rules as before */
			strcpy(cfg[CFG_WLN_NoForwarding], "0;0;0;0");
			nrules = 0; net_extra_fw_flushed(); net_extra_fw_rules(collect);
			assert(find("block in quick on ra1 from any to 10.0.2.0/24\n") < 0);
			assert((find("pass in quick on ra1 from any to 10.0.2.1/32\n") >= 0) == !!strstr(reach[r], "device"));
		}
		cfg[CFG_SYS_NET2_REACH][0] = cfg[CFG_SYS_NET2_VIA][0] = cfg[CFG_WLN_NoForwarding][0] = 0;
		strcpy(cfg[CFG_SYS_NET2_INTERNET], "1");
		strcpy(cfg[CFG_SYS_OPMODE], "3");
	}
	{
		char net3[64], inet3[64];
		strcpy(net3, cfg[CFG_SYS_NET3_IP]);
		strcpy(inet3, cfg[CFG_SYS_NET3_INTERNET]);
		port_forward();
		strcpy(cfg[CFG_SYS_NET3_IP], net3);
		strcpy(cfg[CFG_SYS_NET3_INTERNET], inet3);
	}
	unit_addresses();
	private_ranges();
	/* DHCP address range: inside the network, without its network and broadcast address */
	{
		unsigned long ip = inet_addr("10.0.2.1"), mask = inet_addr("255.255.255.0"), a = 7, b = 7;
		static const char *const bad[] = { "", "10.0.2.10", "10.0.2.10-", "-10.0.2.20", "10.0.2.20-10.0.2.10",
			"10.0.2.0-10.0.2.20", "10.0.2.10-10.0.2.255", "10.0.3.10-10.0.3.20", "10.0.2.10-10.0.3.20", "10.0.1.250-10.0.2.20",
			"10.0.2.10 -10.0.2.20", "10.0.2.10-10.0.2.20 ", "10.0.2.10-10.0.2.20-10.0.2.30", "10.0.2-10.0.2.20",
			"10.0.2.10-10.0.2.256", "255.255.255.255255-10.0.2.20", "10.0.2.1-10.0.2.1" };
		int i;

		for (i = 0; i < (int)(sizeof bad / sizeof bad[0]); i++)
			assert(net_extra_pool_parse(bad[i], ip, mask, &a, &b) == -1 && a == 7 && b == 7);
		assert(!net_extra_pool_parse("10.0.2.1-10.0.2.254", ip, mask, &a, &b) && a == ntohl(inet_addr("10.0.2.1")) && b == ntohl(inet_addr("10.0.2.254")));
		assert(!net_extra_pool_parse("10.0.2.9-10.0.2.9", ip, mask, &a, &b) && a == b && a == ntohl(inet_addr("10.0.2.9")));
		/* handed to the network's DHCP server */
		strcpy(cfg[CFG_SYS_NET2_IP], "10.0.2.1/24");
		strcpy(cfg[CFG_SYS_NET2_POOL], "10.0.2.20-10.0.2.60");
		strcpy(cfg[CFG_WLN_BssidNum], "3");
		net_extra_apply();
		assert(!strcmp(ranges[1], "10.0.2.20-10.0.2.60"));
		cfg[CFG_SYS_NET2_POOL][0] = 0;
		net_extra_apply();
		assert(!ranges[1][0]);
	}
	/* each raN is served with the range of network N+1 (network 1 too in a bridge setup) */
	{
		static const int ips[] = { CFG_SYS_NET1_IP, CFG_SYS_NET2_IP, CFG_SYS_NET3_IP, CFG_SYS_NET4_IP, CFG_SYS_NET5_IP, CFG_SYS_NET6_IP, CFG_SYS_NET7_IP };
		static const int pools[] = { CFG_SYS_NET1_POOL, CFG_SYS_NET2_POOL, CFG_SYS_NET3_POOL, CFG_SYS_NET4_POOL, CFG_SYS_NET5_POOL, CFG_SYS_NET6_POOL, CFG_SYS_NET7_POOL };
		int i;

		strcpy(cfg[CFG_SYS_OPMODE], "3");
		strcpy(cfg[CFG_WLN_BssidNum], "7");
		for (i = 0; i < 7; i++) {
			sprintf(cfg[ips[i]], "10.0.%d.1/24", i + 1);
			sprintf(cfg[pools[i]], "10.0.%d.20-10.0.%d.60", i + 1, i + 1);
		}
		memset(ranges, 0, sizeof ranges);
		nnat = 0;
		net_extra_nat_forget();
		net_extra_apply();
		for (i = 0; i < 7; i++) assert(!strcmp(ranges[i], cfg[pools[i]]));
	}
	/* a NAT network with addresses of the main router's network: found at each lease */
	{
		static const struct { const char *net, *ip, *mask; unsigned set; } c[] = {
			{"192.168.11.1/24", "192.168.11.37", "255.255.255.0", 2},	/* same range */
			{"192.168.11.1/24", "192.168.0.9", "255.255.0.0", 2},	/* ours inside the router's */
			{"10.0.0.1/8", "10.9.1.7", "255.255.255.0", 2},	/* the router's inside ours */
			{"192.168.11.1/25", "192.168.11.200", "255.255.255.128", 0},
			{"192.168.11.1/24", "192.168.12.37", "255.255.255.0", 0},
			{"192.168.11.1/24", "0.0.0.0", "255.255.255.0", 0},	/* no address */
			{"192.168.11.1/24", "192.168.11.37", "0.0.0.0", 0},
			{"", "192.168.11.37", "255.255.255.0", 0},	/* bridged network */
		};
		unsigned i;
		int mode;
		memset(cfg, 0, sizeof cfg);
		strcpy(cfg[CFG_WLN_BssidNum], "2");
		strcpy(cfg[CFG_WLN_SSID2], "12345678901234567890123456789012");
		for (mode = 1; mode <= 3; mode++)
			for (i = 0; i < sizeof c / sizeof *c; i++) {
				sprintf(cfg[CFG_SYS_OPMODE], "%d", mode);
				strcpy(cfg[CFG_SYS_NET2_IP], c[i].net);
				primary_lan_ip_set.ip = test_wan_ip = 0;
				primary_lan_ip_set.netmask = test_wan_mask = 0;
				if (mode == 3) {
					primary_lan_ip_set.ip = inet_addr(c[i].ip);
					primary_lan_ip_set.netmask = inet_addr(c[i].mask);
				} else {
					test_wan_ip = inet_addr(c[i].ip);
					test_wan_mask = inet_addr(c[i].mask);
				}
				test_wan_up = mode != 3;
				test_rescue = nevents = 0;
				assert(net_extra_upstream_overlap() == c[i].set);
				net_extra_upstream_check();
				net_extra_upstream_check();	/* a renewal does not repeat the event */
				assert(nevents == (c[i].set != 0));
				if (c[i].set) assert(strstr(event, "Network 2 (1234") && strstr(event, "change them"));
				/* our own rescue address, or no address from the router: nothing to compare */
				test_rescue = mode == 3; test_wan_up = 0;
				assert(!net_extra_upstream_overlap());
				net_extra_upstream_check();
				test_rescue = 0; test_wan_up = mode != 3;
				net_extra_upstream_check();	/* it comes back: told again */
				assert(nevents == (c[i].set != 0) * 2);
				strcpy(cfg[CFG_SYS_NET2_IP], "");
				net_extra_upstream_check();
			}
		/* the tunnel network against the main router's one (WireGuard on), told once */
		static const struct { const char *en, *addr; int meets; } t[] = {
			{"1", "192.168.1.200/24", 1},
			{"1", "192.168.1.200/30", 0},	/* narrower, elsewhere */
			{"1", "192.168.1.38/30", 1},	/* narrower, around the lease */
			{"1", "192.168.0.2/16", 1},
			{"1", "192.168.1.200/32", 1},	/* /32, /31: the /24 around the address */
			{"1", "192.168.1.200/31", 1},
			{"1", "10.8.0.30/32", 0},
			{"1", "10.8.0.30/24", 0},
			{"1", "", 0},
			{"0", "192.168.1.200/24", 0},
		};
		strcpy(cfg[CFG_SYS_OPMODE], "3");
		primary_lan_ip_set.ip = inet_addr("192.168.1.37");
		primary_lan_ip_set.netmask = inet_addr("255.255.255.0");
		test_rescue = test_wan_up = 0;
		for (i = 0; i < sizeof t / sizeof *t; i++) {
			strcpy(cfg[CFG_SYS_WG_EN], t[i].en);
			strcpy(cfg[CFG_SYS_WG_ADDR], t[i].addr);
			nevents = 0;
			net_extra_upstream_check();
			net_extra_upstream_check();
			assert(nevents == t[i].meets);
			if (t[i].meets) assert(!strcmp(event, "WireGuard: same addresses as the main router, change the tunnel address"));
			test_rescue = 1;	/* no address from the router any more */
			net_extra_upstream_check();
			test_rescue = 0;
			nevents = 0;
			net_extra_upstream_check();
			assert(nevents == t[i].meets);	/* it comes back: told again */
			strcpy(cfg[CFG_SYS_WG_EN], "0");
			net_extra_upstream_check();
		}
		cfg[CFG_SYS_WG_ADDR][0] = cfg[CFG_SYS_WG_EN][0] = 0;
	}
	{
		int k, i;
		memset(cfg, 0, sizeof cfg);
		strcpy(cfg[CFG_SYS_OPMODE], "3");
		strcpy(cfg[CFG_WLN_BssidNum], "3");
		strcpy(cfg[CFG_SYS_NET2_IP], "10.0.2.1/24");
		strcpy(cfg[CFG_SYS_NET3_IP], "10.0.3.1/24");
		strcpy(cfg[CFG_SYS_NET3_REACH], "device");
		for (k = 0; k < 2; k++) {
			no_rescue = k;
			load();
			for (i = 0; i < nrules && !strstr(rules[i], k ? " 0.0.0.0/32" : " 192.168.11.1/32"); i++) ;
			assert(k ? i == nrules : i < nrules);
		}
		no_rescue = 0;
	}
	nat_start_order();
	custom_dns();
	lan_dns();
	puts("PASS: NAT rules of the routed networks: wg0 after the Wi-Fi, Wi-Fi restart, NAT_flush, no duplicates");
	puts("PASS: a NAT network with the main router's addresses: same, contained, different ranges, one event");
	puts("PASS: routed networks, address parsing and isolation rules (reach list, Internet, device access, via WireGuard, network 1 in bridge setups)");
	policy_drop();
	tunnel_prefixes();
	live_groups();
	eth_port_full();
	return 0;
}
