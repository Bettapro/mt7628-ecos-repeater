/* Host test for the pure helpers of ra305x_drivers/Jedi_7628/embedded/include/os/lvwr_ps_diag.h
 * (power save retrieve FIFO: head with holes, pop, rotation, removal; wait timeout; ps_queue limit, also from the network cluster pool;
 * drop of the oldest packet at that limit, with lvwr_ps_replace_oldest() of ap/ap_data.c).
 * Built with -DLVWR_PS_HOST_TEST; the helpers of the header use no driver types. ps_oldest_gen.h is
 * written by tools/test_wifi_ui.py with the driver function, compiled here against small stand-ins. */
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

/* the device: 600 clusters, about 219 in use at rest; limits of rtmp_def.h */
#define POOL	600
#define REST	219
#define LOW		48
#define HIGH	128
#define MIN		LVWR_PS_QUEUE_MIN
#define CAP(used)	lvwr_ps_queue_cap(used, POOL, LOW, HIGH)

static void test_pool_cap(void)
{
	CHECK(CAP(0) == HIGH, "empty pool");
	CHECK(CAP(REST) == HIGH, "pool at rest");
	CHECK(CAP(359) == HIGH, "just below 60%");
	CHECK(CAP(360) == LOW, "at 60%");
	CHECK(CAP(479) == LOW, "just below 80%");
	CHECK(CAP(480) == MIN && MIN == 8, "at 80%");
	CHECK(CAP(POOL) == MIN && CAP(POOL + 1) == MIN, "pool full");
	CHECK(lvwr_ps_queue_cap(0, 0, LOW, HIGH) == LOW, "pool size unknown");
	CHECK(lvwr_ps_queue_cap(REST, 0, LOW, HIGH) == LOW, "failed reading");
}

/* the pool gets scarce while a queue is already longer than the small limit */
static void test_pool_cap_shrinks(void)
{
	unsigned int q = 0, used = REST;

	while (!lvwr_ps_cap_hit(q, CAP(used))) {
		q++;
		used++;
	}
	CHECK(q == HIGH, "one sleeping client with a free pool gets 128");
	q = 100;
	CHECK(lvwr_ps_cap_hit(q, CAP(400)), "longer than 48 when the pool gets scarce: drop");
	CHECK(lvwr_ps_cap_hit(LOW, CAP(400)) && !lvwr_ps_cap_hit(LOW - 1, CAP(400)), "scarce pool: limit 48");
	CHECK(lvwr_ps_cap_hit(LOW, CAP(500)) && lvwr_ps_cap_hit(MIN, CAP(500)) && !lvwr_ps_cap_hit(MIN - 1, CAP(500)), "pool almost full: limit 8");
	CHECK(!lvwr_ps_cap_hit(q, CAP(300)), "pool free again: the queue grows again");
}

/* n sleeping clients flooded until every packet is refused, one cluster per packet, one client
 * after the other or in turns; returns the clusters in use at the end */
static unsigned int flood(unsigned int n, int turns, unsigned int *q)
{
	unsigned int used = REST, i, more = 1;

	memset(q, 0, n * sizeof *q);
	while (more) {
		more = 0;
		for (i = 0; i < n; i++)
			while (!lvwr_ps_cap_hit(q[i], CAP(used))) {
				q[i]++;
				used++;
				more = 1;
				if (turns)
					break;
			}
	}
	return used;
}

static void test_pool_cap_many_clients(void)
{
	unsigned int q[16], n, i, used;
	int turns;

	for (turns = 0; turns <= 1; turns++)
		for (n = 1; n <= 16; n++) {
			used = flood(n, turns, q);
			for (i = 0; i < n; i++)
				CHECK(q[i] >= MIN && q[i] <= HIGH, "every client gets at least 8, at most 128");
			/* what the variable limit adds to a fixed 48 is at most one long queue */
			CHECK(used <= REST + n * LOW + (HIGH - LOW), "at most 80 clusters more than with 48");
			/* above 80% (480 clusters) each client adds at most 8 */
			CHECK(used <= 480 + n * MIN, "at most 8 clusters for each client above 80%");
			CHECK(used < POOL, "sixteen sleeping clients do not fill the pool");
		}
	CHECK(flood(1, 0, q) == REST + HIGH, "one client: 128");
	CHECK(flood(3, 0, q) == REST + HIGH + 2 * LOW, "the first client got 128, the others 48");
	CHECK(flood(6, 0, q) == 480 + 2 * MIN, "the fourth one stops at 80%, the others get 8");
	CHECK(q[3] == 480 - (REST + HIGH + 2 * LOW) && q[4] == MIN && q[5] == MIN, "queues of the last three clients");
	flood(2, 1, q);
	CHECK(q[0] == 71 && q[1] == 70, "two clients in turns share the room below 60%");
}

