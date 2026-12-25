/* LV-WR01M: new attempts of the MAC repeater entries ("one MAC per client" uplink) that did not
 * connect to the main router. The driver gives up after 6 requests in 1.8 s and used to leave the
 * entry allocated for ever: a packet of that address did not create a new one ("duplicate Insert")
 * and was dropped. The addresses the main router refuses are held for a while (lvwr_rept_refused).
 * No driver types: tools/rept_retry_test.c builds this. */
#ifndef LVWR_REPT_RETRY_H
#define LVWR_REPT_RETRY_H

/* an attempt that is still authenticating or associating ends by itself within 3.6 s; later than
 * this one of its messages was lost */
#define LVWR_REPT_STUCK_S	5

/* seconds from the start of an attempt to the next one; retries: those already made */
static inline int lvwr_rept_retry_delay(unsigned int retries)
{
	static const unsigned char delay[] = { 2, 5, 10, 30 };

	return delay[retries < sizeof(delay) ? retries : sizeof(delay) - 1];
}

/* age: ticks since the last attempt. Signed: an entry can be newer than the time read by the caller */
static inline int lvwr_rept_retry_due(unsigned int retries, int in_progress, long age, long hz)
{
	int s = lvwr_rept_retry_delay(retries);

	if (in_progress && (s < LVWR_REPT_STUCK_S))
		s = LVWR_REPT_STUCK_S;

	return age >= s * hz;
}

/* Addresses held back: no new entry for them for 2, 5, 10, then 30 s. The main router de-authenticated
 * them before the handshake was done (the entry is removed, and the next packet asked again at once),
 * or their entry did not connect and gave its place in a full table. Fixed size, the oldest one is
 * forgotten first: an address that is not here is not held. */
#define LVWR_REPT_REFUSED_N	8
#define LVWR_REPT_REFUSED_MAX	4	/* refusals in a row that give the longest delay */

struct lvwr_rept_refused {
	unsigned long when;		/* ticks of the last refusal */
	unsigned char addr[6];
	unsigned char count;		/* refusals in a row, 0: free */
};

static inline struct lvwr_rept_refused *lvwr_rept_refused_find(struct lvwr_rept_refused *t, const unsigned char *addr)
{
	int i;

	for (i = 0; i < LVWR_REPT_REFUSED_N; i++)
		if (t[i].count && !__builtin_memcmp(t[i].addr, addr, 6))
			return &t[i];

	return 0;
}

static inline struct lvwr_rept_refused *lvwr_rept_refused_add(struct lvwr_rept_refused *t, const unsigned char *addr,
	unsigned long now)
{
	struct lvwr_rept_refused *e = lvwr_rept_refused_find(t, addr);
	int i;

	if (!e) {
		/* a free one, or the oldest */
		e = t;
		for (i = 1; i < LVWR_REPT_REFUSED_N; i++)
			if (e->count && (!t[i].count || (now - t[i].when > now - e->when)))
				e = &t[i];
		__builtin_memcpy(e->addr, addr, 6);
		e->count = 0;
	}
	if (e->count < LVWR_REPT_REFUSED_MAX)
		e->count++;
	e->when = now;

	return e;
}

static inline int lvwr_rept_refused_held(struct lvwr_rept_refused *t, const unsigned char *addr,
	unsigned long now, unsigned long hz)
{
	struct lvwr_rept_refused *e = lvwr_rept_refused_find(t, addr);

	return e && (now - e->when < lvwr_rept_retry_delay(e->count - 1) * hz);
}

/* the address is connected */
static inline void lvwr_rept_refused_clear(struct lvwr_rept_refused *t, const unsigned char *addr)
{
	struct lvwr_rept_refused *e = lvwr_rept_refused_find(t, addr);

	if (e)
		e->count = 0;
}

#endif /* LVWR_REPT_RETRY_H */
