/* Host test of the DHCP client's receive wait (dhcpc/src/dhcpc.c): one deadline for each
 * transmission, whatever replies for other hosts arrive meanwhile. receive_packet is cut from
 * the source by tools/test_wifi_ui.py and pasted at IMPLEMENTATION. */
#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/time.h>

typedef unsigned long long cyg_tick_count_t;	/* 10 ms */
struct dhcpc { unsigned int xid; unsigned char htype, hlen, chaddr[16], options[8]; };
typedef struct {
	int listen_socket, countdown, secs;
	unsigned int xid;
	struct dhcpc rxpkt, txpkt;
} dhcpc_if;

enum { OURS = 1, FOREIGN, BAD };

static cyg_tick_count_t now;
static cyg_tick_count_t next;	/* arrival of the next packet */
static unsigned period;		/* ticks between the packets for other hosts, 0: none */
static int before_ours;		/* packets before ours, -1: ours never comes */
static int kind, waits;
static int got = sizeof(struct dhcpc);	/* length of the datagrams */

static cyg_tick_count_t cyg_current_time(void) { return now; }
static unsigned arc4random(void) { return 0; }
#define diag_printf(...) ((void)0)

static int dhcpc_rcv(int fd, struct timeval *tv)
{
	cyg_tick_count_t end = now + tv->tv_sec * 100;

	(void)fd;
	assert(++waits < 1000 && tv->tv_sec > 0 && !tv->tv_usec);
	if (!period || next > end) {
		now = end;
		return 0;
	}
	if (next > now)
		now = next;
	next += period;
	if (before_ours > 0)
		before_ours--;
	else if (!before_ours)
		return OURS;
	return kind == BAD ? -1 : FOREIGN;
}
static int LIB_rcvinfo_read(int s, char *buf, int len)
{
	struct dhcpc p;

	memset(&p, 0, sizeof p);
	p.xid = s == OURS ? 7 : 8;
	p.htype = 1;
	p.hlen = 6;
	memset(p.options, 0x55, sizeof p.options);
	assert(len == sizeof p);
	memcpy(buf, &p, got);
	return got;
}
static void LIB_rcvinfo_close(int s) { (void)s; }

/* IMPLEMENTATION */

static dhcpc_if d;

static void start(unsigned every, int ours_after, int what)
{
	memset(&d, 0, sizeof d);
	d.countdown = 7;
	d.secs = 4;
	d.xid = 7;
	d.txpkt.htype = 1;
	d.txpkt.hlen = 6;
	now = 1000;
	period = every;
	next = now + every;
	before_ours = ours_after;
	kind = what;
	waits = 0;
}

int main(void)
{
	static const int kinds[] = { FOREIGN, BAD };
	int i, rc;

	/* nothing arrives: the whole wait, one countdown step */
	start(0, -1, 0);
	assert(receive_packet(&d) == 3 && now == 1400 && d.countdown == 6 && d.secs == 6);
	for (i = 0; i < 2; i++) {
		/* replies for others every second, or bad packets: the same deadline */
		start(100, -1, kinds[i]);
		assert(receive_packet(&d) == 3 && now == 1400 && d.countdown == 6 && d.secs == 6);
		/* arriving all the time: never later than the next whole second */
		start(30, -1, kinds[i]);
		assert(receive_packet(&d) == 3 && now >= 1400 && now <= 1500 && d.countdown == 6 && d.secs == 6);
	}
	/* ours is taken at once, after the others */
	start(100, 2, FOREIGN);
	assert(receive_packet(&d) == 0 && now == 1300 && d.countdown == 7 && d.secs == 6 && d.rxpkt.xid == 7);
	/* a server that is not there, on a network full of replies: seven transmissions in
	 * 4 + 6 + ... + 16 seconds, as on a quiet one */
	start(200, -1, FOREIGN);
	for (i = 0; (rc = receive_packet(&d)) == 3; i++)
		assert(i < 6);
	assert(rc == 2 && i == 6 && now == 1000 + 70 * 100);
	/* a datagram cut before the options is not read, whatever the last one left behind */
	start(100, 0, FOREIGN);
	d.rxpkt.xid = 7;
	d.rxpkt.htype = 1;
	d.rxpkt.hlen = 6;
	got = offsetof(struct dhcpc, options) - 1;
	assert(receive_packet(&d) == 3);
	/* a short one that is complete: the options of the packet before are gone */
	start(100, 0, FOREIGN);
	memset(d.rxpkt.options, 0xaa, sizeof d.rxpkt.options);
	got = offsetof(struct dhcpc, options) + 2;
	assert(receive_packet(&d) == 0 && d.rxpkt.options[0] == 0x55 && d.rxpkt.options[1] == 0x55);
	for (i = 2; i < (int)sizeof d.rxpkt.options; i++)
		assert(!d.rxpkt.options[i]);
	puts("PASS: DHCP client: replies for other hosts do not hold back its retransmissions");
	return 0;
}
