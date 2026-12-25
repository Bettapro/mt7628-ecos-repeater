/* Host test for the rescue address (init/lan_start.c): the range of a NAT network is never put on the
 * bridge too, and the device keeps an address. tools/test_wifi_ui.py cuts the functions of
 * lan_start.c and net_extra.c into lan_rescue_parts.h. */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <arpa/inet.h>
#include <ipv4_strict.h>

#define CONFIG_DHCPC
#define NET_EXTRA_MAX 7
#define CFG_STR_MAX_SZ 255
#define LAN_NAME "eth0"
#define LAN_RESCUE_IP "192.168.11.1"
#define LAN_RESCUE_MASK "255.255.255.0"
#define LAN_DHCP_FAST_TRIES 12
#define STATICMODE 1
#define CONNECTED 1
#define DISCONNECTED 0
#define DHCPSTATE_BOUND 5
#define DHCPSTATE_FREE 0
#define MON_CMD_LAN_DHCPC 1
#define MON_CMD_LAN_INIT 2
enum { CFG_SYS_OPMODE, CFG_WLN_ApCliEnable, CFG_WLN_BssidNum, CFG_SYS_RESCUE_IP, CFG_SYS_RESCUE_WAIT, CFG_SYS_WG_ADDR,
	CFG_SYS_LAN_STATIC, CFG_LAN_IP_MODE, CFG_LAN_IP, CFG_LAN_MSK, CFG_LAN_GW,
	CFG_SYS_NET1_IP, CFG_SYS_NET2_IP, CFG_SYS_NET3_IP, CFG_SYS_NET4_IP, CFG_SYS_NET5_IP, CFG_SYS_NET6_IP, CFG_SYS_NET7_IP, CFG_N };
typedef int cyg_bool_t;
typedef void timeout_fun(void *);
enum { false, true };
struct ip_set { unsigned long ip, netmask, gw_ip; int up; };

static char cfg[CFG_N][64], event[96], alias[20], primary[20];
static int events, bound, reloads;
static struct ip_set primary_lan_ip_set, dhcp_ip_set;
static cyg_bool_t lan_up;
static int lan_rescue;

static int CFG_get_str(int id, char *v) { strcpy(v, cfg[id]); return 0; }
static int CFG_get_strn(int id, char *v, int n) { snprintf(v, n, "%s", cfg[id]); return 0; }
static int CFG_get(int id, int *v) { *v = atoi(cfg[id]); return 0; }
void health_event(const char *fmt, ...)
{
	va_list ap;

	events++;
	va_start(ap, fmt);
	assert(vsnprintf(event, sizeof event, fmt, ap) < (int)sizeof event);	/* HEALTH_EVENT_TEXT_MAX */
	va_end(ap);
}
#define diag_printf(...) ((void)0)
static const char *text(unsigned long a) { struct in_addr in; in.s_addr = a; return inet_ntoa(in); }
static void buid_ip_set(struct ip_set *s, const char *name, unsigned ip, unsigned mask, unsigned bcast, unsigned gw,
	unsigned server, unsigned mtu, int mode, const char *domain, unsigned char *data)
{
	memset(s, 0, sizeof *s);
	s->ip = ip; s->netmask = mask; s->gw_ip = gw;
}
static cyg_bool_t netif_alias_cfg(const char *intf, struct ip_set *s) { strcpy(alias, text(s->ip)); return 1; }
static cyg_bool_t netif_cfg(const char *intf, struct ip_set *s) { strcpy(primary, text(s->ip)); alias[0] = 0; return 1; }
static int DHCPC_state(const char *intf) { return bound ? DHCPSTATE_BOUND : DHCPSTATE_FREE; }
static void DHCPC_init(char *intf, struct ip_set *s, unsigned ip) {}
void DHCPC_renew(const char *intf) {}
static int mon_snd_cmd(int cmd) { return 0; }
static int timeout(timeout_fun *f, void *arg, int t) { return 1; }
static void untimeout(timeout_fun *f, void *arg) {}
static void cyg_thread_delay(int n) {}
void DNS_config(void) {}
static void net_extra_upstream_check(void) {}
static void net_extra_lan_changed(void) { reloads++; }
cyg_bool_t RT_set_default(const char *intf, unsigned gw) { return 0; }
static void show_ip_set(struct ip_set *s) {}
#include "lan_rescue_parts.h"

