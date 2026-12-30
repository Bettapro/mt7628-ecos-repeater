/* Network schedule: networks 2..7 can be on only inside a daily window,
 * SYS_NETn_SCHED = "HH:MM-HH:MM" in local time (SYS_TZ_OFFSET minutes from
 * UTC, default 0); the window may cross midnight; empty: always on.
 * Network 1 is the main BSS and always stays on.
 * Every 30 s the interface (ra1..ra6) is brought down or up; addresses and
 * DHCP of a routed network stay in place. Until the time is known (SNTP)
 * nothing is turned off: a wrong clock never takes a network down. */
#ifndef SCHED_HOST_TEST
#include <cyg/kernel/kapi.h>
#include <network.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <cfg_def.h>
#include <cfg_id.h>
#include <restart_reason.h>
#endif
#include "sched.h"

/* "HH:MM-HH:MM" -> minutes of the day; 0 if valid */
int sched_parse(const char *s, int *from, int *to)
{
	int h1, m1, h2, m2;
	char tail;
	if (sscanf(s, "%2d:%2d-%2d:%2d%c", &h1, &m1, &h2, &m2, &tail) != 4) return -1;
	if (h1 < 0 || h1 > 23 || h2 < 0 || h2 > 24 || m1 < 0 || m1 > 59 || m2 < 0 || m2 > 59) return -1;
	if (h2 == 24 && m2) return -1;
	if (strlen(s) != 11) return -1;
	*from = h1 * 60 + m1;
	*to = h2 * 60 + m2;
	return 0;
}

/* is minute-of-day now inside [from, to)? from == to: the whole day */
int sched_on(int now, int from, int to)
{
	if (from == to) return 1;
	return from < to ? now >= from && now < to : now >= from || now < to;
}

/* local minute of the day for a UNIX time (unsigned: valid until 2106) and an offset in minutes */
int sched_minute(unsigned long unix_time, int tz_minutes)
{
	long m = ((long)(unix_time / 60) + tz_minutes) % 1440;
	return (int)(m < 0 ? m + 1440 : m);
}

/* local time of an event as the status page shows it: "HH:MM" on the local day of now,
 * "DD/MM HH:MM" on another day; empty while the time of the event is unknown (when == 0) */
void sched_stamp(unsigned long when, unsigned long now, int tz_minutes, char *out, int len)
{
	long day, today, z, doe, yoe, doy, mp;
	int m;

	if (!when) {
		if (len > 0)
			out[0] = 0;
		return;
	}
	m = sched_minute(when, tz_minutes);
	/* local days since 1/1/1970 */
	day = ((long)(when / 60) + tz_minutes) / 1440;
	today = ((long)(now / 60) + tz_minutes) / 1440;
	if (day == today) {
		snprintf(out, len, "%02d:%02d", m / 60, m % 60);
		return;
	}
	/* day and month of the Gregorian calendar, years counted from 1 March */
	z = day + 719468;
	doe = z % 146097;
	yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
	doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
	mp = (5 * doy + 2) / 153;
	snprintf(out, len, "%02ld/%02ld %02d:%02d", doy - (153 * mp + 2) / 5 + 1,
		mp < 10 ? mp + 3 : mp - 9, m / 60, m % 60);
}

/* "HH:MM" in minutes since midnight, -1 if invalid */
int sched_hhmm(const char *s)
{
	int h, m;
	if (!s || s[0] < '0' || s[0] > '2' || s[1] < '0' || s[1] > '9' || s[2] != ':' ||
	    s[3] < '0' || s[3] > '5' || s[4] < '0' || s[4] > '9' || s[5])
		return -1;
	h = (s[0] - '0') * 10 + s[1] - '0';
	m = (s[3] - '0') * 10 + s[4] - '0';
	return h < 24 ? h * 60 + m : -1;
}

/* did minute-of-day at fall in (last, now]? A round of the schedule thread takes 30 s plus
 * its work (SNTP, DNS), so it can skip a minute: an exact at == now could miss a whole day.
 * Same minute as the last round: already decided then. last < 0 (first round) or a step of
 * more than 10 minutes (clock set or synchronized): only at == now. A step of 60 to 70 minutes
 * counts as a normal one: the clock jumps forward when summer time starts. */
int sched_due(int last, int now, int at)
{
	int step;
	if (at < 0 || now < 0)
		return 0;
	if (last < 0)
		return at == now;
	step = (now - last + 1440) % 1440;
	if (step == 0)
		return 0;
	if (step > 10 && (step < 60 || step > 70))
		return at == now;
	return (at - last + 1440) % 1440 >= 1 && (at - last + 1440) % 1440 <= step;
}

