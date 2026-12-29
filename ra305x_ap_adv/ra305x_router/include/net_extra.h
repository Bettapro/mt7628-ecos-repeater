/* Extra Wi-Fi networks (init/net_extra.c) */
#ifndef NET_EXTRA_H
#define NET_EXTRA_H

#define NET_EXTRA_MAX 7 /* networks 1..7 on ra0..ra6 (1 only in bridge-based setups) */

int net_extra_parse(const char *s, unsigned long *ip, unsigned long *mask);
int net_extra_pool_parse(const char *s, unsigned long ip, unsigned long mask, unsigned long *first, unsigned long *last);
int net_extra_routed(int n, unsigned long *ip, unsigned long *mask);
int net_extra_ifnames(char names[][8], int max);
void net_extra_apply(void);
void net_extra_fw_rules(void (*set)(char *));
void net_extra_fw_ready(void);
void net_extra_fw_flushed(void);
void net_extra_nat_forget(void);
void net_extra_nat_restore(void);
int net_extra_via_wg(int n);
/* The tunnel address (SYS_WG_ADDR): 0 the prefix (/8-/30) is the tunnel network, 1 /31 or /32
 * (its /24 stands for it), -1 not usable. net_extra_wg_net: the one in use, from the settings. */
int net_extra_wg_parse(const char *s, unsigned long *ip, unsigned long *mask);
int net_extra_wg_net(unsigned long *ip, unsigned long *mask);
int net_extra_bridge_base(void);
void net_extra_lan_changed(void);
/* Settings saved without a restart: apply the groups of them that changed. The caller has
 * saved them; not to be called under splimp. */
#define LIVE_WIFI 1	/* hidden name, client isolation, minimum signal */
#define LIVE_SCHED 2	/* schedules of the networks 2-7 */
#define LIVE_NET 4	/* Internet and reach of the routed networks, isolation rules */
#define LIVE_RESTART 8	/* not for live_apply: a change that needs a restart */
void live_apply(unsigned groups);
void net_extra_dns_refresh(void);
unsigned long net_extra_dns(void);
unsigned long net_extra_dns2(void);
int net_extra_eth_net(void);
int net_extra_upstream(unsigned long *ip, unsigned long *mask);
int net_extra_same_range(unsigned long ip, unsigned long mask, unsigned long ip2, unsigned long mask2);
unsigned net_extra_upstream_overlap(void);
void net_extra_upstream_check(void);
int net_extra_rescue_net_in(int bridge, unsigned long ip, unsigned long mask);
int net_extra_rescue_net(unsigned long ip, unsigned long mask);
#define NET_EXTRA_ETH "eth1" /* the physical Ethernet port (all switch ports) */

#define NET_DNS_MAX 2 /* DNS servers of a NAT network (SYS_NETn_DNS) */
/* the addresses that decide whether a client of a NAT network can use a DNS server (network
 * order, 0: none) */
struct net_dns_site {
	unsigned long ip[NET_EXTRA_MAX], mask[NET_EXTRA_MAX];	/* NAT network n + 1: the device there */
	unsigned long lan, lan_mask;	/* the LAN; bridge-based, the address from the main router */
	unsigned long wan, wan_mask;	/* router modes */
	unsigned long wg, wg_mask;	/* the device in the tunnel */
	unsigned long rescue;
};
int net_extra_dns_parse(const char *s, unsigned long *a);
const char *net_extra_dns_refused(const struct net_dns_site *s, int n, unsigned long a, int internet, int via_wg, int isolated, const char *reach);
int net_extra_own_dns(int n, unsigned long *a);

#endif