/* stand-ins for what lvwr_ps_replace_oldest() uses; the queue macros have the shape of the driver's */
typedef int BOOLEAN;
typedef unsigned char UCHAR;
typedef unsigned long ULONG;
#define TRUE	1
#define FALSE	0
#define NDIS_STATUS_FAILURE	1

typedef struct _QUEUE_ENTRY { struct _QUEUE_ENTRY *Next; } QUEUE_ENTRY, *PQUEUE_ENTRY;
typedef struct { PQUEUE_ENTRY Head, Tail; unsigned int Number; } QUEUE_HEADER, *PQUEUE_HEADER;
struct pkt { QUEUE_ENTRY link; int seq, mgmt, eapol, dhcp, wai, freed; };
typedef struct pkt *PNDIS_PACKET;
typedef struct { int irq_lock; } RTMP_ADAPTER;
typedef struct { QUEUE_HEADER tx_queue[4]; BOOLEAN enq_cap; unsigned int enqCount, token, drops; } STA_TR_ENTRY;

static int depth, locks;
#define RTMP_IRQ_LOCK(l, f)		{ (void)(l); (f) = 0; depth++; locks++; }
#define RTMP_IRQ_UNLOCK(l, f)	{ (void)(l); (void)(f); depth--; }
#define QUEUE_ENTRY_TO_PACKET(e)	((PNDIS_PACKET)(e))
#define PACKET_TO_QUEUE_ENTRY(p)	(&(p)->link)
#define RemoveHeadQueue(q)	(q)->Head; \
{ \
	if ((q)->Head) { \
		PQUEUE_ENTRY n = (q)->Head->Next; \
		(q)->Head->Next = NULL; \
		(q)->Head = n; \
		if (!n) \
			(q)->Tail = NULL; \
		(q)->Number--; \
	} \
}
#define InsertTailQueueAc(ad, tr, q, e)	{ \
	(void)(ad); (void)(tr); \
	(e)->Next = NULL; \
	if ((q)->Tail) \
		(q)->Tail->Next = (e); \
	else \
		(q)->Head = (e); \
	(q)->Tail = (e); \
	(q)->Number++; \
}
#define RTMP_GET_PACKET_MGMT_PKT(p)	((p)->mgmt)
#define RTMP_GET_PACKET_EAPOL(p)	((p)->eapol)
#define RTMP_GET_PACKET_DHCP(p)		((p)->dhcp)
#define RTMP_GET_PACKET_WAI(p)		((p)->wai)
#define RELEASE_NDIS_PACKET(ad, p, s)	{ (void)(ad); (void)(s); CHECK(depth == 0, "released outside the lock"); (p)->freed++; }

#include "ps_oldest_gen.h"

#define BURST	1000
static struct pkt pkts[BURST];

/* what APSendPacket does for a sleeping client: at the limit replace the oldest or drop the new
 * one, otherwise queue it (rtmp_enq_req: tail of tx_queue, one tx_swq slot, enqCount) */
static void sim_send(RTMP_ADAPTER *ad, STA_TR_ENTRY *tr, unsigned char *swq, unsigned int *enq,
	unsigned int ac, struct pkt *p, unsigned int cap)
{
	unsigned int i, sum = 0;

	for (i = 0; i < 4; i++)
		sum += tr->tx_queue[i].Number;
	if (lvwr_ps_cap_hit(sum, cap)) {
		tr->drops++;
		if (!lvwr_ps_replace_oldest(ad, tr, (UCHAR)ac, p, FALSE))
			p->freed++;
		return;
	}
	if (!push(swq, enq, 1)) {
		p->freed++;
		return;
	}
	InsertTailQueueAc(ad, tr, &tr->tx_queue[ac], &p->link);
	tr->enqCount++;
}

static unsigned int slots(const unsigned char *swq)
{
	unsigned int i, n = 0;

	for (i = 0; i < LEN; i++)
		n += swq[i] != 0;
	return n;
}

/* a long burst, with the dequeue taking one slot (to a token) per packet, as for a client in power
 * save, or never taking any */
