/*
 * CPU load (LV-WR01M): from the time the idle thread spends asleep in WAIT.
 *
 * The idle loop (packages/hal/mips/arch/v3_0/src/hal_misc.c) adds to
 * hal_idle_cycles the CP0 Count cycles spent in WAIT; Count runs at a fixed rate
 * and restarts at every 10 ms tick (cyg_hal_clock_period cycles per tick). An
 * alarm every 100 ms turns the idle cycles of those 10 ticks into a load and
 * keeps:
 *  - the load of the last second and of the last 10 seconds (the Status page),
 *  - averages over 1, 5 and 15 minutes, updated every second with the same
 *    exponential decay as the Linux load average (the figures are a percentage of
 *    the CPU, not the number of runnable tasks Linux shows). Until a window is full
 *    its average is the plain mean of the seconds so far.
 * Measuring costs a few instructions per tick and always runs; the previous
 * measurement used a busy thread that took the idle time it measured.
 */
#include <cyg/kernel/kapi.h>
#include <cyg/infra/diag.h>
#include <cyg/hal/hal_intr.h>
#include <pkgconf/system.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <cli_cmd.h>

extern volatile cyg_uint32 hal_idle_cycles;	/* hal_misc.c */
extern volatile cyg_uint32 hal_idle_waits, hal_idle_short;
extern volatile int hal_idle_wii;
extern cyg_uint32 idle_thread_loops[];	/* kernel: idle loop iterations */

/* fixed point as the Linux load average: 11 bits, decay per 1 s sample */
#define LA_SHIFT	11
#define LA_ONE		(1 << LA_SHIFT)
#define LA_EXP_1	2014	/* 2048 * exp(-1/60) */
#define LA_EXP_5	2041	/* 2048 * exp(-1/300) */
#define LA_EXP_15	2046	/* 2048 * exp(-1/900) */

static cyg_alarm cpuload_alarm_obj;
static cyg_handle_t cpuload_alarm_h;
static cyg_uint32 last_idle;
static unsigned int win[10];			/* per-mille load of the last ten 100 ms slots */
static unsigned int win_pos, samples;		/* samples: 100 ms slots since the start */
static unsigned int load_1s, load_10s;		/* per mille */
static unsigned long avg[3];			/* 1, 5, 15 min: per mille << LA_SHIFT */
static unsigned int avg_n;			/* seconds in the averages, stops at LA_ONE */
static unsigned int sec_sum, sec_n;		/* the current second, for the averages */
static unsigned long acc_10s;			/* sum of the last 100 slots */
static unsigned short hist[100];		/* the last 100 slots (10 s) */
static unsigned int hist_pos;
/* per second, for the console: WAITs, short WAITs, idle loops */
static cyg_uint32 d_waits, d_short, d_loops, d_last_w, d_last_s, d_last_l;

/* The average with its n-th one-second sample x (both << LA_SHIFT, n from 1); e is the decay of
 * the window. The new sample weighs the larger of 1/n (plain mean: the first seconds, busy with
 * the start, do not stay as a seed) and (LA_ONE - e) / LA_ONE (the normal decay) */
static unsigned long cpuload_avg(unsigned long old, unsigned long x, unsigned int n, unsigned int e)
{
	if (n <= 1)
		return x;
	if (n < LA_ONE && n * (LA_ONE - e) < LA_ONE)
		return (unsigned long)(((cyg_uint64)old * (n - 1) + x) / n);
	return (unsigned long)(((cyg_uint64)old * e + (cyg_uint64)x * (LA_ONE - e)) >> LA_SHIFT);
}

