/* Reason for the last restart, kept in a 16-byte record in RAM (no flash writes).
 * A second record holds the registers of a crash (struct restart_crash).
 *
 * The record lives in an area reserved by the linker script (restart_reason_area, see
 * arch/mips/target.ld.tmp), outside the BSS that the start-up code clears and outside the heap.
 * Whoever knows why the device restarts calls restart_reason_set() just before the restart;
 * main() calls restart_reason_take() once, which reads the record and re-arms it as "running".
 * A record found in the "running" state means the previous run ended without announcing
 * itself (crash, hardware watchdog, reset); an invalid record means power on or a RAM that
 * did not survive. */
#ifndef RESTART_REASON_H
#define RESTART_REASON_H

/* reasons that can be announced (restart_reason_set) */
#define RR_REQUESTED	1	/* restart asked from the page, the CLI or a configuration change */
#define RR_SCHEDULED	2	/* daily restart (init/sched.c) */
#define RR_RAM_TEST	3	/* "Test in RAM": direct jump into the new image */
#define RR_WATCHDOG	4	/* a watched thread stopped answering; detail = bit mask of the threads */
#define RR_BUTTON	5	/* reset button; detail = 1 for factory defaults */
#define RR_GROUP	6	/* restart command from the group controller */
#define RR_INSTALL	7	/* end of a firmware installation */
#define RR_UPLINK	8	/* no main router for too long (SYS_UPLINK_WD) */
#define RR_SOCKETS	9	/* no free socket for too long (init/health.c) */
#define RR_WG		10	/* WireGuard watchdog: no session for too long (SYS_WG_WATCHDOG); detail = minutes */
#define RR_RAM_TRIAL	11	/* RAM trial without main router: back to the flash (init/health.c) */
#define RR_RADIO	12	/* the Wi-Fi radio reset keeps failing, or does not cure blocked beacons (init/health.c); detail = failures or resets */
#define RR_LAST_SET	12
/* reasons derived at start-up (never stored) */
#define RR_UNANNOUNCED	13	/* record still "running": crash, hardware watchdog or reset */
#define RR_POWER_ON	14	/* no valid record: power on, power loss or RAM not preserved */

void restart_reason_set(int reason, int detail);
/* announces reason only if nothing was announced yet (the record is still "running") */
void restart_reason_default(int reason);
/* the restart was refused: back to "running" */
void restart_reason_cancel(void);
/* reads the record of the previous run and re-arms it; call once at the start of main() */
int restart_reason_take(int *detail);
/* the value read by restart_reason_take() (RR_POWER_ON before that) */
int restart_reason_last(int *detail);
const char *restart_reason_text(int reason);

/* Registers of a CPU exception, kept in the same reserved area (second cache line) */
struct restart_crash {
	unsigned int except, pc, ra, cause, badvaddr;
};

/* called first thing by the exception handler (HAL var_misc.c): plain stores only, no lock and
 * no allocation. A record already there is kept: it is the first fault, not one of the dump */
void restart_crash_save(unsigned int except, unsigned int pc, unsigned int ra,
	unsigned int cause, unsigned int badvaddr);
/* 1 and the registers when the previous run ended in an exception (read by restart_reason_take) */
int restart_crash_last(struct restart_crash *c);

#endif
