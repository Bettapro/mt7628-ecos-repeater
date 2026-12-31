/*
 * LV-WR01M: who holds the network clusters when the pool is nearly full.
 *
 * The episodes last one to three seconds, too short for the 30 s supervision round: the holders
 * are read in the allocation that crosses the trip level (MCLALLOC, uipc_mbuf.c) and printed
 * later by the supervision (init/health.c). One line per episode, with the highest reading so far
 * when it is printed: a reading is printed once it is LVWR_SNAP_AGE_S old, so that an episode of
 * a few seconds has stopped climbing; later readings of a printed episode are dropped. A new episode starts after the use has gone back below the re-arm level.
 *
 * Plain types only, so tools/lvwr_bufsnap_test.c can run it on the host.
 */
#ifndef __LVWR_BUFSNAP_H__
#define __LVWR_BUFSNAP_H__

#define LVWR_SNAP_HIGH_PCT	80		/* clusters in use: first reading */
#define LVWR_SNAP_STEP_PCT	5		/* read again when the use has grown this much more */
#define LVWR_SNAP_LOW_PCT	60		/* below this the episode is over */
#define LVWR_SNAP_OFF		(~0u)	/* trip level before the supervision starts */
#define LVWR_SNAP_AGE_S		5		/* a reading younger than this is not printed yet */
#define LVWR_SNAP_GAP_S		60		/* seconds between two lines */
#define LVWR_SNAP_LINES		20		/* lines since start */
#define LVWR_SNAP_LINE		300		/* bytes of the line, with the terminator */

struct lvwr_bufsnap {
	int valid;						/* not printed yet */
	unsigned int episode;
	unsigned long at;				/* uptime of the reading, seconds */
	unsigned int cl, mb;			/* clusters and mbufs in use */
	unsigned int rx;				/* clusters posted in the receive rings */
	unsigned int reorder;			/* frames waiting for a missing one */
	unsigned int group[3];			/* queued for the group address of ra0, ra1, ra2 */
	unsigned int asleep, asleep_max;	/* queued for sleeping clients: all, the fullest */
	unsigned int uplink;			/* queued towards the main router */
	unsigned int awake;				/* queued for anyone else */
	unsigned int radio;				/* in the transmit rings of the radio */
	unsigned int ipq;				/* waiting for the IP input of the device */
	unsigned int fifo[4];			/* places of the software FIFO in use: BE, BK, VI, VO */
	unsigned int eth_ring;			/* Ethernet transmit descriptors in use */
	unsigned int eth_snd[2];		/* frames waiting in eth0, eth1 */
};

static inline unsigned int
lvwr_snap_level(unsigned int total, unsigned int pct)
{
	return (total * pct + 99) / 100;
}

/* an allocation left "used" clusters taken: 1 if the holders are to be read now */
static inline int
lvwr_snap_on_alloc(unsigned int used, unsigned int total, unsigned int *trip,
	unsigned int *rearm, unsigned int *episode)
{
	if (total == 0 || used < *trip)
		return 0;
	if (*rearm == 0) {
		(*episode)++;
		*rearm = lvwr_snap_level(total, LVWR_SNAP_LOW_PCT);
	}
	*trip = used + lvwr_snap_level(total, LVWR_SNAP_STEP_PCT);
	return 1;
}

/* a release left "used" clusters taken */
static inline void
lvwr_snap_on_free(unsigned int used, unsigned int total, unsigned int *trip, unsigned int *rearm)
{
	if (used >= *rearm)
		return;
	*rearm = 0;
	*trip = lvwr_snap_level(total, LVWR_SNAP_HIGH_PCT);
}

/* 1 if a reading with "cl" clusters in use replaces the one kept: nothing waits to be printed,
 * or it is at least as high; an episode already printed gets no second line */
static inline int
lvwr_snap_keep(const struct lvwr_bufsnap *kept, unsigned int cl, unsigned int episode,
	unsigned int printed)
{
	if (episode == printed)
		return 0;
	return !kept->valid || cl >= kept->cl;
}

/* clusters none of the counted holders explains, never below zero. The FIFO places and the
 * Ethernet queues are left out: the former are the queued frames again, the latter share the
 * clusters of the frames they copy */
static inline unsigned int
lvwr_snap_other(const struct lvwr_bufsnap *s)
{
	unsigned int part[10], left = s->cl, i;

	part[0] = s->rx;
	part[1] = s->reorder;
	part[2] = s->group[0];
	part[3] = s->group[1];
	part[4] = s->group[2];
	part[5] = s->asleep;
	part[6] = s->uplink;
	part[7] = s->awake;
	part[8] = s->radio;
	part[9] = s->ipq;
	for (i = 0; i < 10; i++)
		left -= part[i] < left ? part[i] : left;
	return left;
}

/* 1 if a line may be printed at uptime "up" */
static inline int
lvwr_snap_due(unsigned long up, unsigned long last, unsigned int lines)
{
	return lines < LVWR_SNAP_LINES && (lines == 0 || up - last >= LVWR_SNAP_GAP_S);
}

/* counts are bounded by the pools (600 clusters, 2400 mbufs): the cap only bounds the line */
static inline unsigned int
lvwr_snap_cap(unsigned int v)
{
	return v > 9999 ? 9999 : v;
}

/* needs <stdio.h> */
static inline int
lvwr_snap_format(char *out, int len, const struct lvwr_bufsnap *s, unsigned long up)
{
	unsigned long age = up - s->at;
#define C(v)	lvwr_snap_cap(v)
	return snprintf(out, len,
		"health: net buffers holders: %lu s ago, %u clusters, %u headers; rx rings %u, reorder %u, "
		"group %u/%u/%u, asleep %u (max %u), uplink %u, awake %u, radio ring %u, ipintrq %u, "
		"other %u; fifo BE/BK/VI/VO %u/%u/%u/%u, eth ring %u, eth0/1 snd %u/%u",
		age > 999999 ? 999999 : age, C(s->cl), C(s->mb), C(s->rx), C(s->reorder),
		C(s->group[0]), C(s->group[1]), C(s->group[2]), C(s->asleep), C(s->asleep_max),
		C(s->uplink), C(s->awake), C(s->radio), C(s->ipq), C(lvwr_snap_other(s)),
		C(s->fifo[0]), C(s->fifo[1]), C(s->fifo[2]), C(s->fifo[3]), C(s->eth_ring),
		C(s->eth_snd[0]), C(s->eth_snd[1]));
#undef C
}

#endif /* __LVWR_BUFSNAP_H__ */
