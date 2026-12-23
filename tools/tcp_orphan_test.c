/* TCP timers: a connection closed by the application does not hold its socket for minutes. */
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/types.h>

#define hz 100
static int ticks = 1000;

#define TCPS_ESTABLISHED	4
#define TCPS_CLOSE_WAIT		5
#define TCPS_FIN_WAIT_1		6
#define TCPS_CLOSING		7
#define TCPS_LAST_ACK		8
#define TCPS_FIN_WAIT_2		9
#define TCPS_TIME_WAIT		10
#define SS_NOFDREF		0x0001
#define TCPTV_KEEPCNT		4
#define TCPTV_ORPHAN_FINWAIT2	(20 * hz)
#define TCPTV_ORPHAN_STALL	(60 * hz)
#define splnet()		0
#define splx(s)			(void)(s)

struct callout { int active, due; void (*func)(void *); void *arg; };
#define callout_stop(c)		((c)->active = 0)
#define callout_deactivate(c)	((c)->active = 0)
#define callout_active(c)	((c)->active)
#define callout_pending(c)	((c)->active && ticks < (c)->due)
#define callout_reset(c, t, f, a) \
	((c)->active = 1, (c)->due = ticks + (t), (c)->func = (f), (c)->arg = (a))

struct socket { int so_state, so_options; };
struct inpcb { struct inpcb *next; struct socket *inp_socket; void *inp_ppcb; };
struct tcpcb {
	int t_state;
	u_int snd_una, t_orphan_una, t_orphan_since;
	u_long t_rcvtime;
	struct callout *tt_2msl, *tt_persist, *tt_keep, *tt_rexmt;
	struct inpcb *t_inpcb;
};
static struct { struct inpcb **listhead; } tcbinfo;
static struct inpcb *pcbs;
#define LIST_FIRST(head)	(*(head))
#define LIST_NEXT(elm, field)	((elm)->next)
#define intotcpcb(inp)		((struct tcpcb *)(inp)->inp_ppcb)

static int tcp_keepintvl = 75 * hz;

struct conn {
	struct inpcb inp;
	struct tcpcb tp;
	struct socket so;
	struct callout c2msl, persist, keep, rexmt;
};

static int closed, dropped;

static struct tcpcb *tcp_close(struct tcpcb *tp)
{
	struct inpcb **p;

	for (p = &pcbs; *p != tp->t_inpcb; p = &(*p)->next)
		assert(*p);
	*p = tp->t_inpcb->next;
	free(tp->t_inpcb);	/* inp is the first member of conn */
	closed++;
	return NULL;
}

static struct tcpcb *tcp_drop(struct tcpcb *tp, int error)
{
	assert(error == ETIMEDOUT);
	dropped++;
	return tcp_close(tp);
}

/* IMPLEMENTATION */

static struct conn *conn_new(int state, int orphan)
{
	struct conn *c = calloc(1, sizeof(*c));

	c->inp.inp_socket = &c->so;
	c->inp.inp_ppcb = &c->tp;
	c->so.so_state = orphan ? SS_NOFDREF : 0;
	c->tp.t_inpcb = &c->inp;
	c->tp.t_state = state;
	c->tp.snd_una = 5000;
	c->tp.t_rcvtime = ticks;
	c->tp.tt_2msl = &c->c2msl;
	c->tp.tt_persist = &c->persist;
	c->tp.tt_keep = &c->keep;
	c->tp.tt_rexmt = &c->rexmt;
	c->inp.next = pcbs;
	pcbs = &c->inp;
	return c;
}

static int alive(struct conn *c)
{
	struct inpcb *inp;

	for (inp = pcbs; inp; inp = inp->next)
		if (inp == &c->inp)
			return 1;
	return 0;
}

/* Advance the clock: slow timeout every 500 ms, then the 2MSL callouts. */
static void run(int seconds)
{
	struct inpcb *inp, *next;
	int i;

	for (i = 0; i < seconds * 2; i++) {
		ticks += hz / 2;
		tcp_slowtimo();
		for (inp = pcbs; inp; inp = next) {
			struct tcpcb *tp = intotcpcb(inp);
			next = inp->next;
			if (tp->tt_2msl->active && ticks >= tp->tt_2msl->due)
				tp->tt_2msl->func(tp->tt_2msl->arg);
		}
	}
}

