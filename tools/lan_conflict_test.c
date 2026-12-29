/*
 * LAN address in the same network as the Internet side (init/wan_start.c: config_wans): runs the
 * block itself, cut out by test_wifi_ui.py into lan_conflict.inc.
 */
#include <arpa/inet.h>
#include <stdio.h>
#include <string.h>

#define CFG_LAN_IP		1
#define CFG_LAN_GW		2
#define CFG_LAN_IP_MODE		3
#define MON_CMD_REBOOT		4
#define DISCONNECTED		0
#define WAN_DBG(...)		((void)0)
#define diag_printf(...)	((void)0)

static in_addr_t SYS_lan_ip, SYS_lan_mask;
static struct { in_addr_t ip, netmask; int up; } primary_wan_ip_set[1];
static char cfg_lan_ip[16];
static int lan_mode, save_rc, saves, reboots, sets, fails;

static void CFG_get(int id, int *v) { *v = lan_mode; }
static void CFG_get_str(int id, char *s) { strcpy(s, cfg_lan_ip); }
static void CFG_set_str(int id, char *s) { sets++; if (id == CFG_LAN_IP) strcpy(cfg_lan_ip, s); }
static void CFG_commit(int id) { }
static void mon_snd_cmd(int cmd) { reboots += cmd == MON_CMD_REBOOT; }
static void show_ip_set(void *p) { }
void health_event(const char *fmt, ...) { }
int CFG_save_user(void) { saves++; return save_rc; }

static void conflict(void)
{
	int i;

	for (i = 0; i < 1; i++) {
#include "lan_conflict.inc"
	}
}

static void run(const char *lan, const char *lan_mask, const char *wan, const char *wan_mask)
{
	strcpy(cfg_lan_ip, lan);
	SYS_lan_ip = inet_addr(lan);
	SYS_lan_mask = inet_addr(lan_mask);
	primary_wan_ip_set[0].ip = inet_addr(wan);
	primary_wan_ip_set[0].netmask = inet_addr(wan_mask);
	primary_wan_ip_set[0].up = 1;
	saves = reboots = sets = 0;
	conflict();
}

#define CHECK(c, what) do { if (!(c)) { printf("FAIL: %s\n", what); fails++; } } while (0)

int main(void)
{
	lan_mode = 1;
	save_rc = 0;
	run("192.168.1.1", "255.255.255.0", "192.168.1.50", "255.255.255.0");
	CHECK(SYS_lan_ip == inet_addr("192.168.8.1") && !strcmp(cfg_lan_ip, "192.168.8.1"), "new address");
	CHECK(saves == 1 && reboots == 1, "saved: restart");
	save_rc = -1;
	run("192.168.1.1", "255.255.255.0", "192.168.1.50", "255.255.255.0");
	CHECK(saves == 1 && reboots == 0, "save failed: no restart");
	save_rc = 0;
	run("192.168.1.1", "255.255.248.0", "192.168.1.50", "255.255.248.0");
	CHECK(SYS_lan_ip == inet_addr("192.168.8.1") && reboots == 1, "/21: out of the network");
	run("192.168.1.1", "255.255.240.0", "192.168.1.50", "255.255.240.0");
	CHECK(SYS_lan_ip == inet_addr("192.168.22.1") && reboots == 1, "/20: further steps");
	run("192.168.1.1", "255.255.0.0", "192.168.1.50", "255.255.0.0");
	CHECK(!sets && !saves && !reboots && !primary_wan_ip_set[0].up, "/16: no other address, no write");
	CHECK(SYS_lan_ip == inet_addr("192.168.1.1"), "/16: address kept");
	lan_mode = 0;
	run("192.168.1.1", "255.255.255.0", "192.168.1.50", "255.255.255.0");
	CHECK(!sets && !saves && !reboots && !primary_wan_ip_set[0].up, "LAN from DHCP: no write");
	if (fails)
		return 1;
	printf("lan_conflict_test: OK\n");
	return 0;
}
