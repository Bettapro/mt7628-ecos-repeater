/* Host test for cli/telnet_auth.h: attempt limit and discard of queued input.
 * Built by tools/test_wifi_ui.py with -DCMD_PROC_AUTH_HOST_TEST and -I cli. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "telnet_auth.h"

struct fake {
	int queued;	/* bytes waiting */
	int closed;	/* peer closed: read returns 0 */
	int reads;
	int fail_after;	/* reads that succeed before an error (0 = never) */
};

static int f_avail(void *c)
{
	struct fake *f = c;
	return f->queued > 0 || f->closed;
}

static int f_rd(void *c, unsigned char *b, int len)
{
	struct fake *f = c;
	int n;
	(void)b;
	f->reads++;
	if (f->fail_after && f->reads > f->fail_after)
		return -1;
	if (f->queued <= 0)
		return f->closed ? 0 : -1;
	n = f->queued < len ? f->queued : len;
	f->queued -= n;
	return n;
}

int main(void)
{
	struct fake f;
	int i;

	{
		int conn = 0, delay = 0, t, k;
		int want[8] = {200, 400, 600, 800, 1000, 1000, 1000, 1000};

		assert(telnet_auth_register_fail(&conn, &delay, &t) == TELNET_AUTH_RETRY && t == 200);
		assert(telnet_auth_register_fail(&conn, &delay, &t) == TELNET_AUTH_RETRY && t == 400);
		assert(telnet_auth_register_fail(&conn, &delay, &t) == TELNET_AUTH_CLOSE && t == 600);
		/* new connection: per-connection counter restarts, the delay keeps growing */
		conn = 0;
		assert(telnet_auth_register_fail(&conn, &delay, &t) == TELNET_AUTH_RETRY && t == 800);
		assert(telnet_auth_register_fail(&conn, &delay, &t) == TELNET_AUTH_RETRY && t == 1000);
		assert(telnet_auth_register_fail(&conn, &delay, &t) == TELNET_AUTH_CLOSE && t == 1000);
		/* successful login: both counters back to zero */
		conn = delay = 0;
		for (k = 0; k < 8; k++) {
			telnet_auth_register_fail(&conn, &delay, &t);
			assert(t == want[k]);
			if (conn >= TELNET_AUTH_MAX_FAILS)
				conn = 0;
		}
	}
	assert(TELNET_AUTH_MAX_FAILS == 3);

	memset(&f, 0, sizeof(f));
	assert(telnet_drain_input(&f, f_avail, f_rd) == 0 && f.reads == 0);

	f.queued = 10;
	assert(telnet_drain_input(&f, f_avail, f_rd) == 10 && f.queued == 0);

	memset(&f, 0, sizeof(f));
	f.queued = 200;
	assert(telnet_drain_input(&f, f_avail, f_rd) == 200 && f.queued == 0);

	/* endless flood: stops at the limit */
	memset(&f, 0, sizeof(f));
	f.queued = 1000000;
	i = telnet_drain_input(&f, f_avail, f_rd);
	assert(i >= TELNET_DRAIN_MAX_BYTES && i < TELNET_DRAIN_MAX_BYTES + TELNET_DRAIN_CHUNK);
	assert(f.queued > 0);

	/* closed peer with data still queued: reported, no further reading */
	memset(&f, 0, sizeof(f));
	f.closed = 1;
	assert(telnet_drain_input(&f, f_avail, f_rd) == -1 && f.reads == 1);

	printf("PASS\n");
	return 0;
}