/* alarm (DSR context, scheduler locked): every 10 ticks */
static void cpuload_tick(cyg_handle_t alarm, cyg_addrword_t data)
{
	cyg_uint32 now = hal_idle_cycles, idle = now - last_idle;
	cyg_uint64 span = (cyg_uint64)(cyg_uint32)cyg_hal_clock_period * 10;
	unsigned int busy, i, s;

	(void)alarm; (void)data;
	last_idle = now;
	if (!span)
		return;
	if ((cyg_uint64)idle > span)
		idle = (cyg_uint32)span;
	busy = 1000 - (unsigned int)((cyg_uint64)idle * 1000 / span);
	samples++;

	win[win_pos] = busy;
	win_pos = (win_pos + 1) % 10;
	for (i = 0, s = 0; i < 10; i++)
		s += win[i];
	load_1s = s / 10;

	acc_10s += busy;
	acc_10s -= hist[hist_pos];
	hist[hist_pos] = (unsigned short)busy;
	hist_pos = (hist_pos + 1) % 100;
	load_10s = (unsigned int)(acc_10s / (samples < 100 ? samples : 100));

	sec_sum += busy;
	if (++sec_n == 10) {
		unsigned long x = (unsigned long)(sec_sum / 10) << LA_SHIFT;
		static const unsigned int e[3] = { LA_EXP_1, LA_EXP_5, LA_EXP_15 };
		if (avg_n < LA_ONE)
			avg_n++;
		for (i = 0; i < 3; i++)
			avg[i] = cpuload_avg(avg[i], x, avg_n, e[i]);
		sec_sum = sec_n = 0;
		d_waits = hal_idle_waits - d_last_w; d_last_w = hal_idle_waits;
		d_short = hal_idle_short - d_last_s; d_last_s = hal_idle_short;
		d_loops = idle_thread_loops[0] - d_last_l; d_last_l = idle_thread_loops[0];
	}
}

void ra35xx_cpuload_init(void)
{
	cyg_handle_t counter;

	last_idle = hal_idle_cycles;
	cyg_clock_to_counter(cyg_real_time_clock(), &counter);
	cyg_alarm_create(counter, cpuload_tick, 0, &cpuload_alarm_h, &cpuload_alarm_obj);
	cyg_alarm_initialize(cpuload_alarm_h, cyg_current_time() + 10, 10);
	cyg_alarm_enable(cpuload_alarm_h);
}

/* CPU load for the status page in percent: last second and last 10 seconds.
 * Returns 0, or -1 during the first second after the start (no value yet). */
int cpuload_web(unsigned int *l1s, unsigned int *l10s)
{
	unsigned int a, b, n;
	cyg_scheduler_lock();
	a = load_1s; b = load_10s; n = samples;
	cyg_scheduler_unlock();
	*l1s = (a + 5) / 10;
	*l10s = (b + 5) / 10;
	return n >= 10 ? 0 : -1;
}

/* Averages over 1, 5 and 15 minutes in tenths of a percent (0-1000). */
void cpuload_averages(unsigned int *m1, unsigned int *m5, unsigned int *m15)
{
	unsigned long a[3];
	cyg_scheduler_lock();
	memcpy(a, avg, sizeof a);
	cyg_scheduler_unlock();
	*m1 = (unsigned int)((a[0] + LA_ONE / 2) >> LA_SHIFT);
	*m5 = (unsigned int)((a[1] + LA_ONE / 2) >> LA_SHIFT);
	*m15 = (unsigned int)((a[2] + LA_ONE / 2) >> LA_SHIFT);
}

/* console: "cpuload" prints the current figures once (start/stop kept as aliases) */
void cpuload_cmd(int argc, char *argv[])
{
	unsigned int l1, l10, m1, m5, m15;
	(void)argc; (void)argv;
	cpuload_web(&l1, &l10);
	cpuload_averages(&m1, &m5, &m15);
	diag_printf("cpuload: 1 s %u%%, 10 s %u%%, 1 min %u.%u%%, 5 min %u.%u%%, 15 min %u.%u%%\r\n",
		l1, l10, m1 / 10, m1 % 10, m5 / 10, m5 % 10, m15 / 10, m15 % 10);
	diag_printf("idle: %u WAIT/s (%u shorter than 7 us), %u idle loops/s, Config7.WII %d, %u Count cycles per tick\r\n",
		(unsigned)d_waits, (unsigned)d_short, (unsigned)d_loops, hal_idle_wii, (unsigned)cyg_hal_clock_period);
}
