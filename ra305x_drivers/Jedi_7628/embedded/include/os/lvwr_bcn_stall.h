/*
	LV-WR01M: blocked beacons, pure decision logic (BW095).

	A beacon whose transmit status never comes is flushed by APCheckBcnQHandler. Isolated flushes
	are normal (the most seen on a working unit is 13 in 5 minutes); when the transmitter is stuck
	they go on at 1.0-1.6 per second for as long as it lasts, all networks together. So the RATE is
	watched, and a radio reset is asked only above it.

	Helpers work on numbers only, so tools/bcn_stall_test.c can run them on the host.
	Times are system ticks (100 Hz), compared with unsigned wraparound.
*/
#ifndef __LVWR_BCN_STALL_H__
#define __LVWR_BCN_STALL_H__

/* More than this many flushes in one window: more than twice the 13 of a working unit even if they
 * all came in the same minute, half of the 60 that the slowest stall seen makes in a minute */
#define LVWR_STALL_WINDOW		6000	/* 60 s */
#define LVWR_STALL_FLUSHES		30

/* Between two resets asked for the beacons: long enough to see whether the last one worked. After
 * LVWR_STALL_RESETS_FEW with no effect others hardly help, and each one drops the frames in flight */
#define LVWR_STALL_RESET_GAP		6000	/* 60 s */
#define LVWR_STALL_RESETS_FEW		2
#define LVWR_STALL_RESET_GAP_LONG	30000	/* 5 min */

/* The stall is over, and its resets are forgotten, after this long below the rate */
#define LVWR_STALL_CLEAR		60000	/* 10 min */

#define LVWR_STALL_LOG_GAP		6000	/* at most one log line a minute */

/* what the caller has to do (bits) */
#define LVWR_STALL_DO_LOG		1
#define LVWR_STALL_DO_RESET		2

struct lvwr_bcn_stall {
	unsigned int start;		/* start of the window */
	unsigned int base;		/* flushes at the start of the window */
	unsigned int last_bad;		/* last time above the rate */
	unsigned int last_reset;
	unsigned int last_log;
	unsigned int resets;		/* resets asked during this stall */
	unsigned int worked;		/* those followed by a whole window below the rate */
	unsigned int failed;		/* the others: the beacons stayed blocked */
	unsigned char on;		/* above the rate now (until a whole window below it) */
	unsigned char did_reset;	/* last_reset is valid */
	unsigned char did_log;		/* last_log is valid */
};

/* One round. flushes: total of all the networks since start; asked: network 1 asks for a reset by
 * itself (beacon not taken by the DMA, or no transmit status for seconds). Returns LVWR_STALL_DO_* */
static inline int lvwr_bcn_stall_tick(struct lvwr_bcn_stall *s, unsigned int flushes, int asked, unsigned int now)
{
	int act = 0;

	if (flushes < s->base) {	/* counters started again */
		s->base = flushes;
		s->start = now;
	}
	if (asked || flushes - s->base > LVWR_STALL_FLUSHES) {
		s->on = 1;
		s->failed = s->resets - s->worked;
		s->last_bad = now;
		s->base = flushes;
		s->start = now;
		if (!s->did_log || now - s->last_log >= LVWR_STALL_LOG_GAP) {
			s->did_log = 1;
			s->last_log = now;
			act |= LVWR_STALL_DO_LOG;
		}
		if (!s->did_reset || now - s->last_reset >=
			(s->resets < LVWR_STALL_RESETS_FEW ? LVWR_STALL_RESET_GAP : LVWR_STALL_RESET_GAP_LONG)) {
			s->did_reset = 1;
			s->last_reset = now;
			s->resets++;
			act |= LVWR_STALL_DO_RESET;
		}
	} else if (now - s->start >= LVWR_STALL_WINDOW) {
		s->on = 0;
		s->worked = s->resets;
		s->failed = 0;
		s->base = flushes;
		s->start = now;
	}
	if (s->resets && !s->on && now - s->last_bad >= LVWR_STALL_CLEAR)
		s->resets = s->worked = s->failed = 0;
	return act;
}

/* Blocked now? Not when the rounds stopped meanwhile (radio off): nobody measures it any more */
static inline int lvwr_bcn_stall_blocked(const struct lvwr_bcn_stall *s, unsigned int now)
{
	return s->on && now - s->last_bad < 2 * LVWR_STALL_WINDOW;
}

#endif /* __LVWR_BCN_STALL_H__ */