/* LEDs (SYS_LED): "" or "on" = on (mode 0), "off" = off (1), "HH:MM-HH:MM" = off
 * inside that daily window, local time, may cross midnight (2). 0 if valid. */
int sched_led_parse(const char *s, int *mode, int *from, int *to)
{
	*mode = 0;
	*from = *to = 0;
	if (!s[0] || !strcmp(s, "on")) return 0;
	if (!strcmp(s, "off")) { *mode = 1; return 0; }
	if (sched_parse(s, from, to) || *from == *to) return -1;
	*mode = 2;
	return 0;
}

/* 1: the LEDs are off now. Without the time the window is not applied (LEDs on). */
int sched_led_dark(int mode, int from, int to, int now, int time_known)
{
	if (mode == 1) return 1;
	if (mode != 2 || !time_known) return 0;
	return sched_on(now, from, to);
}

/* days since 1970-01-01 of the civil date y-m-d (Gregorian calendar) */
static long sched_days(int y, int m, int d)
{
	long era, yoe, doy, doe;
	y -= m <= 2;
	era = (y >= 0 ? y : y - 399) / 400;
	yoe = y - era * 400;
	doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
	doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
	return era * 146097 + doe - 719468;
}

/* last Sunday of the month (March or October: 31 days), in days since 1970 */
static long sched_last_sunday(int y, int m)
{
	long d = sched_days(y, m, 31);
	return d - (d + 4) % 7;	/* 1970-01-01 was a Thursday: (d + 4) % 7 == 0 is a Sunday */
}

/* EU summer time: from the last Sunday of March to the last of October, at 01:00 UTC.
 * Compared in minutes and days, so that nothing overflows 32 bits up to 2106. */
int sched_eu_dst(unsigned long unix_time)
{
	unsigned long day = unix_time / 86400UL, min = unix_time / 60UL, start, end;
	int y = 1970 + (int)(unix_time / 31556952UL);
	if (day < (unsigned long)sched_days(y, 1, 1)) y--;
	else if (day >= (unsigned long)sched_days(y + 1, 1, 1)) y++;
	start = (unsigned long)sched_last_sunday(y, 3) * 1440UL + 60UL;
	end = (unsigned long)sched_last_sunday(y, 10) * 1440UL + 60UL;
	return min >= start && min < end;
}

/* Scheduled restart sent to the mon thread and not refused. mon refuses a restart while the
 * firmware install is incomplete (init/mon_task.c) and then calls sched_reboot_refused(): the
 * restart is tried again at the next due time (sched_due is true once, never twice in the
 * same minute, so this does not repeat within the minute). While it is sent and not refused
 * it is not sent again: mon_snd_cmd keeps a restart that does not fit in the mailbox. */
static volatile int sched_reboot_sent;

/* No scheduled restart before this uptime (10 ms ticks): when summer time ends the same local
 * hour comes again, about an hour after a restart made in it (and the sent flag is lost). */
#define SCHED_REBOOT_MIN_TICKS (65 * 60 * 100)

int sched_reboot_uptime_ok(unsigned long long uptime)
{
	return uptime > SCHED_REBOOT_MIN_TICKS;
}

int sched_reboot_due(int last, int now, int at)
{
	return !sched_reboot_sent && sched_due(last, now, at);
}

void sched_reboot_mark_sent(void)
{
	sched_reboot_sent = 1;
}

void sched_reboot_refused(void)
{
	sched_reboot_sent = 0;
}

#ifndef SCHED_HOST_TEST
extern int CFG_get_str(int id, char *val);
extern cyg_bool_t netif_down(const char *intf);
extern cyg_bool_t netif_up(const char *intf);
extern unsigned long wg_ecos_unix_time(int sync);

static const int sched_ids[6] = { CFG_SYS_NET2_SCHED, CFG_SYS_NET3_SCHED, CFG_SYS_NET4_SCHED, CFG_SYS_NET5_SCHED, CFG_SYS_NET6_SCHED, CFG_SYS_NET7_SCHED };
static signed char off_now[6]; /* 1: turned off by the schedule */

/* off_now and the interfaces of networks 2..7 are changed by the sched, web server, group and
 * Wi-Fi start threads: one at a time. Lock order: the settings lock (group_cfg_lock) comes BEFORE
 * this mutex; this mutex is a leaf: no other mutex is taken while holding it (CFG_get_str only
 * takes the short scheduler lock, netif_up/down the driver's own locks). Created on first use. */
static cyg_mutex_t sched_net_mx;
static int sched_net_mx_ok;

