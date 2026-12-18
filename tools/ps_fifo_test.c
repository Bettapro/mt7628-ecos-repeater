/* Host test for the pure helpers of ra305x_drivers/Jedi_7628/embedded/include/os/lvwr_ps_diag.h
 * (power save retrieve FIFO: head with holes, pop, rotation, removal; wait timeout; ps_queue limit).
 * Built with -DLVWR_PS_HOST_TEST; the helpers use no driver types. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "lvwr_ps_diag.h"

#define LEN 128

static int fails;
#define CHECK(cond, msg) do { if (!(cond)) { printf("FAIL: %s\n", msg); fails++; } } while (0)

/* same as the driver: enqueue at enq when the slot is free */
static int push(unsigned char *swq, unsigned int *enq, unsigned int w)
{
	if (swq[*enq] != 0)
		return 0;
	swq[*enq] = (unsigned char)w;
	*enq = (*enq + 1) % LEN;
	return 1;
}

static void test_head_pop(void)
{
	unsigned char swq[LEN];
	unsigned int deq = 0, enq = 0;

	memset(swq, 0, sizeof swq);
	CHECK(lvwr_ps_fifo_head(swq, LEN, &deq, enq) == 0, "empty FIFO: no head");
	push(swq, &enq, 5);
	push(swq, &enq, 6);
	CHECK(lvwr_ps_fifo_head(swq, LEN, &deq, enq) == 5 && deq == 0, "head is the first");
	lvwr_ps_fifo_pop(swq, LEN, &deq);
	CHECK(deq == 1 && swq[0] == 0, "pop clears the slot and advances");
	CHECK(lvwr_ps_fifo_head(swq, LEN, &deq, enq) == 6, "next head");
	lvwr_ps_fifo_pop(swq, LEN, &deq);
	CHECK(lvwr_ps_fifo_head(swq, LEN, &deq, enq) == 0 && deq == enq, "empty again");
}

static void test_rotate(void)
{
	unsigned char swq[LEN];
	unsigned int deq = 0, enq = 0;

	memset(swq, 0, sizeof swq);
	CHECK(lvwr_ps_fifo_rotate(swq, LEN, &deq, &enq) == 0, "rotate of an empty FIFO does nothing");

	push(swq, &enq, 7);	/* one element */
	CHECK(lvwr_ps_fifo_rotate(swq, LEN, &deq, &enq) == 1, "one element rotates");
	CHECK(lvwr_ps_fifo_head(swq, LEN, &deq, enq) == 7 && deq == 1 && enq == 2, "one element: still the head");

	push(swq, &enq, 8);	/* 7, 8 */
	CHECK(lvwr_ps_fifo_rotate(swq, LEN, &deq, &enq) == 1, "two elements rotate");
	CHECK(lvwr_ps_fifo_head(swq, LEN, &deq, enq) == 8, "8 is the head after the rotation");
	lvwr_ps_fifo_pop(swq, LEN, &deq);
	CHECK(lvwr_ps_fifo_head(swq, LEN, &deq, enq) == 7, "7 follows 8");
}

static void test_rotate_n(void)
{
	unsigned char swq[LEN];
	unsigned int deq = 0, enq = 0, i, w;

	memset(swq, 0, sizeof swq);
	for (i = 1; i <= 10; i++)
		push(swq, &enq, i);
	for (i = 0; i < 10; i++)
		CHECK(lvwr_ps_fifo_rotate(swq, LEN, &deq, &enq) == 1, "rotate N");
	for (i = 1; i <= 10; i++) {	/* full turn: same order */
		w = lvwr_ps_fifo_head(swq, LEN, &deq, enq);
		CHECK(w == i, "order kept after N rotations");
		lvwr_ps_fifo_pop(swq, LEN, &deq);
	}
	CHECK(lvwr_ps_fifo_head(swq, LEN, &deq, enq) == 0, "nothing lost");
}

static void test_full(void)
{
	unsigned char swq[LEN];
	unsigned int deq = 0, enq = 0, i, w;

	memset(swq, 0, sizeof swq);
	for (i = 1; i <= LEN; i++)
		CHECK(push(swq, &enq, i % 127 + 1), "fill");
	CHECK(!push(swq, &enq, 9), "full FIFO refuses");
	CHECK(deq == enq, "full: deq == enq");
	CHECK(lvwr_ps_fifo_head(swq, LEN, &deq, enq) == 1 % 127 + 1, "full FIFO: head found although deq == enq");
	CHECK(lvwr_ps_fifo_rotate(swq, LEN, &deq, &enq) == 1, "full FIFO rotates");
	CHECK(lvwr_ps_fifo_head(swq, LEN, &deq, enq) == 2 % 127 + 1, "full FIFO: second element is the head");
	for (i = 0; i < LEN; i++) {
		w = lvwr_ps_fifo_head(swq, LEN, &deq, enq);
		CHECK(w != 0, "full FIFO drains all");
		lvwr_ps_fifo_pop(swq, LEN, &deq);
	}
	CHECK(lvwr_ps_fifo_head(swq, LEN, &deq, enq) == 0, "drained");
}

