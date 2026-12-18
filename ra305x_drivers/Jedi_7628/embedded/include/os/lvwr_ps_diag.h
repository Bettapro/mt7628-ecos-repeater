/*
	LV-WR01M 3.6.23: power save retrieve queue (apps_cr_q), pure helpers.

	A client that goes to sleep is queued in apps_cr_q when the firmware mailbox (CR 0x817c)
	is busy, and it is retrieved when the mailbox frees up. Helpers here work on plain arrays
	and numbers only, so tools/ps_fifo_test.c can run them on the host (-DLVWR_PS_HOST_TEST).

	The FIFO is the one of struct tx_swq_fifo: swq[] holds a wcid (1..127) or 0 for a free slot,
	enq is the next slot to fill, deq is the head. Empty = swq[deq] == 0; full = swq[enq] != 0.
	Removing a client from the middle leaves a hole (a 0 between deq and enq).
*/
#ifndef __LVWR_PS_DIAG_H__
#define __LVWR_PS_DIAG_H__

/* A client waits at most this long in APPS_RETRIEVE_CR_PADDING (ticks, 100 Hz) */
#define LVWR_PS_CR_TIMEOUT		1000

/* Moves the head over the holes; returns the wcid at the head, 0 when the FIFO is empty */
static inline unsigned int lvwr_ps_fifo_head(unsigned char *swq, unsigned int len, unsigned int *deq, unsigned int enq)
{
	while (swq[*deq] == 0 && *deq != enq)
		*deq = (*deq + 1) % len;
	return swq[*deq];
}

/* Takes the head out */
static inline void lvwr_ps_fifo_pop(unsigned char *swq, unsigned int len, unsigned int *deq)
{
	swq[*deq] = 0;
	*deq = (*deq + 1) % len;
}

/* Moves the head behind the other clients; returns 1 when moved, 0 when it could not be (FIFO empty or inconsistent) */
static inline int lvwr_ps_fifo_rotate(unsigned char *swq, unsigned int len, unsigned int *deq, unsigned int *enq)
{
	unsigned char w = swq[*deq];

	if (w == 0)
		return 0;
	swq[*deq] = 0;
	if (swq[*enq] != 0) {
		swq[*deq] = w;
		return 0;
	}
	*deq = (*deq + 1) % len;
	swq[*enq] = w;
	*enq = (*enq + 1) % len;
	return 1;
}

/* Clears the entries of wcid (leaves holes); returns how many were cleared */
static inline unsigned int lvwr_ps_fifo_remove(unsigned char *swq, unsigned int len, unsigned int wcid)
{
	unsigned int i, n = 0;

	for (i = 0; i < len; i++) {
		if (swq[i] == wcid) {
			swq[i] = 0;
			n++;
		}
	}
	return n;
}

/* 0 is "not waiting", so a stamp is never 0 */
static inline unsigned int lvwr_ps_stamp(unsigned int now)
{
	return now ? now : 1;
}

/* Time based on unsigned wraparound; since == 0 means not waiting */
static inline int lvwr_ps_timed_out(unsigned int now, unsigned int since, unsigned int limit)
{
	return since != 0 && (unsigned int)(now - since) >= limit;
}

/* What the tick does with a client waiting in APPS_RETRIEVE_CR_PADDING */
#define LVWR_PS_TO_NONE		0	/* nothing: not padding, or not timed out */
#define LVWR_PS_TO_LEGACY	1	/* still asleep: legacy power save (state DONE) */
#define LVWR_PS_TO_ACTIVE	2	/* woke up meanwhile: back to IDLE and poll */

static inline int lvwr_ps_cr_timeout_action(int padding, int active, unsigned int now, unsigned int since, unsigned int limit)
{
	if (!padding || !lvwr_ps_timed_out(now, since, limit))
		return LVWR_PS_TO_NONE;
	return active ? LVWR_PS_TO_ACTIVE : LVWR_PS_TO_LEGACY;
}

/* The ps_queue of the client is at its limit: the packet has to be dropped */
static inline int lvwr_ps_cap_hit(unsigned int number, unsigned int cap)
{
	return number >= cap;
}

#endif /* __LVWR_PS_DIAG_H__ */
