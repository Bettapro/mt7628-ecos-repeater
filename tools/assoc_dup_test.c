/* Host test for the repeated (re)association requests on the access point side
 * (include/os/lvwr_assoc_dup.h, used by ap/ap_assoc.c): while message 2 is awaited, a repeated
 * request only gets the response again; later a retransmission is dropped; everything else is
 * processed in full. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "os/lvwr_assoc_dup.h"

#define HZ	100
#define SEQ(sn)	((unsigned short)((sn) << 4))
#define ASSOC	0
#define REASSOC	2

static struct lvwr_assoc_dup d;
static unsigned char req[120];
static int joined, waiting;
static int fulls, dups, resends, agains;

/* the handshake timers of the driver, in ticks: first message 1, retry timer (WPARetryExec) and the
 * repetition of message 1 after a repeated response */
static int sent, pending, retries, msg1s, deauths;
static unsigned int first_at, retry_at, again_at;

static void msg1(unsigned int now)
{
	msg1s++;
	sent = 1;
	retry_at = now + (retries >= 3 ? 3 * HZ : HZ);
}

static void tick(unsigned int now)
{
	if (first_at && now >= first_at) {
		first_at = 0;
		if (!sent) {
			retries = 0;
			msg1(now);
		}
	}
	if (pending && now >= again_at) {
		pending = 0;
		if (sent)
			msg1(now);		/* not a retry */
	}
	if (retry_at && now >= retry_at) {
		if (++retries > 3) {
			deauths++;
			retry_at = 0;
		} else {
			msg1(now);
		}
	}
}

static void reset(void)
{
	unsigned int i;

	for (i = 0; i < sizeof(req); i++)
		req[i] = (unsigned char)(i * 7);

	memset(&d, 0, sizeof(d));	/* a MAC table entry just allocated */
	joined = 0;
	waiting = 0;
	fulls = dups = resends = agains = 0;
	sent = pending = retries = msg1s = deauths = 0;
	first_at = retry_at = again_at = 0;
}

/* what ap_cmm_peer_assoc_req_action does with a request */
static int receive(unsigned int now, int retry, unsigned short seq, unsigned char subtype,
	unsigned int len)
{
	int verdict = lvwr_assoc_dup_check(&d, now, HZ, retry, seq, subtype, req, len, joined, waiting);

	if (verdict == LVWR_ASSOC_DUP) {
		dups++;
		return verdict;
	}

	if (verdict == LVWR_ASSOC_FULL) {
		fulls++;
		lvwr_assoc_dup_full(&d, now, seq, subtype, req, len);
		joined = 1;
		waiting = 1;
		sent = 0;
		retries = 0;
		if (!first_at)
			first_at = now + HZ / 10;
		return verdict;
	}

	if (verdict == LVWR_ASSOC_AGAIN) {
		agains++;
		lvwr_assoc_dup_again(&d, now, seq);
	} else {
		resends++;
		lvwr_assoc_dup_resent(&d, now);
	}

	if (lvwr_assoc_msg1_arm(verdict, sent, pending)) {
		pending = 1;
		again_at = now + LVWR_ASSOC_MSG1_DELAY * HZ / 1000;
	}

	return verdict;
}

#define RX(now, retry, sn)	receive((now), (retry), SEQ(sn), ASSOC, sizeof(req))

static void start(unsigned int now, unsigned int sn)
{
	reset();
	assert(RX(now, 0, sn) == LVWR_ASSOC_FULL);
}