static void test_wrap(void)
{
	unsigned char swq[LEN];
	unsigned int deq = LEN - 2, enq = LEN - 2;

	memset(swq, 0, sizeof swq);
	push(swq, &enq, 3);
	push(swq, &enq, 4);
	push(swq, &enq, 5);
	CHECK(enq == 1, "enq wraps past 127");
	CHECK(lvwr_ps_fifo_rotate(swq, LEN, &deq, &enq) == 1 && deq == LEN - 1 && enq == 2, "rotation across the wrap");
	CHECK(lvwr_ps_fifo_head(swq, LEN, &deq, enq) == 4, "head after the wrap");
	lvwr_ps_fifo_pop(swq, LEN, &deq);
	CHECK(lvwr_ps_fifo_head(swq, LEN, &deq, enq) == 5 && deq == 0, "deq wraps to 0");
}

static void test_holes(void)
{
	unsigned char swq[LEN];
	unsigned int deq = 0, enq = 0;

	memset(swq, 0, sizeof swq);
	push(swq, &enq, 1);
	push(swq, &enq, 2);
	push(swq, &enq, 3);
	push(swq, &enq, 2);
	CHECK(lvwr_ps_fifo_remove(swq, LEN, 2) == 2, "removes every entry of the client");
	CHECK(lvwr_ps_fifo_remove(swq, LEN, 2) == 0, "second removal finds nothing");
	CHECK(lvwr_ps_fifo_head(swq, LEN, &deq, enq) == 1, "head before the hole");
	lvwr_ps_fifo_pop(swq, LEN, &deq);
	CHECK(lvwr_ps_fifo_head(swq, LEN, &deq, enq) == 3 && deq == 2, "head skips the hole");
	lvwr_ps_fifo_pop(swq, LEN, &deq);
	CHECK(lvwr_ps_fifo_head(swq, LEN, &deq, enq) == 0 && deq == enq, "trailing hole: empty, deq reaches enq");

	/* only holes between deq and enq */
	memset(swq, 0, sizeof swq);
	deq = enq = 0;
	push(swq, &enq, 9);
	push(swq, &enq, 9);
	lvwr_ps_fifo_remove(swq, LEN, 9);
	CHECK(lvwr_ps_fifo_head(swq, LEN, &deq, enq) == 0 && deq == enq, "FIFO of holes is empty");
	CHECK(push(swq, &enq, 4), "slot usable again");
	CHECK(lvwr_ps_fifo_head(swq, LEN, &deq, enq) == 4, "new client served");
}

static void test_timeout(void)
{
	CHECK(!lvwr_ps_timed_out(5000, 0, 1000), "since 0 = not waiting");
	CHECK(!lvwr_ps_timed_out(1999, 1000, 1000), "999 ticks: not yet");
	CHECK(lvwr_ps_timed_out(2000, 1000, 1000), "exactly the limit");
	CHECK(lvwr_ps_timed_out(5000, 1000, 1000), "past the limit");
	/* across 2^32 */
	CHECK(!lvwr_ps_timed_out(500, 0xFFFFFF00u, 1000), "wraparound: 756 ticks");
	CHECK(lvwr_ps_timed_out(800, 0xFFFFFF00u, 1000), "wraparound: 1056 ticks");
	CHECK(lvwr_ps_stamp(0) == 1 && lvwr_ps_stamp(77) == 77, "a stamp is never 0");
	CHECK(LVWR_PS_CR_TIMEOUT == 1000, "10 s at 100 Hz");
}