static void start(const char *mode, const char *rescue, const char *net2, const char *net3)
{
	memset(cfg, 0, sizeof cfg);
	strcpy(cfg[CFG_SYS_OPMODE], mode);
	strcpy(cfg[CFG_WLN_ApCliEnable], "1");
	strcpy(cfg[CFG_WLN_BssidNum], "3");
	strcpy(cfg[CFG_SYS_RESCUE_IP], rescue);
	strcpy(cfg[CFG_SYS_NET2_IP], net2);
	strcpy(cfg[CFG_SYS_NET3_IP], net3);
	strcpy(cfg[CFG_LAN_IP_MODE], "1");
	strcpy(cfg[CFG_LAN_IP], "10.0.1.1");
	strcpy(cfg[CFG_LAN_MSK], "255.255.255.0");
	strcpy(cfg[CFG_LAN_GW], "0.0.0.0");
	memset(&primary_lan_ip_set, 0, sizeof primary_lan_ip_set);
	event[0] = alias[0] = primary[0] = 0;
	events = bound = lan_up = lan_rescue = reloads = 0;
}
static void lease(void)
{
	bound = 1;
	dhcp_ip_set.ip = inet_addr("10.1.1.37");
	dhcp_ip_set.netmask = inet_addr("255.255.255.0");
	lan_set_ip();
	assert(!strcmp(primary, "10.1.1.37") && !lan_rescue);
}
#define RESCUE_IS(a) assert(!strcmp(text(lan_rescue_ip()), a))

