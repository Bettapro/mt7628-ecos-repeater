/* Host test of mon_reboot_allowed (init/mon_task.c): a restart waits for a running firmware
 * install and is refused when the firmware area was left incomplete. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define WD_MON 3
static int busy, incomplete, fed, delays, refused, events, logs;
static int cal, cal_advice, fw_advice;
static int ramboot_flash_busy(void) { return busy > 0; }
static int ramboot_fw_incomplete(void) { return incomplete; }
static int ramboot_cal_incomplete(void) { return cal; }
static void wd_alive(int id) { assert(id == WD_MON); fed++; }
/* each wait brings the running install one step closer to its end */
static void cyg_thread_delay(int ticks) { assert(ticks == 10 && busy > 0); delays++; busy--; }
static void sched_reboot_refused(void) { refused++; }
static void health_event(const char *text) { assert(strstr(text, "incomplete")); events++; }
static void diag_printf(const char *format, ...)
{
	cal_advice += strstr(format, "run ramboot cal-restore again") != NULL;
	fw_advice += strstr(format, "install the firmware again") != NULL;
	logs++;
}

/* IMPLEMENTATION */

static void reset(int b, int i) { busy = b; incomplete = i; fed = delays = refused = events = logs = cal = cal_advice = fw_advice = 0; }

int main(void)
{
	/* allowed: nothing is waited for, logged or recorded */
	reset(0, 0);
	assert(mon_reboot_allowed() == 1 && !fed && !delays && !refused && !events && !logs);
	/* allowed after the running install ends, feeding the thread watchdog meanwhile */
	reset(500, 0);
	assert(mon_reboot_allowed() == 1 && delays == 500 && fed == 500 && logs == 1 && !refused && !events);
	/* refused: the last install did not complete */
	reset(0, 1);
	assert(mon_reboot_allowed() == 0 && refused == 1 && events == 1 && !delays);
	/* refused after waiting for an install that then failed */
	reset(3, 1);
	assert(mon_reboot_allowed() == 0 && delays == 3 && fed == 3 && refused == 1 && events == 1);
	assert(fw_advice == 1 && !cal_advice);
	/* the calibration restore did not complete: its own remedy, not a firmware install */
	reset(0, 1);
	cal = 1;
	assert(mon_reboot_allowed() == 0 && refused == 1 && events == 1 && cal_advice == 1 && !fw_advice);
	puts("PASS: restart guard waits for a firmware install and refuses after an incomplete one");
	return 0;
}