static void reset(void)
{
	while (pcbs)
		tcp_close(intotcpcb(pcbs));
	closed = dropped = 0;
}

int main(void)
{
	struct conn *a, *b;
	int i, states[] = { TCPS_FIN_WAIT_1, TCPS_CLOSING, TCPS_LAST_ACK };

	tcbinfo.listhead = &pcbs;
	tcp_slowtimo();

	/* FIN_WAIT_2 after close(): about 20 s, without a reset */
	a = conn_new(TCPS_FIN_WAIT_2, 1);
	callout_reset(a->tp.tt_2msl, tcp_maxidle, tcp_timer_2msl, &a->tp);
	run(19);
	assert(alive(a));
	run(2);
	assert(!alive(a) && closed == 1 && dropped == 0);
	reset();

	/* the same connection still held by the application keeps the 2MSL timer */
	a = conn_new(TCPS_FIN_WAIT_2, 0);
	callout_reset(a->tp.tt_2msl, tcp_maxidle, tcp_timer_2msl, &a->tp);
	run(299);
	assert(alive(a));
	run(80);
	assert(!alive(a) && dropped == 0);
	reset();

	/* shutdown() first, close() much later: the 20 s start at close() */
	a = conn_new(TCPS_FIN_WAIT_2, 0);
	run(100);
	a->so.so_state = SS_NOFDREF;
	run(19);
	assert(alive(a));
	run(2);
	assert(!alive(a));
	reset();

	/* the ACK of our FIN is progress: 20 s from there */
	a = conn_new(TCPS_FIN_WAIT_1, 1);
	run(50);
	a->tp.snd_una++;
	a->tp.t_state = TCPS_FIN_WAIT_2;
	run(19);
	assert(alive(a));
	run(2);
	assert(!alive(a) && dropped == 0);
	reset();

	/* zero window: the peer answers every probe but acks nothing new */
	a = conn_new(TCPS_FIN_WAIT_1, 1);
	for (i = 0; i < 11; i++) {
		a->tp.t_rcvtime = ticks;
		run(5);
		assert(alive(a));
	}
	a->tp.t_rcvtime = ticks;
	run(7);
	assert(!alive(a) && dropped == 1);
	reset();

	/* peer gone: unacked data or FIN, all pcbs expiring in one pass */
	for (i = 0; i < 3; i++)
		conn_new(states[i], 1);
	run(59);
	assert(dropped == 0);
	run(2);
	assert(dropped == 3 && pcbs == NULL);
	reset();

	/* a slow peer that keeps acking is never cut off */
	a = conn_new(TCPS_FIN_WAIT_1, 1);
	b = conn_new(TCPS_LAST_ACK, 1);
	for (i = 0; i < 40; i++) {
		run(55);
		a->tp.snd_una += 1;
		b->tp.snd_una += 1460;
		assert(alive(a) && alive(b));
	}
	run(62);
	assert(dropped == 2);
	reset();

	/* open connections, and those not accepted yet, are left alone */
	for (i = 0; i < 3; i++)
		conn_new(states[i], 0);
	conn_new(TCPS_ESTABLISHED, 0);
	conn_new(TCPS_ESTABLISHED, 1);
	conn_new(TCPS_CLOSE_WAIT, 1);
	run(3600);
	assert(closed == 0);
	reset();

	/* TIME_WAIT lasts 2 MSL as before */
	a = conn_new(TCPS_TIME_WAIT, 1);
	callout_reset(a->tp.tt_2msl, 2 * 5 * hz, tcp_timer_2msl, &a->tp);
	run(9);
	assert(alive(a));
	run(2);
	assert(!alive(a) && dropped == 0);
	reset();

	puts("PASS: orphaned TCP connections expire, open and progressing ones do not");
	return 0;
}
