/*
	LV-WR01M: shared software TX FIFO (tx_swq[]) accounting, per client quota and frame
	priority, pure helpers. tools/lvwr_swq_test.c runs them on the host (-DLVWR_SWQ_HOST_TEST).

	tx_swq[q] is one FIFO per WMM class for all clients and the uplink. held[q][wcid] is the
	number of its slots that carry that wcid: every write and clear of a slot goes through
	put/take, so it stays right whatever happens to the station entry in the meantime.
*/
#ifndef __LVWR_SWQ_H__
#define __LVWR_SWQ_H__

#define LVWR_SWQ_QUEUES			4	/* BE, BK, VI, VO */
#define LVWR_SWQ_IDS			128	/* a FIFO slot holds a wcid 1..127 */
#define LVWR_SWQ_QUOTA			32	/* slots of one station while the FIFO is crowded */
#define LVWR_SWQ_QUOTA_UPLINK	64	/* the uplink entry carries many clients */
#define LVWR_SWQ_RESERVE		16	/* last free slots, kept for stations holding few */
#define LVWR_SWQ_FEW			8	/* below this a station may use the reserve */
#define LVWR_SWQ_PRIO_UP		6	/* user priority of the protocol frames (AC_VO) */

struct lvwr_swq_use {
	unsigned char held[LVWR_SWQ_QUEUES][LVWR_SWQ_IDS];
	unsigned short used[LVWR_SWQ_QUEUES];
};

struct lvwr_tx_stat {
	unsigned long full[LVWR_SWQ_QUEUES];	/* refused: no free slot */
	unsigned long quota[LVWR_SWQ_QUEUES];	/* refused: station over its quota or in the reserve */
	unsigned long prio;						/* EAPOL, DHCP and ARP among the refused */
	unsigned short peak[LVWR_SWQ_QUEUES];	/* most slots in use */
};

static inline void lvwr_swq_put(struct lvwr_swq_use *u, struct lvwr_tx_stat *st, unsigned int q, unsigned int wcid)
{
	if (q >= LVWR_SWQ_QUEUES || wcid >= LVWR_SWQ_IDS)
		return;
	u->held[q][wcid]++;
	u->used[q]++;
	if (u->used[q] > st->peak[q])
		st->peak[q] = u->used[q];
}

static inline void lvwr_swq_take(struct lvwr_swq_use *u, unsigned int q, unsigned int wcid)
{
	if (q >= LVWR_SWQ_QUEUES || wcid >= LVWR_SWQ_IDS || u->held[q][wcid] == 0)
		return;
	u->held[q][wcid]--;
	u->used[q]--;
}

/* 1: a data frame of this station must be refused.
 * Reserve: with LVWR_SWQ_RESERVE slots or less free, only a station holding less than
 * LVWR_SWQ_FEW gets in, so one station alone stops at len - LVWR_SWQ_RESERVE.
 * Quota: with more than half of the len slots in use, the share of a station shrinks from there
 * by 4 slots for each slot held by the others, down to quota */
static inline int lvwr_swq_over_quota(const struct lvwr_swq_use *u, unsigned int q, unsigned int wcid,
	unsigned int quota, unsigned int len)
{
	unsigned int held, others;

	if (q >= LVWR_SWQ_QUEUES || wcid >= LVWR_SWQ_IDS)
		return 0;
	held = u->held[q][wcid];
	if (u->used[q] >= len - LVWR_SWQ_RESERVE && held >= LVWR_SWQ_FEW)
		return 1;
	others = u->used[q] - held;
	return u->used[q] > len / 2 && others > 0 && held >= quota && held + (others << 2) >= len - LVWR_SWQ_RESERVE;
}

/* quota of an entry: a repeater entry towards the uplink carries one client only */
static inline unsigned int lvwr_swq_quota(int apcli, int repeater_client)
{
	return (apcli && !repeater_client) ? LVWR_SWQ_QUOTA_UPLINK : LVWR_SWQ_QUOTA;
}

/* a refused frame, counted once; prio: it is EAPOL, DHCP or ARP */
static inline void lvwr_swq_count_full(struct lvwr_tx_stat *st, unsigned int q, int prio)
{
	if (q >= LVWR_SWQ_QUEUES)
		return;
	st->full[q]++;
	if (prio)
		st->prio++;
}

/* 1: the group address keeps the frame out of the priority. A DHCP request towards the main router
 * travels in a unicast 802.11 frame; a group ARP stays out, a storm of it would have no quota */
static inline int lvwr_swq_group_addr(int group_addr, int uplink, int dhcp)
{
	return group_addr && !(uplink && dhcp);
}

/* 1: send this EAPOL/DHCP/ARP frame as voice. Unicast to an awake WMM station only: the
 * U-APSD voice queue of a sleeping one may not be announced in the TIM */
static inline int lvwr_swq_promote(int prio_frame, int group_addr, int wmm, int asleep)
{
	return prio_frame && !group_addr && wmm && !asleep;
}

#endif /* __LVWR_SWQ_H__ */
