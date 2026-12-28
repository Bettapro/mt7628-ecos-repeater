/*
	LV-WR01M: blocked beacons, pure decision logic (BW095).

	A beacon whose transmit status never comes is flushed by APCheckBcnQHandler. Isolated flushes
	are normal (the most seen on a working unit is 13 in 5 minutes); when the transmitter is stuck
	they go on for as long as it lasts: 1.0-1.6 per second with two networks blocked all the time,
	11-15 per minute with one network or with a block that comes and goes. So the RATE is watched,
	over a short and a long window, and a radio reset is asked only above it.

	Only the time spent measuring counts: during a scan, for a few seconds after it, or with no
	network the clocks stand still (lvwr_bcn_stall_pause), and after rounds that stopped altogether
	(radio off) all is forgotten.

	Helpers work on numbers only, so tools/bcn_stall_test.c can run them on the host.
	Times are system ticks (100 Hz), compared with unsigned wraparound.
*/
#ifndef __LVWR_BCN_STALL_H__
#define __LVWR_BCN_STALL_H__

/* More than this many flushes in one short window: more than twice the 13 of a working unit even if
 * they all came in the same minute, half of the 60 that two blocked networks make in a minute */
#define LVWR_STALL_WINDOW		6000	/* 60 s */
#define LVWR_STALL_FLUSHES		30
/* or in one long window: three times the worst of a working unit, below the 55-75 of one network */
#define LVWR_STALL_SLOW_WINDOW		30000	/* 5 min */
#define LVWR_STALL_SLOW_FLUSHES		40

/* Between two resets: long enough to see whether the last one worked. After LVWR_STALL_RESETS_FEW
 * with no effect others hardly help for the rate, and each one drops the frames in flight. A reset
 * asked by the handler (stopped DMA, no transmit status) is never put off for the long gap */
#define LVWR_STALL_RESET_GAP		6000	/* 60 s */
#define LVWR_STALL_RESETS_FEW		2
#define LVWR_STALL_RESET_GAP_LONG	30000	/* 5 min */

/* Below the rate: the resets done count as successful after OK, and are forgotten after CLEAR */
#define LVWR_STALL_OK			30000	/* 5 min */
#define LVWR_STALL_CLEAR		60000	/* 10 min */

#define LVWR_STALL_LOG_GAP		6000	/* at most one log line a minute */
/* the MLME task runs every 100 ms: no round for this long means nobody was measuring */
#define LVWR_STALL_ROUNDS_GAP		1000	/* 10 s */
/* A beacon caught by a scan is flushed after it: the beacon handler flushes on the third beacon
 * period with no status and starts over every ten (about 1 s), so this is five of its cycles.
 * Scans repeated closer than this keep the detection suspended: better than a restart for nothing
 * while there is no main router */
#define LVWR_STALL_SCAN_HOLD		500	/* 5 s */

/* what the caller has to do (bits) */
#define LVWR_STALL_DO_LOG		1
#define LVWR_STALL_DO_RESET		2

struct lvwr_bcn_stall {
	unsigned int start;		/* start of the short window */
	unsigned int base;		/* flushes at the start of the short window */
	unsigned int start5;		/* the same for the long window */
	unsigned int base5;
	unsigned int last_tick;		/* last round */
	unsigned int last_flushes;	/* flushes at the last round */
	unsigned int last_bad;		/* last time above the rate */
	unsigned int last_reset;
	unsigned int last_log;
	unsigned int resets;		/* resets asked during this stall */
	unsigned int worked;		/* those followed by LVWR_STALL_OK below the rate */
	unsigned int failed;		/* the others: the beacons stayed blocked */
	unsigned char on;		/* above the rate (until LVWR_STALL_OK below it) */
	unsigned char ran;		/* last_tick is valid */
	unsigned char paused;		/* the last round did not measure */
	unsigned char did_reset;	/* last_reset is valid */
	unsigned char did_log;		/* last_log is valid */
	unsigned int last_scan;		/* last round that saw a scan */
	unsigned char scanned;		/* last_scan is valid */
};

/* Every round: 1 during a scan and for LVWR_STALL_SCAN_HOLD after it (the round must not measure) */
static inline int lvwr_bcn_stall_scan(struct lvwr_bcn_stall *s, int scanning, unsigned int now)
{
	if (scanning) {
		s->scanned = 1;
		s->last_scan = now;
	} else if (s->scanned && now - s->last_scan >= LVWR_STALL_SCAN_HOLD)
		s->scanned = 0;
	return s->scanned;
}

/* Beacons sent at a mark 60-120 s old, for the log only: to set against those expected */
struct lvwr_bcn_mark {
	unsigned int old_tx, old_at;	/* the reference */
	unsigned int new_tx, new_at;	/* the next one */
	unsigned int last;		/* last round */
};