static void burst(unsigned int cap, int consume)
{
	RTMP_ADAPTER ad = { 0 };
	STA_TR_ENTRY tr;
	unsigned char swq[LEN];
	unsigned int deq = 0, enq = 0, i, freed = 0;
	PQUEUE_ENTRY e;

	memset(&tr, 0, sizeof tr);
	memset(swq, 0, sizeof swq);
	memset(pkts, 0, sizeof pkts);
	tr.enq_cap = TRUE;
	for (i = 0; i < BURST; i++) {
		pkts[i].seq = (int)i;
		sim_send(&ad, &tr, swq, &enq, 0, &pkts[i], cap);
		if (consume && swq[deq]) {
			lvwr_ps_fifo_pop(swq, LEN, &deq);
			tr.token++;
		}
		CHECK(tr.tx_queue[0].Number <= cap, "never above the limit");
		CHECK(slots(swq) + tr.token == tr.tx_queue[0].Number, "one slot or token per queued packet");
	}
	CHECK(tr.tx_queue[0].Number == cap && tr.enqCount == cap, "counters after the burst");
	CHECK(tr.drops == BURST - cap, "one drop counted for each packet lost");
	for (e = tr.tx_queue[0].Head, i = BURST - cap; e; e = e->Next, i++) {
		CHECK(QUEUE_ENTRY_TO_PACKET(e)->seq == (int)i && !QUEUE_ENTRY_TO_PACKET(e)->freed, "the newest are kept, in order");
		if (!e->Next)
			CHECK(tr.tx_queue[0].Tail == e, "tail of the queue");
	}
	CHECK(i == BURST, "exactly the last packets of the burst");
	for (i = 0; i < BURST; i++) {
		CHECK(pkts[i].freed == (i < BURST - cap), "the oldest are released once");
		freed += pkts[i].freed;
	}
	CHECK(freed == BURST - cap && depth == 0, "released packets and lock balance");
}

static void test_drop_oldest_burst(void)
{
	burst(48, 1);
	burst(128, 1);
	burst(48, 0);
	burst(1, 1);
}

static void test_drop_oldest_refused(void)
{
	RTMP_ADAPTER ad = { 0 };
	STA_TR_ENTRY tr;
	struct pkt a, b, c, d;
	int *flag[4] = { &a.mgmt, &a.eapol, &a.dhcp, &a.wai };
	unsigned int i;

	memset(&tr, 0, sizeof tr);
	memset(&a, 0, sizeof a);
	b = c = d = a;
	tr.enq_cap = TRUE;
	CHECK(!lvwr_ps_replace_oldest(&ad, &tr, 0, &c, FALSE) && !tr.tx_queue[0].Head, "empty AC: the new one is dropped");
	InsertTailQueueAc(&ad, &tr, &tr.tx_queue[0], &a.link);
	InsertTailQueueAc(&ad, &tr, &tr.tx_queue[0], &b.link);
	CHECK(!lvwr_ps_replace_oldest(&ad, &tr, 1, &c, FALSE), "another AC is never touched");
	for (i = 0; i < 4; i++) {
		*flag[i] = 1;
		CHECK(!lvwr_ps_replace_oldest(&ad, &tr, 0, &c, FALSE), "management, EAPOL, DHCP and WAI are kept");
		*flag[i] = 0;
	}
	CHECK(!lvwr_ps_replace_oldest(&ad, &tr, 0, &c, TRUE), "U-APSD: as before");
	tr.enq_cap = FALSE;
	CHECK(!lvwr_ps_replace_oldest(&ad, &tr, 0, &c, FALSE), "client that cannot enqueue");
	tr.enq_cap = TRUE;
	CHECK(tr.tx_queue[0].Head == &a.link && tr.tx_queue[0].Tail == &b.link && tr.tx_queue[0].Number == 2, "queue unchanged");
	CHECK(!a.freed && !b.freed && !c.freed && depth == 0, "nothing released, lock balanced");

	/* only the head is looked at: a protected frame behind it does not stop the drop */
	b.eapol = 1;
	c.dhcp = 1;
	CHECK(lvwr_ps_replace_oldest(&ad, &tr, 0, &c, FALSE) && a.freed == 1, "plain head dropped");
	CHECK(tr.tx_queue[0].Head == &b.link && tr.tx_queue[0].Tail == &c.link && tr.tx_queue[0].Number == 2, "new one at the tail");
	CHECK(!lvwr_ps_replace_oldest(&ad, &tr, 0, &d, FALSE) && !b.freed, "protected frame now at the head");
}

static void test_droppable(void)
{
	CHECK(lvwr_ps_droppable(0, 0, 0, 0, 0), "plain data");
	CHECK(!lvwr_ps_droppable(1, 0, 0, 0, 0), "U-APSD");
	CHECK(!lvwr_ps_droppable(0, 1, 0, 0, 0) && !lvwr_ps_droppable(0, 0, 0x04, 0, 0)
		&& !lvwr_ps_droppable(0, 0, 0, 0x02, 0) && !lvwr_ps_droppable(0, 0, 0, 0, 0x08), "flag bits");
}

/* one client watched once a second; returns the action of the last tick */
static unsigned char seen;
static unsigned int since;

static int watch(int kind, unsigned char state, unsigned int now)
{
	return lvwr_ps_stuck_action(kind, state, &seen, &since, now, LVWR_PS_STUCK_TIMEOUT);
}