static void sched_net_lock(void)
{
	cyg_scheduler_lock();
	if (!sched_net_mx_ok) {
		cyg_mutex_init(&sched_net_mx);
		sched_net_mx_ok = 1;
	}
	cyg_scheduler_unlock();
	cyg_mutex_lock(&sched_net_mx);
}

int sched_tz(void);

/* 1: network n (2..7) is off now (schedule or switched off on the page) */
int sched_is_off(int n) { return n >= 2 && n <= 7 ? off_now[n - 2] : 0; }

/* The Wi-Fi start brings every network up whatever it was: forget the state, so that the next
 * pass of sched_net_apply switches off again the ones that are off by schedule or on the page. */
void sched_net_reset(void)
{
	sched_net_lock();
	memset(off_now, 0, sizeof off_now);
	cyg_mutex_unlock(&sched_net_mx);
}

/* Networks 2..7 up or down now: switched off on the page (SYS_NET_OFF) or outside their
 * schedule. Called every 30 s and when the switches are saved. Without the time yet the
 * schedules are not applied, the switches are. */
static void sched_net_apply_locked(void)
{
	extern int wlan_net_off(int n);
	char v[CFG_STR_MAX_SZ + 1], bss[CFG_STR_MAX_SZ + 1], ifn[8];	/* CFG_get_str copies without a limit */
	unsigned long t = wg_ecos_unix_time(0);
	int n, count, now = 0, from, to, want, off;

	if (t)
		now = sched_minute(t, sched_tz());
	bss[0] = 0;
	CFG_get_str(CFG_WLN_BssidNum, bss);
	count = atoi(bss);
	for (n = 2; n <= 7; n++) {
		v[0] = 0;
		if (n <= count && t) CFG_get_str(sched_ids[n - 2], v);
		off = n <= count && wlan_net_off(n);
		want = n > count || (!off && (!v[0] || sched_parse(v, &from, &to) || sched_on(now, from, to)));
		if (want == !off_now[n - 2]) continue;
		snprintf(ifn, sizeof ifn, "ra%d", n - 1);
		if (want) netif_up(ifn); else netif_down(ifn);
		off_now[n - 2] = (signed char)!want;
		if (off)
			diag_printf("sched: network %d switched off\n", n);
		else
			diag_printf("sched: network %d %s (%02d:%02d local)\n", n, want ? "on" : "off by schedule", now / 60, now % 60);
	}
}

void sched_net_apply(void)
{
	sched_net_lock();
	sched_net_apply_locked();
	cyg_mutex_unlock(&sched_net_mx);
}

/* LEDs off now (page: System > LEDs): -1 until the first call */
static int led_dark_now = -1;
int sched_led_off_now(void) { return led_dark_now == 1; }
/* button override: the setting's own state when a button switched the LEDs (-1: none) */
static int led_btn_base = -1;

/* LEDs off now by the setting SYS_LED alone (always, or inside its window) */
static int sched_led_setting_dark(void)
{
	char v[CFG_STR_MAX_SZ + 1];	/* CFG_get_str copies without a limit */
	unsigned long t = wg_ecos_unix_time(0);
	int mode, from, to;

	v[0] = 0;
	CFG_get_str(CFG_SYS_LED, v);
	if (sched_led_parse(v, &mode, &from, &to)) mode = 0;
	return sched_led_dark(mode, from, to, t ? sched_minute(t, sched_tz()) : 0, t != 0);
}

/* LEDs on or off as SYS_LED says now, and the LED functions SYS_LED1..5 (init/led_func.c:
 * while dark GPIO39..44 are GPIO inputs and the other LED pins are driven inactive).
 * Called at boot, every 30 s (after health_tick: fresh uplink and client state), when the
 * settings are saved and when `led test` ends. */
void sched_led_apply(void)
{
	extern void led_func_apply(int dark);
	extern int led_test_running(void);
	int dark;

	if (led_test_running()) return;	/* `led test` owns the pins: applied again when it ends */
	dark = sched_led_setting_dark();
	/* a button's "leds" action (init/btn_func.c) holds the opposite state until the setting
	 * itself changes state (window start or end, or a save that changes it) */
	if (led_btn_base >= 0 && dark != led_btn_base)
		led_btn_base = -1;
	if (led_btn_base >= 0)
		dark = !led_btn_base;
	if (dark != led_dark_now) {
		if (led_dark_now >= 0 || dark)
			diag_printf("sched: LEDs %s\n", dark ? "off" : "on");
		led_dark_now = dark;
	}
	led_func_apply(dark);
}

/* a button's "leds" action: the LEDs the other way round from the setting, or back to it */
void sched_led_toggle(void)
{
	led_btn_base = led_btn_base >= 0 ? -1 : sched_led_setting_dark();
	sched_led_apply();
}

