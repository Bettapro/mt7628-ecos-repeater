/*
 * LV-WR01M: speed limit per Wi-Fi client (SYS_RATE_DOWN / SYS_RATE_UP, page: Network > Wi-Fi clients).
 *
 * Token bucket per client MAC address, shared by the bridge (bridge.c: bdg_forward) and by what
 * the bridge does not count: the Wi-Fi networks in NAT mode and the traffic the device routes
 * for the bridged ones (if_ethersubr.c: ether_output_frame, ether_demux before ip_fastpath).
 * Towards the client (dir 0) the key is the destination address, from the client (dir 1) the
 * source address. Over the limit the frame is dropped and TCP slows down by itself. Burst: 100 ms
 * of traffic at the limit, at least 3 full frames. A rate of 0 turns that direction off. On the
 * NAT networks the direction towards the client also counts the device's own traffic (web pages,
 * DHCP), because it is checked where every frame leaves (ether_output_frame). The table is shared
 * by all the networks: with more than LVWR_RL_MAX clients the least recent one is replaced and
 * starts again with a full burst.
 *
 * Plain types only, so tools/nat_ratelimit_test.c can run it on the host (-DLVWR_RL_HOST_TEST).
 * The including file defines LVWR_RL_LOCK() / LVWR_RL_UNLOCK() and, on the host, bcmp/bcopy/bzero.
 */
#ifndef __LVWR_RATELIMIT_H__
#define __LVWR_RATELIMIT_H__

#define LVWR_RL_MAX	64

static struct lvwr_rl_entry {
	unsigned char mac[6];
	unsigned char used;
	unsigned long seen;		/* lvwr_rl_clock at the last frame: the least recent entry is replaced */
	unsigned long last[2];		/* tick (10 ms) of the last refill: 0 towards the client, 1 from it */
	long tok[2];			/* bytes that can still pass */
	unsigned long drops[2];		/* frames dropped */
} lvwr_rl_tab[LVWR_RL_MAX];
static unsigned long lvwr_rl_clock;
static int lvwr_rl_hint;		/* entry of the last frame */
static unsigned long lvwr_rl_rate[2];	/* bytes per 10 ms tick, 0 = no limit */

static inline long
lvwr_rl_burst(int dir)
{
	long b = (long)lvwr_rl_rate[dir] * 10;
	return b < 3 * 1518 ? 3 * 1518 : b;
}

/* limits in Mbps (0 = off); the counters start again */
static inline void
lvwr_rl_set(unsigned int down_mbps, unsigned int up_mbps)
{
	LVWR_RL_LOCK();
	lvwr_rl_rate[0] = (unsigned long)down_mbps * 1250;	/* 1 Mbps = 1250 bytes per 10 ms */
	lvwr_rl_rate[1] = (unsigned long)up_mbps * 1250;
	bzero(lvwr_rl_tab, sizeof(lvwr_rl_tab));
	LVWR_RL_UNLOCK();
}

/* frames dropped for a client towards it and from it; 0 if the client is known */
static inline int
lvwr_rl_drops_get(const unsigned char *mac, unsigned long *down, unsigned long *up)
{
	int i, rc = -1;

	*down = *up = 0;
	LVWR_RL_LOCK();
	for (i = 0; i < LVWR_RL_MAX; i++)
		if (lvwr_rl_tab[i].used && !bcmp(lvwr_rl_tab[i].mac, mac, 6)) {
			*down = lvwr_rl_tab[i].drops[0];
			*up = lvwr_rl_tab[i].drops[1];
			rc = 0;
			break;
		}
	LVWR_RL_UNLOCK();
	return rc;
}

/* Wi-Fi network of the device by interface name (ra0..ra6, not apcli0 or eth) */
static inline int
lvwr_rl_name_is_wifi(const char *n)
{
	return n != NULL && n[0] == 'r' && n[1] == 'a' && (n[2] == 0 || (n[2] >= '0' && n[2] <= '9'));
}

/* 1 if a frame of len bytes of the client mac (unicast) in direction dir goes over the limit */
static inline int
lvwr_rl_account(const unsigned char *mac, int dir, int len, unsigned long now)
{
	struct lvwr_rl_entry *e = NULL;
	unsigned long elapsed;
	int i, pick = -1, drop = 0;

	if (!lvwr_rl_rate[dir] || (mac[0] & 1))
		return 0;
	LVWR_RL_LOCK();
	/* frames come in bursts from the same client: try the last entry used first */
	if (lvwr_rl_tab[lvwr_rl_hint].used && !bcmp(lvwr_rl_tab[lvwr_rl_hint].mac, mac, 6))
		e = &lvwr_rl_tab[lvwr_rl_hint];
	else
		/* entries fill from the start and are only freed all together, so the first
		 * free one ends the search: its cost follows the number of clients seen */
		for (i = 0; i < LVWR_RL_MAX; i++) {
			if (!lvwr_rl_tab[i].used) {
				pick = i;
				break;
			}
			if (!bcmp(lvwr_rl_tab[i].mac, mac, 6)) {
				e = &lvwr_rl_tab[i];
				break;
			}
			if (pick < 0 || (long)(lvwr_rl_tab[i].seen - lvwr_rl_tab[pick].seen) < 0)
				pick = i;
		}
	if (e == NULL) {
		e = &lvwr_rl_tab[pick];
		bzero(e, sizeof(*e));
		bcopy(mac, e->mac, 6);
		e->used = 1;
		e->tok[0] = lvwr_rl_burst(0);
		e->tok[1] = lvwr_rl_burst(1);
		e->last[0] = e->last[1] = now;
	}
	elapsed = now - e->last[dir];
	if (elapsed) {
		if (elapsed > 100 || e->tok[dir] + (long)(elapsed * lvwr_rl_rate[dir]) > lvwr_rl_burst(dir))
			e->tok[dir] = lvwr_rl_burst(dir);
		else
			e->tok[dir] += (long)(elapsed * lvwr_rl_rate[dir]);
		e->last[dir] = now;
	}
	if (e->tok[dir] >= len)
		e->tok[dir] -= len;
	else {
		drop = 1;
		e->drops[dir]++;
	}
	e->seen = ++lvwr_rl_clock;
	lvwr_rl_hint = e - lvwr_rl_tab;
	LVWR_RL_UNLOCK();
	return drop;
}

/*
 * Frame not counted by bdg_forward: ifname is the interface, in_bridge non-zero if it belongs to
 * a bridge the device does not route for (the limit is then only between bridge ports). dir 0 = frame
 * towards the client, 1 = from it. Limit off: one test, no lock. Returns 1 to drop the frame.
 */
static inline int
lvwr_rl_nat(const char *ifname, int in_bridge, const unsigned char *mac, int dir, int len, unsigned long now)
{
	if (!lvwr_rl_rate[dir] || in_bridge || !lvwr_rl_name_is_wifi(ifname))
		return 0;
	return lvwr_rl_account(mac, dir, len, now);
}

#endif /* __LVWR_RATELIMIT_H__ */
