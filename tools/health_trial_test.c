/* Host test for the return of a RAM trial without uplink (init/health.c, health_ram_trial and
 * health_uplink) and for the NAT usage counters (ipfilter/ip_nat.c, nat_usage). The code is cut
 * from the sources by tools/test_wifi_ui.py and pasted at IMPLEMENTATION. Every scenario runs in
 * its own process: the functions keep state in static variables. */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
#include <restart_reason.h>
#include <wifi_clients.h>

#define CFG_STR_MAX_SZ		256
#define CFG_WLN_ApCliEnable	1
#define CFG_SYS_UPLINK_WD	2
#define MON_CMD_REBOOT		3
#define HIST_MAX		4
#define TF_FW_FIRST		0x50000U

typedef unsigned int cyg_flashaddr_t;

static const unsigned int sys_build_time = 1000000;
static unsigned char flash_head[12];
static int flash_error, reboots, reason, last, apcli = 1, linked;
static char uplink_wd[8] = "0", last_event[120];
static int hist_rssi[HIST_MAX], hist_next, hist_count, led_uplink_up, led_rssi, grp_rate, grp_channel;
static unsigned short hist_rate[HIST_MAX];

static int cyg_flash_read(unsigned int addr, void *buf, unsigned int len, cyg_flashaddr_t *err)
{
	(void)err;
	assert(addr == TF_FW_FIRST && len == sizeof(flash_head));
	memcpy(buf, flash_head, len);
	return flash_error;
}

int restart_reason_last(int *detail) { (void)detail; return last; }
void restart_reason_set(int r, int detail) { (void)detail; reason = r; }
static int renews;
static unsigned char router = 1;	/* last byte of the uplink's BSSID */
void DHCPC_uplink_up(void) { renews++; }
static void mon_snd_cmd(int cmd) { assert(cmd == MON_CMD_REBOOT); reboots++; }

static void CFG_get_str(int id, char *val)
{
	strcpy(val, id == CFG_WLN_ApCliEnable ? (apcli ? "1" : "0") : uplink_wd);
}

int wifi_ui_get_uplink(void *dev, struct wifi_ui_uplink *u)
{
	(void)dev;
	memset(u, 0, sizeof(*u));
	u->bssid[5] = router;
	return linked;
}

static void health_event(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(last_event, sizeof(last_event), fmt, ap);
	va_end(ap);
}

static struct {
	unsigned long ns_inuse, ns_maxuse, ns_memfail, ns_badnat;
} nat_stats;

/* IMPLEMENTATION */

/* uImage header: magic and time of creation */
static void flash_image(unsigned int made)
{
	memset(flash_head, 0, sizeof(flash_head));
	memcpy(flash_head, "\x27\x05\x19\x56", 4);
	flash_head[8] = made >> 24;
	flash_head[9] = made >> 16;
	flash_head[10] = made >> 8;
	flash_head[11] = made;
}

/* 30 s rounds from the start to 'until'; the uplink is up only in the round at 'up_at' */
static void rounds(unsigned long until, unsigned long up_at)
{
	unsigned long t;

	for (t = 30; t <= until; t += 30) {
		linked = t == up_at;
		health_uplink(&linked, t);
	}
}

#define SCENARIO(...) do { if (!fork()) { __VA_ARGS__; exit(0); } \
	wait(&status); assert(WIFEXITED(status) && !WEXITSTATUS(status)); } while (0)

int main(void)
{
	int status;

	/* the flash firmware itself: built shortly before its header. No trial restart */
	SCENARIO(flash_image(sys_build_time + 40); rounds(3570, 0); assert(!reboots));
	/* an image other than the one in flash (newer or older): back after 10 minutes, even with
	 * the uplink watchdog off and in the first hour */
	SCENARIO(flash_image(sys_build_time - 90000); rounds(570, 0); assert(!reboots);
		rounds(600, 0); assert(reboots == 1 && reason == RR_RAM_TRIAL);
		assert(!strcmp(last_event, "Restarting: RAM trial, no main router for 10 min, back to the flash firmware"));
		assert(strlen(last_event) < 96);
		health_uplink(&linked, 630); assert(reboots == 1));
	SCENARIO(flash_image(sys_build_time + 90000); rounds(600, 0); assert(reboots == 1));
	/* announced as a RAM trial: also when the build time matches */
	SCENARIO(last = RR_RAM_TEST; flash_image(sys_build_time + 40); rounds(600, 0); assert(reboots == 1));
	/* this return was the last restart: not again, or an installed image taken for a trial
	 * would restart for ever. The uplink watchdog still works */
	SCENARIO(last = RR_RAM_TRIAL; flash_image(sys_build_time - 90000); rounds(3570, 0); assert(!reboots));
	SCENARIO(last = RR_UPLINK; flash_image(sys_build_time - 90000); rounds(600, 0); assert(reboots == 1));
	SCENARIO(uplink_wd[0] = 0; last = RR_RAM_TRIAL; flash_image(sys_build_time - 90000); rounds(3600, 0);
		assert(reboots == 1 && reason == RR_UPLINK));
	/* the uplink was there once: not a failed trial */
	SCENARIO(last = RR_RAM_TEST; flash_image(sys_build_time - 90000); rounds(3570, 300); assert(!reboots));
	/* the address is asked again when the uplink comes back: not for one already there at the start */
	SCENARIO(rounds(30, 30); assert(!renews));
	SCENARIO(rounds(60, 30); assert(!renews); linked = 1; health_uplink(&linked, 90); assert(renews == 1);
		health_uplink(&linked, 120); assert(renews == 1));
	/* another router with no round without a link: asked once, also after a lost link */
	SCENARIO(rounds(30, 30); assert(!renews); router = 2; health_uplink(&linked, 60); assert(renews == 1);
		health_uplink(&linked, 90); assert(renews == 1);
		linked = 0; health_uplink(&linked, 120); linked = 1; router = 3; health_uplink(&linked, 150);
		assert(renews == 2); health_uplink(&linked, 180); assert(renews == 2));
	/* no Wi-Fi uplink configured */
	SCENARIO(apcli = 0; last = RR_RAM_TEST; flash_image(sys_build_time - 90000); rounds(3570, 0); assert(!reboots));
	/* no firmware to go back to (install interrupted), or the flash cannot be read */
	SCENARIO(last = RR_RAM_TEST; flash_image(0); flash_head[0] = 0xff; rounds(3570, 0); assert(!reboots));
	SCENARIO(last = RR_RAM_TEST; flash_image(0); flash_error = 1; rounds(3570, 0); assert(!reboots));
	/* the normal uplink watchdog is unchanged: not before the first hour */
	SCENARIO(uplink_wd[0] = 0; flash_image(sys_build_time + 40); rounds(3570, 0); assert(!reboots);
		rounds(3600, 0); assert(reboots == 1));

	{
		unsigned long inuse, maxuse, refused;

		nat_stats.ns_inuse = 5;
		nat_stats.ns_maxuse = 9;
		nat_stats.ns_memfail = 2;
		nat_stats.ns_badnat = 3;
		nat_usage(&inuse, &maxuse, &refused);
		assert(inuse == 5 && maxuse == 9 && refused == 5);
	}
	puts("PASS: a RAM trial without uplink returns to the flash firmware; NAT usage counters");
	return 0;
}