/* state values of the driver: any distinct numbers would do */
#define ST_START	1
#define ST_GOING	2
#define ST_WAIT		3

static void test_stuck_timeout(void)
{
	unsigned int t;

	since = 0;
	for (t = 100; t < 1100; t += 100)
		CHECK(watch(LVWR_PS_STUCK_TOKENS, ST_GOING, t) == LVWR_PS_STUCK_NONE, "not before 10 s from the first sight");
	CHECK(watch(LVWR_PS_STUCK_TOKENS, ST_GOING, 1100) == LVWR_PS_STUCK_TOKENS, "10 s: tokens again");
	for (t = 1200; t < 2200; t += 100)
		CHECK(watch(LVWR_PS_STUCK_TOKENS, ST_GOING, t) == LVWR_PS_STUCK_NONE, "not repeated at every tick");
	CHECK(watch(LVWR_PS_STUCK_TOKENS, ST_GOING, 2200) == LVWR_PS_STUCK_TOKENS, "still stuck: again after 10 s");

	since = 0;
	watch(LVWR_PS_STUCK_CLEAR, ST_WAIT, 0);	/* tick 0: the stamp is not "not watched" */
	CHECK(since == 1 && watch(LVWR_PS_STUCK_CLEAR, ST_WAIT, 1001) == LVWR_PS_STUCK_CLEAR, "WAIT_EVENT: clear again");

	since = 0;
	watch(LVWR_PS_STUCK_TOKENS, ST_START, 0xFFFFFF00u);
	CHECK(watch(LVWR_PS_STUCK_TOKENS, ST_START, 700) == LVWR_PS_STUCK_NONE, "wraparound: 956 ticks");
	CHECK(watch(LVWR_PS_STUCK_TOKENS, ST_START, 800) == LVWR_PS_STUCK_TOKENS, "wraparound: 1056 ticks");
}

static void test_stuck_state_change(void)
{
	since = 0;
	watch(LVWR_PS_STUCK_TOKENS, ST_START, 100);
	CHECK(watch(LVWR_PS_STUCK_TOKENS, ST_GOING, 1000) == LVWR_PS_STUCK_NONE && since == 1000, "new state: new watch");
	CHECK(watch(LVWR_PS_STUCK_TOKENS, ST_GOING, 1100) == LVWR_PS_STUCK_NONE, "the old time does not count");
	CHECK(watch(LVWR_PS_STUCK_CLEAR, ST_WAIT, 1900) == LVWR_PS_STUCK_NONE && since == 1900, "tokens back before the timeout");
	CHECK(watch(LVWR_PS_STUCK_NONE, 0, 2500) == LVWR_PS_STUCK_NONE && since == 0, "idle: not watched");
	CHECK(watch(LVWR_PS_STUCK_CLEAR, ST_WAIT, 9000) == LVWR_PS_STUCK_NONE && since == 9000, "back after idle: from zero");
	since = 0;	/* the driver does this when a new retrieve starts */
	CHECK(watch(LVWR_PS_STUCK_CLEAR, ST_WAIT, 20000) == LVWR_PS_STUCK_NONE, "new cycle: from zero");
}

static void test_rx_reset_drop(void)
{
	unsigned int n = 0;
	int i, hits = 0;

	for (i = 0; i < 1000; i++)
		hits += lvwr_ps_rx_reset_drop(0, &n);
	CHECK(hits == 0 && n == 0, "lack of buffers without a reset: nothing counted");
	for (i = 0; i < 10; i++)
		CHECK(lvwr_ps_rx_reset_drop(1, &n) == 0, "after a reset: first 10 frames");
	CHECK(lvwr_ps_rx_reset_drop(1, &n) == 1 && n == 0, "11th frame: recovery, count cleared");
	CHECK(lvwr_ps_rx_in_reset(1, 0) && !lvwr_ps_rx_in_reset(1, 1), "after a reset only ring 0 is dropped");
	CHECK(!lvwr_ps_rx_in_reset(0, 0) && !lvwr_ps_rx_in_reset(0, 1), "no reset: nothing dropped");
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
	test_pool_cap();
	test_pool_cap_shrinks();
	test_pool_cap_many_clients();
	test_droppable();
	test_drop_oldest_refused();
	test_drop_oldest_burst();
	test_timeout_action();
	test_timeout_remove();
	test_disassoc();
	test_full_hole_limit();
	test_stuck_timeout();
	test_stuck_state_change();
	test_rx_reset_drop();
	if (fails) {
		printf("%d check(s) failed\n", fails);
		return 1;
	}
	printf("ps_fifo_test: all checks passed\n");
	return 0;
}
