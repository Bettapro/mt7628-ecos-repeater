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

/* The other retrieve states normally last milliseconds. A lost token, firmware event or clear
 * command leaves the client there, and without downlink, until something acts again. */
#define LVWR_PS_STUCK_TIMEOUT	1000
#define LVWR_PS_STUCK_NONE		0	/* nothing: other state, or not timed out */
#define LVWR_PS_STUCK_TOKENS	1	/* START_PS or GOING: send the tokens again */
#define LVWR_PS_STUCK_CLEAR		2	/* WAIT_EVENT: send the clear command again */

/*
	One second watch of a client. kind is what its current state asks for when it lasts too long.
	seen/since are the watch: the state found and when it was first found. They restart on any
	change of state, and after an action, so that it is repeated only after another full limit.
*/
static inline int lvwr_ps_stuck_action(int kind, unsigned char state, unsigned char *seen, unsigned int *since,
	unsigned int now, unsigned int limit)
{
	if (kind == LVWR_PS_STUCK_NONE) {
		*since = 0;
		return LVWR_PS_STUCK_NONE;
	}
	if (*since == 0 || *seen != state) {
		*seen = state;
		*since = lvwr_ps_stamp(now);
		return LVWR_PS_STUCK_NONE;
	}
	if (!lvwr_ps_timed_out(now, *since, limit))
		return LVWR_PS_STUCK_NONE;
	*since = 0;
	return kind;
}

/* After a DMA reset the first frames of the data ring are discarded. Not those of ring 1, which
 * carries the transmit status and the answers of the radio processor: its descriptors are emptied
 * with the DMA stopped, and parse_rx_packet_type checks the length of each buffer. */
static inline int lvwr_ps_rx_in_reset(int rx_reset, int ring)
{
	return rx_reset && ring == 0;
}

/* A frame of the RX ring is dropped. in_reset: after a DMA reset the first frames are discarded,
 * returns 1 once enough of them went by to start the recovery. Drops for lack of buffers are
 * not counted: the DMA was not reset and no client has to be recovered. */
static inline int lvwr_ps_rx_reset_drop(int in_reset, unsigned int *count)
{
	if (!in_reset || ++*count <= 10)
		return 0;
	*count = 0;
	return 1;
}

/* The ps_queue of the client is at its limit: the packet has to be dropped */
static inline int lvwr_ps_cap_hit(unsigned int number, unsigned int cap)
{
	return number >= cap;
}

/* At the limit the oldest packet of the same AC is dropped to take the new one (as Linux
 * mac80211 does). uapsd: the new one belongs to the U-APSD queues, left as they are; the other
 * arguments are the flags of the oldest packet: those frames are never dropped. */
static inline int lvwr_ps_droppable(int uapsd, int mgmt, int eapol, int dhcp, int wai)
{
	return !uapsd && !mgmt && !eapol && !dhcp && !wai;
}

/* Above this share of network clusters in use a sleeping client gets the small limit */
#define LVWR_PS_POOL_PCT		60
/* Above this one the pool is almost full: only a few packets for each sleeping client, so that
 * many of them cannot take the clusters that all the other traffic needs */
#define LVWR_PS_POOL_FULL_PCT	80
#define LVWR_PS_QUEUE_MIN		8

/* Limit of that queue from the clusters in use: high while the pool has room, low when it is
 * scarce or unknown (total 0), LVWR_PS_QUEUE_MIN when it is almost full. The limit only refuses
 * new packets: a queue already longer stays as it is. */
static inline unsigned int lvwr_ps_queue_cap(unsigned int used, unsigned int total, unsigned int low, unsigned int high)
{
	if (total == 0)
		return low;
	if (used * 100 >= total * LVWR_PS_POOL_FULL_PCT)
		return LVWR_PS_QUEUE_MIN;
	if (used * 100 >= total * LVWR_PS_POOL_PCT)
		return low;
	return high;
}

#ifndef LVWR_PS_HOST_TEST
/* tcpip/os/support.c: constant time and no lock, it is called for every packet */
extern void net_cl_usage(unsigned int *used, unsigned int *total);

static inline unsigned int lvwr_ps_queue_limit(void)
{
	unsigned int used, total;

	net_cl_usage(&used, &total);
	return lvwr_ps_queue_cap(used, total, LVWR_PS_QUEUE_MAX, MAX_PACKETS_IN_PS_QUEUE);
}
#endif

#endif /* __LVWR_PS_DIAG_H__ */