int main(void)
{
	int i;

	/* no conflict: the address of the device without a lease, next to the lease with one */
	start("3", "", "10.0.2.1/24", "");
	lan_set_ip();
	assert(!strcmp(primary, "192.168.11.1") && !alias[0] && !events);
	RESCUE_IS("192.168.11.1");
	lease();
	assert(!strcmp(alias, "192.168.11.1") && !events);
	RESCUE_IS("192.168.11.1");

	/* conflict already saved: a free address without a lease, nothing added next to the lease */
	start("3", "", "192.168.11.1/24", "");
	lan_set_ip();
	assert(!strcmp(primary, "192.168.21.1") && lan_rescue && !alias[0] && events == 1);
	assert(!strcmp(event, "Rescue address 192.168.11.1: range of network 2, 192.168.21.1 used instead, change one"));
	RESCUE_IS("192.168.21.1");
	lease();
	assert(!alias[0] && events == 2);
	assert(!strcmp(event, "Rescue address 192.168.11.1 not added: range of network 2, change one of them"));
	RESCUE_IS("0.0.0.0");

	/* the longest texts fit an event */
	start("3", "192.168.111.111/24", "", "192.168.111.112/24");
	lan_set_ip();
	assert(events == 1 && strstr(event, "network 3") && strstr(event, "change one"));
	lease();
	assert(events == 2 && strstr(event, "change one of them"));

	/* a wide network, an address chosen on the page inside it */
	start("3", "192.168.30.1/24", "", "192.168.0.1/16");
	lan_set_ip();
	assert(!strcmp(primary, "172.21.0.1"));
	/* the spare address is taken too: the next one free, also of WireGuard */
	start("3", "", "192.168.11.1/24", "192.168.21.9/24");
	strcpy(cfg[CFG_SYS_WG_ADDR], "192.168.22.2/24");
	lan_set_ip();
	assert(!strcmp(primary, "192.168.23.1"));
	/* a /32 or /31 tunnel address takes the /24 around it, as for the rules */
	start("3", "", "192.168.11.1/24", "");
	strcpy(cfg[CFG_SYS_WG_ADDR], "192.168.21.200/32");
	lan_set_ip();
	assert(!strcmp(primary, "192.168.22.1"));
	start("3", "", "192.168.11.1/24", "");
	strcpy(cfg[CFG_SYS_WG_ADDR], "192.168.21.6/31");
	lan_set_ip();
	assert(!strcmp(primary, "192.168.22.1"));
	/* everything taken: an address all the same */
	start("3", "", "192.168.0.1/16", "10.0.0.1/8");
	strcpy(cfg[CFG_SYS_WG_ADDR], "172.16.0.1/12");
	lan_set_ip();
	assert(!strcmp(primary, "192.168.11.1"));

	/* with a wait: the spare address after it, and the isolation rules loaded again with it */
	start("3", "", "192.168.11.1/24", "");
	strcpy(cfg[CFG_SYS_RESCUE_WAIT], "30");
	lan_set_ip();
	assert(!primary[0] && !events && !reloads);
	RESCUE_IS("0.0.0.0");
	for (i = 0; i < 3; i++) LAN_dhcp_retry();
	assert(!strcmp(primary, "192.168.21.1") && events == 1 && reloads == 1);
	RESCUE_IS("192.168.21.1");

	/* a wait without a conflict: nothing is shown before the address is configured, while the
	 * rules already count it */
	start("3", "", "10.0.2.1/24", "");
	strcpy(cfg[CFG_SYS_RESCUE_WAIT], "30");
	bound = 1;
	LAN_dhcp_retry();	/* a lease seen once: the count of tries starts again */
	bound = 0;
	lan_set_ip();
	assert(!primary[0] && !strcmp(text(lan_rescue_planned_ip()), "192.168.11.1"));
	RESCUE_IS("0.0.0.0");
	LAN_dhcp_retry();
	RESCUE_IS("0.0.0.0");
	LAN_dhcp_retry();
	LAN_dhcp_retry();
	assert(!strcmp(primary, "192.168.11.1") && reloads == 1);	/* also without a conflict */
	RESCUE_IS("192.168.11.1");
	lease();
	RESCUE_IS("192.168.11.1");
	/* "never": not in use until a lease, then next to it */
	start("3", "", "", "");
	strcpy(cfg[CFG_SYS_RESCUE_WAIT], "off");
	lan_set_ip();
	for (i = 0; i < 20; i++) LAN_dhcp_retry();
	assert(!primary[0]);
	RESCUE_IS("0.0.0.0");
	lease();
	assert(!strcmp(alias, "192.168.11.1"));
	RESCUE_IS("192.168.11.1");

	/* a lost lease with no address for now ("never", or a wait): the lease's address is
	 * forgotten and rules and DNS choice are made again; at the start there is nothing to do */
	for (i = 0; i < 2; i++) {
		start("3", "", "10.0.2.1/24", "");
		strcpy(cfg[CFG_SYS_RESCUE_WAIT], i ? "30" : "off");
		lan_set_ip();
		assert(!reloads && !primary_lan_ip_set.ip);
		lease();
		assert(reloads == 1 && primary_lan_ip_set.ip);
		bound = 0;
		lan_set_ip();	/* MON_CMD_LAN_INIT after the DHCP client's stop */
		assert(reloads == 2 && !primary_lan_ip_set.ip && !primary_lan_ip_set.netmask);
		assert(!strcmp(text(lan_rescue_planned_ip()), "192.168.11.1"));
		RESCUE_IS("0.0.0.0");
	}
	/* at once (the default): the rescue address takes its place, one reload */
	start("3", "", "10.0.2.1/24", "");
	lan_set_ip();
	lease();
	reloads = 0;
	bound = 0;
	lan_set_ip();
	assert(!strcmp(primary, "192.168.11.1") && reloads == 1);
	RESCUE_IS("192.168.11.1");

	/* fixed address on the page */
	start("3", "", "192.168.11.1/24", "");
	strcpy(cfg[CFG_SYS_LAN_STATIC], "1");
	lan_set_ip();
	assert(!strcmp(primary, "10.0.1.1") && !alias[0] && events == 1);

	/* a network that is not active takes no range */
	start("3", "", "", "192.168.11.1/24");
	strcpy(cfg[CFG_WLN_BssidNum], "2");
	lan_set_ip();
	assert(!strcmp(primary, "192.168.11.1") && !events);

	/* router modes: added next to the LAN address, not with a conflict already saved */
	for (i = 1; i <= 2; i++) {
		const char *mode = i == 1 ? "1" : "2";

		start(mode, "", "10.0.2.1/24", "");
		lan_set_ip();
		assert(!strcmp(primary, "10.0.1.1") && !strcmp(alias, "192.168.11.1") && !events);
		RESCUE_IS("192.168.11.1");
		start(mode, "", "", "192.168.11.1/24");
		lan_set_ip();
		assert(!strcmp(primary, "10.0.1.1") && !alias[0] && events == 1);
		assert(!strcmp(event, "Rescue address 192.168.11.1 not added: range of network 3, change one of them"));
		RESCUE_IS("0.0.0.0");
		/* network 1 is the LAN: a range saved for it as a NAT network does not count */
		start(mode, "", "10.0.2.1/24", "");
		strcpy(cfg[CFG_SYS_NET1_IP], "192.168.11.1/24");
		lan_set_ip();
		assert(!strcmp(alias, "192.168.11.1") && !events);
		/* the LAN has the range: no conflict, its address is the way in */
		start(mode, "", "10.0.2.1/24", "");
		strcpy(cfg[CFG_LAN_IP], "192.168.11.1");
		lan_set_ip();
		assert(!strcmp(primary, "192.168.11.1") && !alias[0] && !events);
		RESCUE_IS("192.168.11.1");
		strcpy(cfg[CFG_LAN_IP], "192.168.11.5");
		lan_set_ip();
		assert(!strcmp(primary, "192.168.11.5") && !alias[0] && !events);
		RESCUE_IS("0.0.0.0");
	}
	/* opmode 2 without a Wi-Fi uplink: the LAN asks for a lease, a free address meanwhile */
	start("2", "", "192.168.11.1/24", "");
	strcpy(cfg[CFG_WLN_ApCliEnable], "0");
	lan_set_ip();
	assert(!strcmp(primary, "192.168.21.1") && events == 1);
	RESCUE_IS("192.168.21.1");
	puts("PASS: rescue address in the range of a NAT network, every mode: not added, a free one without a lease; the LAN may have it");
	return 0;
}
