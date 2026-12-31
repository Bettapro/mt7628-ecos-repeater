/* LV-WR01M: the link to the main router can lose the group frames (broadcast, multicast) while
 * unicast still works, for example with an old group key. After a quiet time, with the router still
 * answering in unicast, the repeater sends broadcast probes, which the router sends back to all with
 * its group key. No group frame after the last one: connect again. Those connections are spaced
 * further and further apart, as a router may simply not send the broadcasts back: one group frame
 * now and then does not end the spacing, only one that comes after twice the current wait.
 * No driver types: tools/uplink_group_test.c builds this. */
#ifndef LVWR_UPLINK_GROUP_H
#define LVWR_UPLINK_GROUP_H

#define LVWR_UPGROUP_QUIET_S		60	/* without group frames, before the first probe */
#define LVWR_UPGROUP_UNICAST_S		60	/* how long a unicast frame counts as recent */
#define LVWR_UPGROUP_PROBE_S		10
#define LVWR_UPGROUP_PROBES		6
#define LVWR_UPGROUP_HOLD_S		600	/* between two new connections, doubled each time */
#define LVWR_UPGROUP_HOLD_MAX_S		7200

enum { LVWR_UPGROUP_NONE, LVWR_UPGROUP_PROBE, LVWR_UPGROUP_REJOIN };

/* all zero at start */
struct lvwr_uplink_group {
	/* set on receive, taken by the periodic check: nothing else is done there */
	volatile unsigned char rx_group;
	volatile unsigned char rx_unicast;

	unsigned char started;
	unsigned char ever;		/* a group frame since start */
	unsigned char tried;		/* connected again at least once */
	unsigned char quiet;		/* the quiet time has passed */
	unsigned char unicast_ok;	/* unicast received recently */
	unsigned char probes;
	unsigned char braked;		/* too early for another new connection */
	unsigned int link;		/* ticks: time of the connection */
	unsigned int heard;		/* last group frame, or first check of the connection */
	unsigned int unicast;
	unsigned int probe;
	unsigned int rejoin;
	unsigned int hold;		/* ticks between new connections, 0: initial */
};

/* a decrypted data frame from the main router, group or unicast */
static inline void lvwr_uplink_group_rx(struct lvwr_uplink_group *g, int group)
{
	if (group)
		g->rx_group = 1;
	else
		g->rx_unicast = 1;
}

/* every second while the link is up with its keys. now, link: ticks (link: when this connection
 * was made); hz: ticks per second. Differences only: the ticks wrap */
static inline int lvwr_uplink_group_tick(struct lvwr_uplink_group *g, unsigned int now,
	unsigned int link, unsigned int hz)
{
	if (!g->started || g->link != link) {
		g->started = 1;
		g->link = link;
		g->heard = now;
		g->quiet = 0;
		g->unicast_ok = 0;
		g->probes = 0;
	}

	if (g->rx_unicast) {
		g->rx_unicast = 0;
		g->unicast = now;
		g->unicast_ok = 1;
	} else if (g->unicast_ok && now - g->unicast > LVWR_UPGROUP_UNICAST_S * hz) {
		g->unicast_ok = 0;
	}

	if (g->braked && now - g->rejoin >= g->hold)
		g->braked = 0;

	if (g->rx_group) {
		g->rx_group = 0;
		g->heard = now;
		g->quiet = 0;
		g->probes = 0;
		g->ever = 1;
		if (g->hold && now - g->rejoin >= 2 * g->hold) {
			g->braked = 0;
			g->hold = 0;
		}
		return LVWR_UPGROUP_NONE;
	}

	if (!g->quiet) {
		if (now - g->heard < LVWR_UPGROUP_QUIET_S * hz)
			return LVWR_UPGROUP_NONE;
		g->quiet = 1;
	}

	/* no unicast either: not this fault. No group frame ever and one try made: give up */
	if (!g->unicast_ok || (!g->ever && g->tried))
		return LVWR_UPGROUP_NONE;

	if (g->probes && now - g->probe < LVWR_UPGROUP_PROBE_S * hz)
		return LVWR_UPGROUP_NONE;

	if (g->probes >= LVWR_UPGROUP_PROBES && !g->braked) {
		g->tried = 1;
		g->braked = 1;
		g->rejoin = now;
		g->hold = g->hold ? g->hold * 2 : LVWR_UPGROUP_HOLD_S * hz;
		if (g->hold > LVWR_UPGROUP_HOLD_MAX_S * hz)
			g->hold = LVWR_UPGROUP_HOLD_MAX_S * hz;
		/* starts again even if the connection is not dropped */
		g->heard = now;
		g->quiet = 0;
		g->probes = 0;
		return LVWR_UPGROUP_REJOIN;
	}

	/* while held, the probes go on: an answer ends the fault */
	if (g->probes < LVWR_UPGROUP_PROBES)
		g->probes++;
	g->probe = now;
	return LVWR_UPGROUP_PROBE;
}

#endif