int main(void)
{
	unsigned int now, sn, i, t;

	/* copies of the accepted frame: the response again, one every 50 ms */
	start(1000, 23);
	assert(RX(1001, 1, 23) == LVWR_ASSOC_DUP);
	assert(RX(1004, 1, 23) == LVWR_ASSOC_DUP);
	assert(RX(1005, 1, 23) == LVWR_ASSOC_RESEND);
	assert(RX(1009, 1, 23) == LVWR_ASSOC_DUP);
	assert(RX(1010, 1, 23) == LVWR_ASSOC_RESEND);
	assert(RX(1099, 1, 23) == LVWR_ASSOC_RESEND);
	assert(RX(1100, 1, 23) == LVWR_ASSOC_FULL);		/* 1 s: copies do not extend it */
	start(1000, 23);
	assert(RX(1001, 0, 23) == LVWR_ASSOC_FULL);		/* not a retransmission */
	start(1000, 23);
	assert(receive(1001, 1, SEQ(23) | 1, ASSOC, sizeof(req)) == LVWR_ASSOC_AGAIN);	/* other fragment */
	start(1000, 23);
	assert(receive(1001, 1, SEQ(23), REASSOC, sizeof(req)) == LVWR_ASSOC_FULL);

	/* a new sequence number, identical request */
	start(1000, 23);
	assert(RX(1014, 0, 24) == LVWR_ASSOC_AGAIN);
	assert(RX(1015, 1, 24) == LVWR_ASSOC_DUP);		/* its retransmission */
	assert(RX(1019, 1, 24) == LVWR_ASSOC_RESEND);
	assert(RX(1020, 1, 23) == LVWR_ASSOC_AGAIN);		/* the older one is no copy any more */
	assert(RX(1299, 0, 26) == LVWR_ASSOC_AGAIN);
	assert(RX(1300, 0, 27) == LVWR_ASSOC_FULL);		/* 3 s after the full request */
	assert(RX(1314, 0, 28) == LVWR_ASSOC_AGAIN);		/* and a new window */

	/* the accepted frame can be copied 1 s after its own arrival, not after the full one */
	start(1000, 23);
	assert(RX(1200, 0, 24) == LVWR_ASSOC_AGAIN);
	assert(RX(1299, 1, 24) == LVWR_ASSOC_RESEND);
	assert(RX(1300, 1, 24) == LVWR_ASSOC_FULL);

	/* a different request */
	start(1000, 23);
	req[60] ^= 1;
	assert(RX(1010, 0, 24) == LVWR_ASSOC_FULL);
	start(1000, 23);
	assert(receive(1010, 0, SEQ(24), ASSOC, sizeof(req) - 1) == LVWR_ASSOC_FULL);
	start(1000, 23);
	assert(receive(1010, 0, SEQ(24), REASSOC, sizeof(req)) == LVWR_ASSOC_FULL);

	/* an Authentication forgets the request: a client that restarts reuses low numbers */
	start(1000, 23);
	lvwr_assoc_dup_forget(&d);
	assert(RX(1010, 1, 23) == LVWR_ASSOC_FULL);
	start(1000, 2);
	lvwr_assoc_dup_forget(&d);
	assert(RX(1010, 0, 2) == LVWR_ASSOC_FULL);
	assert(RX(1011, 1, 2) == LVWR_ASSOC_DUP);

	/* not associated any more, other network, no pre-shared key */
	start(1000, 23);
	joined = 0;
	assert(RX(1010, 1, 23) == LVWR_ASSOC_FULL);
	start(1000, 23);
	joined = 0;
	assert(RX(1010, 0, 24) == LVWR_ASSOC_FULL);

	/* a client that starts over after message 2: message 3 is of no use to it, process in full.
	 * A late copy is dropped, with no response */
	start(1000, 23);
	waiting = 0;
	assert(RX(1010, 1, 23) == LVWR_ASSOC_DUP);
	assert(RX(1020, 0, 24) == LVWR_ASSOC_FULL);
	assert(waiting && dups == 1 && resends == 0 && agains == 0);

	/* the tick counter wraps */
	start(0xffffffd0u, 23);
	assert(RX(0x00000010u, 1, 23) == LVWR_ASSOC_RESEND);
	assert(RX(0x00000011u, 1, 23) == LVWR_ASSOC_DUP);
	assert(RX(0x00000020u, 0, 24) == LVWR_ASSOC_AGAIN);
	assert(RX(0x000000fbu, 0, 25) == LVWR_ASSOC_AGAIN);
	assert(RX(0x000000fcu, 0, 26) == LVWR_ASSOC_FULL);

	/* the sequence number starts again from 0 */
	start(1000, 4095);
	assert(RX(1014, 0, 0) == LVWR_ASSOC_AGAIN);
	assert(RX(1015, 1, 0) == LVWR_ASSOC_DUP);

	/* the entry is reused: zeroed, nothing matches, not even sequence 0 at tick 0 */
	start(0, 0);
	memset(&d, 0, sizeof(d));
	joined = 1;
	waiting = 1;
	assert(RX(0, 1, 0) == LVWR_ASSOC_FULL);

	/* message 1 timer: a new frame moves it, copies only arm it, nothing before message 1 */
	assert(lvwr_assoc_msg1_arm(LVWR_ASSOC_AGAIN, 1, 0));
	assert(lvwr_assoc_msg1_arm(LVWR_ASSOC_AGAIN, 1, 1));
	assert(lvwr_assoc_msg1_arm(LVWR_ASSOC_RESEND, 1, 0));
	assert(!lvwr_assoc_msg1_arm(LVWR_ASSOC_RESEND, 1, 1));
	assert(!lvwr_assoc_msg1_arm(LVWR_ASSOC_AGAIN, 0, 0));
	assert(!lvwr_assoc_msg1_arm(LVWR_ASSOC_FULL, 1, 0));

	/* camera: 37 copies of one frame in about 0.4 s: message 1 repeated, no retry */
	start(5000, 812);
	for (i = 1, now = 5000; now < 5100; now++) {
		tick(now);
		if (i < 37 && now >= 5000 + i) {
			assert(RX(now, 1, 812) != LVWR_ASSOC_FULL);
			i++;
		}
	}
	assert(fulls == 1 && resends == 7 && dups == 29 && agains == 0);
	assert(msg1s >= 2 && msg1s <= 4 && retries == 0);

	/* speaker: 8 s of new sequence numbers every 140 ms, each retransmitted 24 times over 80 ms.
	 * Message 1 keeps going out and no retry is used up: no deauthentication */
	reset();
	for (t = 8210, sn = 100; t < 9010; t += 14, sn++) {
		for (now = t; now < t + 14; now++) {
			tick(now);
			if (now == t)
				RX(now, 0, sn);
			for (i = 1; i < 24; i++)
				if (now - t == i / 3)
					assert(RX(now, 1, sn) != LVWR_ASSOC_FULL);
		}
	}
	assert(fulls == 3);		/* at 0, 3.08 and 6.16 s */
	assert(fulls + agains == 58);
	assert(msg1s >= 55 && deauths == 0 && retries == 0);
	for (now = 9010; now < 9030; now++)
		tick(now);
	assert(deauths == 0);

	/* the sum depends on every byte and on the order */
	assert(lvwr_assoc_sum((const unsigned char *)"ab", 2) != lvwr_assoc_sum((const unsigned char *)"ba", 2));

	puts("assoc_dup: ok");
	return 0;
}
