/* LV-WR01M: (re)association requests that a client repeats. Each one processed removes the pairwise
 * key, rewrites the WTBL entry and restarts the 4-way handshake, so the answer to message 1 is lost.
 * While message 2 is awaited, a retransmission of the accepted frame and the same request with a new
 * sequence number only get the Association Response again (the former at a limited rate: the first
 * response may be lost). Later a retransmission is dropped. Everything else is processed in full,
 * since a client that starts over waits for message 1. The record lives in the MAC table entry, zeroed when the entry is reused.
 * No driver types: tools/assoc_dup_test.c builds this. */
#ifndef LVWR_ASSOC_DUP_H
#define LVWR_ASSOC_DUP_H

#define LVWR_ASSOC_FULL		0	/* process the request */
#define LVWR_ASSOC_DUP		1	/* copy of the accepted frame: ignore it */
#define LVWR_ASSOC_RESEND	2	/* copy of the accepted frame: send the response again */
#define LVWR_ASSOC_AGAIN	3	/* same request, new frame: send the response again */

#define LVWR_ASSOC_DUP_SEC	1	/* age of the accepted frame that a retransmission can have */
#define LVWR_ASSOC_AGAIN_SEC	3	/* age of the full request that repetitions can refer to */
#define LVWR_ASSOC_RESEND_PER_SEC	20	/* responses to copies: one every 50 ms */

/* message 1 is repeated this long after a repeated response (ms): a client that asks again with
 * new frames does it every 140 ms or so, and must get it in between */
#define LVWR_ASSOC_MSG1_DELAY	100
/* mode of the EAPOL-Start timer for that repetition, after the EAPOL_START_ values of wpa_cmm.h */
#define LVWR_EAPOL_START_AGAIN	3

struct lvwr_assoc_dup {
	unsigned int first;		/* tick of the request processed in full */
	unsigned int last;		/* tick of the last accepted frame */
	unsigned int rsp;		/* tick of the last response */
	unsigned int sum;		/* of the frame body */
	unsigned short len;		/* of the frame body */
	unsigned short seq;		/* sequence control of the last accepted frame */
	unsigned char subtype;
	unsigned char valid;
};

static inline void lvwr_assoc_dup_forget(struct lvwr_assoc_dup *d)
{
	d->valid = 0;
}

/* FNV-1a, byte by byte: no alignment */
static inline unsigned int lvwr_assoc_sum(const unsigned char *body, unsigned int len)
{
	unsigned int sum = 2166136261u;
	unsigned int i;

	for (i = 0; i < len; i++)
		sum = (sum ^ body[i]) * 16777619u;

	return sum;
}

/* a request has been processed in full and accepted */
static inline void lvwr_assoc_dup_full(struct lvwr_assoc_dup *d, unsigned int now,
	unsigned short seq, unsigned char subtype, const unsigned char *body, unsigned int len)
{
	d->first = now;
	d->last = now;
	d->rsp = now;
	d->sum = lvwr_assoc_sum(body, len);
	d->len = len;
	d->seq = seq;
	d->subtype = subtype;
	d->valid = 1;
}

/* a copy has been answered */
static inline void lvwr_assoc_dup_resent(struct lvwr_assoc_dup *d, unsigned int now)
{
	d->rsp = now;
}

/* a repetition has been answered: its retransmissions are copies of it */
static inline void lvwr_assoc_dup_again(struct lvwr_assoc_dup *d, unsigned int now, unsigned short seq)
{
	d->last = now;
	d->rsp = now;
	d->seq = seq;
}

/* now, hz: ticks and ticks per second. joined: the client is associated to this network with a
 * pre-shared key. waiting: message 2 of its handshake has not been accepted yet */
static inline int lvwr_assoc_dup_check(const struct lvwr_assoc_dup *d, unsigned int now,
	unsigned int hz, int retry, unsigned short seq, unsigned char subtype,
	const unsigned char *body, unsigned int len, int joined, int waiting)
{
	if (!d->valid || !joined || (subtype != d->subtype))
		return LVWR_ASSOC_FULL;

	if (seq == d->seq) {
		if (!retry || (now - d->last >= LVWR_ASSOC_DUP_SEC * hz))
			return LVWR_ASSOC_FULL;

		return (waiting && (now - d->rsp >= hz / LVWR_ASSOC_RESEND_PER_SEC)) ?
			LVWR_ASSOC_RESEND : LVWR_ASSOC_DUP;
	}

	if (waiting && (now - d->first < LVWR_ASSOC_AGAIN_SEC * hz) && (len == d->len) &&
		(lvwr_assoc_sum(body, len) == d->sum))
		return LVWR_ASSOC_AGAIN;

	return LVWR_ASSOC_FULL;
}

/* after a repeated response: whether to (re)arm the timer that repeats message 1. A new frame moves
 * it; copies, which come in bursts, only arm it when it is not pending, so they cannot postpone it
 * for ever. sent: message 1 is out and unanswered */
static inline int lvwr_assoc_msg1_arm(int verdict, int sent, int pending)
{
	return sent && ((verdict == LVWR_ASSOC_AGAIN) || ((verdict == LVWR_ASSOC_RESEND) && !pending));
}

#endif
