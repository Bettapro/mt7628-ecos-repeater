/* Host test of when a member restarts for Wi-Fi changes from the group (init/group.c,
 * SYS_GROUP_RESTART). The functions of the device part of group.c are cut from the source by
 * tools/test_wifi_ui.py and pasted at IMPLEMENTATION. Built with -DGROUP_HOST_TEST. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "group.c"

#define CFG_SYS_GROUP_RESTART	1

static long clock_s = 1000, g_reboot_at;
static int g_restart_pending;
static const char *option = "";

static long grp_now(void) { return clock_s; }
static int x_getrandom(void *p, int n) { memset(p, 0, n); return n; }
static void diag_printf(const char *fmt, ...) { (void)fmt; }
/* what grp_after_save reloads */
int HTTPD_reconf;
static void wlan_apply_runtime(void) {}
static void DHCPD_reservations_reload(void) {}
static void fw_rules_reload(void) {}
static void sched_led_apply(void) {}
static void btn_reload(void) {}
static void sched_net_apply(void) {}
static unsigned applied;
void live_apply(unsigned groups) { applied |= groups; }
static void CFG_get_strn(int id, char *v, int size) { (void)id; snprintf(v, size, "%s", option); }

/* IMPLEMENTATION */

static void reset(const char *s)
{
	option = s;
	g_reboot_at = 0;
	g_restart_pending = 0;
}

int main(void)
{
	static const char *const now[] = { "", "0", "3", "manual" };
	static const char *const later[] = { "1", "2" };
	int i;

	for (i = 0; i < 4; i++) {
		reset(now[i]);
		grp_wifi_restart(GROUP_C_WIFI);
		assert(g_reboot_at == clock_s + 5 && !g_restart_pending);
	}
	for (i = 0; i < 2; i++) {
		reset(later[i]);
		grp_wifi_restart(GROUP_C_WIFI);
		assert(!g_reboot_at && g_restart_pending == 1);
		grp_restart_option();		/* the settings are read again, same choice */
		assert(!g_reboot_at && g_restart_pending == 1);
		/* a followed uplink cannot wait */
		grp_wifi_restart(GROUP_C_WIFI | GROUP_C_UPLINK);
		assert(g_reboot_at == clock_s + 5 && g_restart_pending == 1);
	}
	/* back to "at once" while changes wait: one restart, still shown until it happens */
	reset("2");
	grp_wifi_restart(GROUP_C_WIFI);
	option = "";
	grp_restart_option();
	assert(g_reboot_at == clock_s + 5 && g_restart_pending);
	g_reboot_at = 0;			/* sent, and refused: not asked again and again */
	grp_restart_option();
	assert(!g_reboot_at && g_restart_pending);
	/* nothing pending: the option alone restarts nothing */
	reset("");
	grp_restart_option();
	assert(!g_reboot_at && !g_restart_pending);
	/* a later generation that cannot wait restarts although changes are already waiting */
	reset("2");
	grp_after_save(GROUP_C_WIFI);
	assert(!g_reboot_at && g_restart_pending);
	grp_after_save(GROUP_C_CLIENTS | GROUP_C_FW | GROUP_C_TIME);
	assert(!g_reboot_at);
	grp_after_save(GROUP_C_WIFI | GROUP_C_NOWAIT);
	assert(g_reboot_at == clock_s + 5);
	/* so does a network switched on or off, from the group or on the page */
	for (i = 0; i < 2; i++) {
		reset("2");
		grp_after_save(GROUP_C_WIFI);
		if (i)
			group_restart_if_pending();
		else
			grp_after_save(GROUP_C_NETOFF);
		assert(g_reboot_at == clock_s + 5);
	}
	/* nothing waiting: switching a network needs no restart */
	reset("2");
	grp_after_save(GROUP_C_NETOFF);
	group_restart_if_pending();
	assert(!g_reboot_at && !g_restart_pending);
	/* settings that need no restart are applied at once */
	for (i = LIVE_WIFI; i <= LIVE_NET; i <<= 1) {
		reset("2");
		applied = 0;
		grp_after_save((unsigned)i << GROUP_C_LIVE_SHIFT);
		assert(applied == (unsigned)i && !g_reboot_at && !g_restart_pending);
	}
	/* not before a restart that cannot wait */
	reset("2");
	applied = 0;
	grp_after_save(GROUP_C_WIFI | GROUP_C_NOWAIT | (LIVE_NET << GROUP_C_LIVE_SHIFT));
	assert(!applied && g_reboot_at);
	/* a rename already waiting: isolation applies, a schedule needs the restart first */
	reset("2");
	grp_after_save(GROUP_C_WIFI);
	applied = 0;
	grp_after_save((LIVE_WIFI | LIVE_NET) << GROUP_C_LIVE_SHIFT);
	assert(applied == (LIVE_WIFI | LIVE_NET) && !g_reboot_at);
	applied = 0;
	grp_after_save(LIVE_SCHED << GROUP_C_LIVE_SHIFT);
	assert(!applied && g_reboot_at == clock_s + 5);
	puts("PASS: group member restart choice (at once, scheduled, by hand, pending)");
	return 0;
}