static void test_timeout_action(void)
{
	unsigned int since = 1000;

	/* asleep and padding for 10 s: legacy PS */
	CHECK(lvwr_ps_cr_timeout_action(1, 0, 2000, since, LVWR_PS_CR_TIMEOUT) == LVWR_PS_TO_LEGACY, "dormant client: legacy");
	/* woke up while padding: back to idle */
	CHECK(lvwr_ps_cr_timeout_action(1, 1, 2000, since, LVWR_PS_CR_TIMEOUT) == LVWR_PS_TO_ACTIVE, "active client: idle and poll");
	/* not yet */
	CHECK(lvwr_ps_cr_timeout_action(1, 0, 1999, since, LVWR_PS_CR_TIMEOUT) == LVWR_PS_TO_NONE, "dormant, not yet");
	CHECK(lvwr_ps_cr_timeout_action(1, 1, 1999, since, LVWR_PS_CR_TIMEOUT) == LVWR_PS_TO_NONE, "active, not yet");
	/* other states are left alone (the drain already served the client) */
	CHECK(lvwr_ps_cr_timeout_action(0, 0, 9000, since, LVWR_PS_CR_TIMEOUT) == LVWR_PS_TO_NONE, "not padding: nothing");
	CHECK(lvwr_ps_cr_timeout_action(1, 0, 9000, 0, LVWR_PS_CR_TIMEOUT) == LVWR_PS_TO_NONE, "since 0: nothing");
}

/* the timeout as MtPsCrQTimeout does it: remove from the FIFO, and the client is not served twice */
static void test_timeout_remove(void)
{
	unsigned char swq[LEN];
	unsigned int deq = 0, enq = 0;

	memset(swq, 0, sizeof swq);
	push(swq, &enq, 3);
	push(swq, &enq, 4);
	push(swq, &enq, 5);
	CHECK(lvwr_ps_cr_timeout_action(1, 0, 2000, 1000, LVWR_PS_CR_TIMEOUT) == LVWR_PS_TO_LEGACY, "timed out");
	CHECK(lvwr_ps_fifo_remove(swq, LEN, 4) == 1, "timed out client leaves the FIFO");
	CHECK(lvwr_ps_fifo_head(swq, LEN, &deq, enq) == 3, "head unchanged");
	lvwr_ps_fifo_pop(swq, LEN, &deq);
	CHECK(lvwr_ps_fifo_head(swq, LEN, &deq, enq) == 5, "the removed client is skipped");
}

/* disassociation: the wcid leaves the FIFO; a new client with the same wcid is queued only once */
static void test_disassoc(void)
{
	unsigned char swq[LEN];
	unsigned int deq = 0, enq = 0;

	memset(swq, 0, sizeof swq);
	push(swq, &enq, 8);
	push(swq, &enq, 9);
	CHECK(lvwr_ps_fifo_remove(swq, LEN, 8) == 1, "disassociated client removed");
	push(swq, &enq, 8);	/* the same wcid associates again and sleeps */
	CHECK(lvwr_ps_fifo_remove(swq, LEN, 8) == 1, "only the new entry is there");
	CHECK(lvwr_ps_fifo_head(swq, LEN, &deq, enq) == 9, "head is the other client");
}

/* known limit: a full FIFO with a hole at the head reports empty (needs 128 entries, at most 127 wcid) */
static void test_full_hole_limit(void)
{
	unsigned char swq[LEN];
	unsigned int deq = 0, enq = 0, i;

	memset(swq, 0, sizeof swq);
	for (i = 1; i <= LEN; i++)
		push(swq, &enq, i % 127 + 1);
	lvwr_ps_fifo_remove(swq, LEN, 2);	/* hole at deq (entry 0 holds wcid 2) */
	CHECK(lvwr_ps_fifo_head(swq, LEN, &deq, enq) == 0, "documented: full FIFO with hole at the head reads empty");
}

static void test_cap(void)
{
	CHECK(!lvwr_ps_cap_hit(0, 48), "empty queue");
	CHECK(!lvwr_ps_cap_hit(47, 48), "one below the cap");
	CHECK(lvwr_ps_cap_hit(48, 48), "at the cap: drop");
	CHECK(lvwr_ps_cap_hit(200, 48), "above the cap: drop");
	CHECK(lvwr_ps_cap_hit(47, 48) == 0 && lvwr_ps_cap_hit(48, 48) == 1, "tx_queue sum limit 48 (LVWR_PS_QUEUE_MAX)");
}

int main(void)
{
	test_head_pop();
	test_rotate();
	test_rotate_n();
	test_full();
	test_wrap();
	test_holes();
	test_timeout();
	test_cap();
	test_timeout_action();
	test_timeout_remove();
	test_disassoc();
	test_full_hole_limit();
	if (fails) {
		printf("%d check(s) failed\n", fails);
		return 1;
	}
	printf("ps_fifo_test: all checks passed\n");
	return 0;
}