/* a round that does not measure: the reference starts from here */
static inline void lvwr_bcn_mark_reset(struct lvwr_bcn_mark *m, unsigned int sent, unsigned int now)
{
	m->old_tx = m->new_tx = sent;
	m->old_at = m->new_at = m->last = now;
}

/* a round that measures; after rounds that stopped (radio off) the old marks mean nothing */
static inline void lvwr_bcn_mark_round(struct lvwr_bcn_mark *m, unsigned int sent, unsigned int now)
{
	if (now - m->last >= LVWR_STALL_ROUNDS_GAP) {
		lvwr_bcn_mark_reset(m, sent, now);
		return;
	}
	m->last = now;
	if (now - m->new_at >= LVWR_STALL_WINDOW) {
		m->old_tx = m->new_tx;
		m->old_at = m->new_at;
		m->new_tx = sent;
		m->new_at = now;
	}
}

/* What every round does first: counters that started again, rounds that stopped */
static inline void lvwr_bcn_stall_round(struct lvwr_bcn_stall *s, unsigned int flushes, unsigned int now)
{
	int stopped = s->ran && now - s->last_tick >= LVWR_STALL_ROUNDS_GAP;

	if (stopped)
		s->on = s->resets = s->worked = s->failed = 0;
	if (stopped || !s->ran || flushes < s->last_flushes) {
		s->base = s->base5 = s->last_flushes = flushes;
		s->start = s->start5 = s->last_tick = now;
		s->ran = 1;
	}
}

/* One round in which the beacons cannot be judged (scan, no network, detection off): neither the
 * time nor the flushes count */
static inline void lvwr_bcn_stall_pause(struct lvwr_bcn_stall *s, unsigned int flushes, unsigned int now)
{
	unsigned int d, n;

	lvwr_bcn_stall_round(s, flushes, now);
	d = now - s->last_tick;
	n = flushes - s->last_flushes;
	s->start += d;
	s->start5 += d;
	s->last_bad += d;
	s->base += n;
	s->base5 += n;
	s->last_tick = now;
	s->last_flushes = flushes;
	s->paused = 1;
}

/* One round. flushes: total of all the networks since start; asked: network 1 asks for a reset by
 * itself (beacon not taken by the DMA, or no transmit status for seconds). Returns LVWR_STALL_DO_* */
static inline int lvwr_bcn_stall_tick(struct lvwr_bcn_stall *s, unsigned int flushes, int asked, unsigned int now)
{
	int act = 0;

	lvwr_bcn_stall_round(s, flushes, now);
	s->paused = 0;
	s->last_tick = now;
	s->last_flushes = flushes;

	if ((s->on || s->resets) && now - s->last_bad >= LVWR_STALL_OK) {
		s->on = 0;
		s->worked = s->resets;
		s->failed = 0;
		if (now - s->last_bad >= LVWR_STALL_CLEAR)
			s->resets = s->worked = 0;
	}

	if (asked || flushes - s->base > LVWR_STALL_FLUSHES || flushes - s->base5 > LVWR_STALL_SLOW_FLUSHES) {
		s->on = 1;
		s->failed = s->resets - s->worked;
		s->last_bad = now;
		s->base = s->base5 = flushes;
		s->start = s->start5 = now;
		if (!s->did_log || now - s->last_log >= LVWR_STALL_LOG_GAP) {
			s->did_log = 1;
			s->last_log = now;
			act |= LVWR_STALL_DO_LOG;
		}
		if (!s->did_reset || now - s->last_reset >= (asked || s->resets < LVWR_STALL_RESETS_FEW ?
			LVWR_STALL_RESET_GAP : LVWR_STALL_RESET_GAP_LONG)) {
			s->did_reset = 1;
			s->last_reset = now;
			s->resets++;
			act |= LVWR_STALL_DO_RESET;
		}
		return act;
	}
	if (now - s->start >= LVWR_STALL_WINDOW) {
		s->base = flushes;
		s->start = now;
	}
	if (now - s->start5 >= LVWR_STALL_SLOW_WINDOW) {
		s->base5 = flushes;
		s->start5 = now;
	}
	return act;
}

/* Blocked now? Only when the last verdict is recent and the rounds are still measuring: not with
 * the radio off, during a scan or with no network */
static inline int lvwr_bcn_stall_blocked(const struct lvwr_bcn_stall *s, unsigned int now)
{
	return s->on && !s->paused && now - s->last_tick < LVWR_STALL_ROUNDS_GAP &&
		now - s->last_bad < 2 * LVWR_STALL_WINDOW;
}

#endif /* __LVWR_BCN_STALL_H__ */