/* SYS_TZ_OFFSET: fixed minutes from UTC ("-180") or "EU:<minutes>" with automatic EU summer time */
int sched_tz(void)
{
	char v[CFG_STR_MAX_SZ + 1];	/* CFG_get_str copies without a limit */
	int tz;
	v[0] = 0;
	CFG_get_str(CFG_SYS_TZ_OFFSET, v);
	if (!v[0]) return 0;	/* not set: UTC */
	if (!strncmp(v, "EU:", 3)) {
		unsigned long t = wg_ecos_unix_time(0);
		tz = atoi(v + 3);
		if (tz < -720 || tz > 840) return 0;
		return t && sched_eu_dst(t) ? tz + 60 : tz;
	}
	tz = atoi(v);
	return tz < -720 || tz > 840 ? 0 : tz;
}

static cyg_handle_t sched_handle;
static cyg_thread sched_obj;
/* 8 KB: this thread queries SNTP and sending goes through the network stack and the
 * Wi-Fi driver (which may also print errors); with 3 KB the stack overflowed into sched_obj,
 * just below in memory, with a TLBL crash under load (page reloaded repeatedly). */
static char sched_stack[8192];

static void sched_thread(cyg_addrword_t arg)
{
	int tries = 0, last_min = -1;
	(void)arg;
	for (;;) {
		char v[CFG_STR_MAX_SZ + 1];	/* CFG_get_str copies without a limit */
		unsigned long t;
		int now;
		cyg_thread_delay(3000);
		{
			/* supervision (init/health.c): watchdog, uplink, resources, events; also without the time */
			extern void health_tick(void);
			health_tick();
			/* the startup script thread's heap stack, once it has run (cli/cmd_boot.c) */
			extern void CLI_boot_reap(void);
			CLI_boot_reap();
		}
		/* while the time is unknown: SNTP on every round (30 s) in the first 10 minutes, then every 2 minutes */
		t = wg_ecos_unix_time(cyg_current_time() < 60000 || tries++ % 4 == 0);
		/* networks switched off on the page go down also before the time is known */
		sched_net_apply();
		{
			/* traffic rules with a time restriction (init/fw_rules.c) */
			extern void fw_rules_tick(void);
			fw_rules_tick();
		}
		/* LEDs off, always or in a window, and the LED functions (page: System > LEDs) */
		sched_led_apply();
		{
			/* static routes of the page whose gateway became reachable (init/static_rt.c) */
			extern void rt_routes_apply(void);
			rt_routes_apply();
		}
		if (!t) continue;
		{
			extern void health_clock_sync(void);
			health_clock_sync();
		}
		now = sched_minute(t, sched_tz());
		/* scheduled restart SYS_REBOOT_AT "HH:MM" (local time); not right after a start
		 * (sched_reboot_uptime_ok), so it does not repeat after the restart */
		v[0] = 0;
		CFG_get_str(CFG_SYS_REBOOT_AT, v);
		if (v[0] && sched_reboot_uptime_ok(cyg_current_time())) {
			/* a group member restarts some minutes after the shared time (init/group.c) */
			extern int group_reboot_minutes(void);
			int at = sched_hhmm(v);
			if (at >= 0)
				at = (at + group_reboot_minutes()) % 1440;
			if (sched_reboot_due(last_min, now, at)) {
				extern int ramboot_fw_incomplete(void);
				extern int ramboot_cal_incomplete(void);
				if (ramboot_fw_incomplete()) {
					/* the mon thread refuses a restart while the firmware install is incomplete
					 * (init/mon_task.c): not marked as sent, so the next day tries again
					 * (sched_due is true once per day, never twice in the same minute) */
					diag_printf(ramboot_cal_incomplete() ? "sched: scheduled restart refused (calibration restore incomplete; run ramboot cal-restore again)\n" :
						"sched: scheduled restart refused (firmware install incomplete)\n");
				} else {
					diag_printf("sched: scheduled restart (%s local)\n", v);
					/* once, until mon refuses it (an install may fail after this check) */
					sched_reboot_mark_sent();
					restart_reason_set(RR_SCHEDULED, 0);
					mon_snd_cmd(MON_CMD_REBOOT);
				}
			}
		}
		last_min = now;
	}
}

void sched_start(void)
{
	/* LEDs at boot: the night setting and the LED functions (the network is up) */
	sched_led_apply();
	cyg_thread_create(15, sched_thread, 0, "sched", sched_stack, sizeof sched_stack, &sched_handle, &sched_obj);
	cyg_thread_resume(sched_handle);
}
#endif
