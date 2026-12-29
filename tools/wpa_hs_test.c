/* Host test for the replay counters of the 4-way handshake on the access point side
 * (include/os/lvwr_wpa_hs.h, used by common/cmm_wpa.c): the answer to an earlier repetition of the
 * same message is accepted, nothing else is. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "os/lvwr_wpa_hs.h"

static unsigned char cur[LVWR_WPA_HS_COUNTER_LEN];
static struct lvwr_wpa_hs hs;

static void increment(void)
{
	int i = LVWR_WPA_HS_COUNTER_LEN;

	while (i-- && !++cur[i])
		;
}

/* the driver: next counter, then the message goes out */
static int msg1(int retry)
{
	increment();
	return lvwr_wpa_hs_msg1(&hs, retry);
}

static void msg3(void)
{
	increment();
	lvwr_wpa_hs_sent(&hs, 3);
}

static unsigned char rx[LVWR_WPA_HS_COUNTER_LEN];

static const unsigned char *counter_bytes(unsigned long long counter)
{
	int i;

	for (i = LVWR_WPA_HS_COUNTER_LEN - 1; i >= 0; i--, counter >>= 8)
		rx[i] = counter & 0xff;

	return rx;
}

static int accepts(int msg, unsigned long long counter)
{
	return lvwr_wpa_hs_accepts(&hs, msg, counter_bytes(counter), cur);
}

static int late(unsigned long long counter)
{
	return lvwr_wpa_hs_late(&hs, counter_bytes(counter), cur);
}

/* the driver takes the message 2 with this counter and sends message 3 */
static void answer(unsigned long long counter)
{
	lvwr_wpa_hs_answered(&hs, counter_bytes(counter), cur);
	msg3();
}

/* answers to newer messages 1 while message 3 is unanswered */
static void test_late(void)
{
	memset(cur, 0, sizeof(cur));
	lvwr_wpa_hs_close(&hs);
	assert(!msg1(0));		/* 1 */
	assert(msg1(1) && msg1(1));	/* 2, 3 */
	assert(!late(2));
	answer(1);			/* message 3 is 4 */
	assert(!late(0) && !late(1) && late(2) && late(3) && !late(4) && !late(5));
	msg3();				/* repeated: 5 */
	assert(!late(1) && late(2) && late(3) && !late(4) && !late(5));
	answer(2);			/* 6: only the answer to 3 is left */
	assert(!late(2) && late(3) && !late(4) && !late(5) && !late(6));
	assert(accepts(3, 4) && accepts(3, 6));
	answer(3);			/* 7 */
	for (int i = 0; i <= 8; i++)
		assert(!late(i));

	/* after message 4 */
	lvwr_wpa_hs_close(&hs);
	assert(!msg1(0));		/* 8 */
	assert(msg1(1));		/* 9 */
	answer(8);
	assert(late(9));
	lvwr_wpa_hs_close(&hs);
	assert(!late(9) && !late(8));

	/* the answered message 1 was the last one */
	assert(!msg1(0));		/* 11 */
	answer(11);
	assert(!late(11) && !late(10) && !late(12));
}

int main(void)
{
	int i;

	/* answer in time */
	assert(!accepts(1, 0));
	assert(!msg1(0));
	assert(accepts(1, 1));
	assert(!accepts(3, 1));
	assert(!accepts(1, 0));
	assert(!accepts(1, 2));		/* future */

	/* late by one and more repetitions */
	assert(msg1(1));
	assert(accepts(1, 1) && accepts(1, 2));
	assert(msg1(1) && msg1(1));
	for (i = 1; i <= 4; i++)
		assert(accepts(1, i));
	assert(!accepts(1, 0) && !accepts(1, 5) && !accepts(1, 0x101));

	/* message 2 after message 3 has gone out; message 4 takes only the counters of message 3 */
	msg3();
	assert(!accepts(1, 4) && !accepts(1, 5));
	assert(accepts(3, 5));
	assert(!accepts(3, 4) && !accepts(3, 6));
	msg3();
	msg3();
	assert(accepts(3, 5) && accepts(3, 6) && accepts(3, 7));
	assert(!accepts(3, 4) && !accepts(3, 8));

	/* duplicated message 4 */
	lvwr_wpa_hs_close(&hs);
	for (i = 0; i <= 8; i++)
		assert(!accepts(1, i) && !accepts(3, i));

	/* new handshake without a reset of the counter (key renewed): the earlier counters are out */
	assert(!msg1(0));
	assert(accepts(1, 8));
	assert(!accepts(1, 7) && !accepts(1, 4));

	/* an unfinished handshake, then a new one: a new ANonce and only its counter */
	assert(msg1(1));
	assert(!msg1(0));
	assert(accepts(1, 10) && !accepts(1, 9) && !accepts(1, 8));

	/* a retry without a handshake waiting for message 2 starts one */
	lvwr_wpa_hs_close(&hs);
	assert(!msg1(1));
	msg3();
	assert(!msg1(1));
	assert(accepts(1, 13) && !accepts(1, 12) && !accepts(3, 12));

	/* carry between the bytes of the counter */
	memset(cur, 0, sizeof(cur));
	cur[6] = cur[7] = 0xff;		/* 0x000000000000ffff */
	cur[7] = 0xfd;
	assert(!msg1(0));		/* ...fffe */
	assert(msg1(1));		/* ...ffff */
	assert(msg1(1));		/* 0x10000 */
	assert(accepts(1, 0xfffe) && accepts(1, 0xffff) && accepts(1, 0x10000));
	assert(!accepts(1, 0xfffd) && !accepts(1, 0x10001) && !accepts(1, 0) && !accepts(1, 0x1ffff));
	/* a difference in the high bytes alone */
	assert(!accepts(1, 0x0100000000010000ULL) && !accepts(1, 0x1010000ULL));

	/* the count does not wrap */
	for (i = 0; i < 300; i++)
		msg3();
	assert(hs.sent == 255);
	assert(accepts(3, 0x10000 + 300) && accepts(3, 0x10000 + 46) && !accepts(3, 0x10000 + 45));

	test_late();

	printf("PASS: replay counters of the 4-way handshake\n");
	return 0;
}
