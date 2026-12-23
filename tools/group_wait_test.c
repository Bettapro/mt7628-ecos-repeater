/* Host test of the controller's restart wait (init/group.c): after a change of a shared name,
 * password or security it restarts once the members on its Wi-Fi have the new package. The
 * functions of the device part of group.c are cut from the source by tools/test_wifi_ui.py and
 * pasted at IMPLEMENTATION. Built with -DGROUP_HOST_TEST. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "group.c"

#define MON_CMD_REBOOT	3

static long clock_s;
static int reboots, ui_busy, g_role, g_started = 1;
static struct group_set g_set;
static struct grp_peer g_peers[GROUP_PEERS][GROUP_PATHS];
static unsigned char g_hash[16], g_wifi_ref[16];
static int g_have_wifi_ref;
static volatile int g_ann_now, g_reboot_wanted, cfg_user_unsaved;
static volatile long g_wait_until;
static const char *ssid = "Home", *psk = "homepassword", *auth = "WPA2PSK;WPA2PSK", *ssid2 = "Office";

static long grp_now(void) { return clock_s; }
static void diag_printf(const char *fmt, ...) { (void)fmt; }
static void mon_snd_cmd(int cmd) { assert(cmd == MON_CMD_REBOOT); reboots++; }
static int wifi_ui_is_busy(void) { return ui_busy; }
static int grp_get(const char *name, char *val, int size)
{
	const char *v = !strcmp(name, "WLN_SSID1") ? ssid : !strcmp(name, "WLN_WPAPSK1") ? psk :
		!strcmp(name, "WLN_SSID2") ? ssid2 : !strcmp(name, "WLN_AuthMode") ? auth :
		!strcmp(name, "WLN_EncrypType") ? "AES;AES" : "";
	snprintf(val, size, "%s", v);
	return 0;
}

/* IMPLEMENTATION */

/* an announcement of device n, carrying the current package (has) or an older one */
static void heard(int n, int role, int uplink, int has)
{
	struct group_announce a;
	int joined;

	memset(&a, 0, sizeof a);
	a.role = role;
	a.uplink = uplink;
	a.mac[5] = n;
	if (has)
		memcpy(a.hash, g_hash, 16);
	group_peer_heard(g_peers, &a, 100 + n, clock_s, &joined);
}

/* a controller sharing network 1, its settings saved, and no member */
static void start(void)
{
	clock_s = 1000;
	reboots = ui_busy = 0;
	g_role = GROUP_ROLE_CONTROLLER;
	group_set_parse("wifi:1", &g_set);
	memset(g_peers, 0, sizeof g_peers);
	memset(g_hash, 1, 16);
	g_have_wifi_ref = 0;
	g_wait_until = 0;
	g_reboot_wanted = g_ann_now = cfg_user_unsaved = 0;
	ssid = "Home", psk = "homepassword", auth = "WPA2PSK;WPA2PSK", ssid2 = "Office";
	grp_wait_track(1);
}

/* a POST changes the settings: the new package, then the save and the restart */
static void change(const char *new_psk)
{
	psk = new_psk;
	g_hash[0]++;
	grp_wait_track(0);
}

int main(void)
{
	int i;

	/* no member, a cable member, a member not heard any more, another controller: at once */
	start();
	change("newpassword");
	group_reboot();
	assert(reboots == 1);
	start();
	heard(1, GROUP_ROLE_MEMBER, 1, 0);
	heard(2, GROUP_ROLE_CONTROLLER, 2, 0);
	heard(3, GROUP_ROLE_MEMBER, 2, 0);
	clock_s += GROUP_PEER_AGE_S + 1;
	heard(1, GROUP_ROLE_MEMBER, 1, 0);
	change("newpassword");
	group_reboot();
	assert(reboots == 1);

	/* two members on the Wi-Fi: restart when both have the package, not before */
	start();
	heard(1, GROUP_ROLE_MEMBER, 2, 1);
	heard(2, GROUP_ROLE_MEMBER, 2, 1);
	change("newpassword");
	assert(g_ann_now);		/* announced at once */
	group_reboot();
	assert(!reboots && group_wait_left() == GROUP_REBOOT_WAIT_S);
	ui_busy = 1;
	assert(!grp_busy());		/* a Wi-Fi apply that waits still announces and serves */
	clock_s += 2;
	heard(1, GROUP_ROLE_MEMBER, 2, 1);
	grp_wait_tick(clock_s);
	assert(!reboots && group_wait_left() == GROUP_REBOOT_WAIT_S - 2);
	heard(2, GROUP_ROLE_MEMBER, 2, 1);
	grp_wait_tick(clock_s);
	assert(reboots == 1 && !group_wait_left() && grp_busy());
	grp_wait_tick(clock_s + 1);
	assert(reboots == 1);

	/* a member that never takes it: after 30 s */
	start();
	heard(1, GROUP_ROLE_MEMBER, 2, 0);
	change("newpassword");
	group_reboot();
	for (i = 0; i < GROUP_REBOOT_WAIT_S - 1; i++) {
		clock_s++;
		heard(1, GROUP_ROLE_MEMBER, 2, 0);
		grp_wait_tick(clock_s);
	}
	assert(!reboots);
	grp_wait_tick(++clock_s);
	assert(reboots == 1);

	/* another save while waiting, the shared networks untouched: no more time */
	start();
	heard(1, GROUP_ROLE_MEMBER, 2, 0);
	change("newpassword");
	group_reboot();
	clock_s += 20;
	heard(1, GROUP_ROLE_MEMBER, 2, 0);
	change("newpassword");
	assert(group_wait_left() == GROUP_REBOOT_WAIT_S - 20);
	clock_s += GROUP_REBOOT_WAIT_S - 20;
	grp_wait_tick(clock_s);
	assert(reboots == 1);

	/* a second change while waiting: the newest package, 30 s from that change */
	start();
	heard(1, GROUP_ROLE_MEMBER, 2, 0);
	change("newpassword");
	group_reboot();
	clock_s += 20;
	heard(1, GROUP_ROLE_MEMBER, 2, 1);	/* has the first one */
	change("thirdpassword");
	group_reboot();
	grp_wait_tick(clock_s);
	assert(!reboots && group_wait_left() == GROUP_REBOOT_WAIT_S);
	heard(1, GROUP_ROLE_MEMBER, 2, 1);
	grp_wait_tick(clock_s);
	assert(reboots == 1);

	/* name and security count; other settings, unshared networks and no change do not */
	for (i = 0; i < 5; i++) {
		start();
		heard(1, GROUP_ROLE_MEMBER, 2, 0);
		if (i == 0) ssid = "Renamed";
		if (i == 1) auth = "OPEN;WPA2PSK";
		if (i == 2) ssid2 = "Renamed";
		if (i == 3) auth = "WPA2PSK;OPEN";
		g_hash[0]++;
		grp_wait_track(0);
		group_reboot();
		assert(reboots == (i >= 2));
	}

	/* settings not saved: they stay the reference, the retry of the save waits too */
	start();
	heard(1, GROUP_ROLE_MEMBER, 2, 0);
	cfg_user_unsaved = 1;
	change("newpassword");
	clock_s += GROUP_REBOOT_WAIT_S;
	grp_wait_tick(clock_s);
	grp_wait_track(1);		/* the thread's refresh */
	heard(1, GROUP_ROLE_MEMBER, 2, 0);
	grp_wait_track(0);
	assert(group_wait_left() == GROUP_REBOOT_WAIT_S);

	puts("PASS: group controller restart waits for the members on its Wi-Fi (none, all, 30 s, second change)");
	return 0;
}
