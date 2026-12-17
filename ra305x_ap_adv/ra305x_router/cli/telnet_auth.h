/* Telnet login helpers for cli/cmd_proc.c: attempt limit and discard of the
 * input queued while a wrong password was being refused.
 * Pure functions, so tools/telnet_auth_test.c can build them on the host. */
#ifndef TELNET_AUTH_H
#define TELNET_AUTH_H

/* wrong passwords allowed on one connection; the last one closes it */
#define TELNET_AUTH_MAX_FAILS	3
/* upper bounds of one discard pass, so a flooding client cannot hold the thread */
#define TELNET_DRAIN_MAX_BYTES	4096
#define TELNET_DRAIN_CHUNK	64

#define TELNET_AUTH_RETRY	0
#define TELNET_AUTH_CLOSE	1

/* Register one wrong password. conn_fails counts them on the current connection
 * (the third closes it); delay_fails counts them since the last successful login
 * and sets the growing pause (*pause_ticks), so reconnecting does not shorten it.
 * Returns TELNET_AUTH_RETRY or TELNET_AUTH_CLOSE. */
static inline int telnet_auth_register_fail(int *conn_fails, int *delay_fails, int *pause_ticks)
{
	(*conn_fails)++;
	(*delay_fails)++;
	*pause_ticks = 200 * (*delay_fails < 5 ? *delay_fails : 5);
	return *conn_fails >= TELNET_AUTH_MAX_FAILS ? TELNET_AUTH_CLOSE : TELNET_AUTH_RETRY;
}

/* Discard the input already queued: avail() tells whether data can be read
 * without blocking, rd() reads at most len bytes (0 = closed, <0 = error).
 * Returns the bytes discarded, or -1 if the peer closed or failed. */
static inline int telnet_drain_input(void *ctx, int (*avail)(void *),
				     int (*rd)(void *, unsigned char *, int))
{
	unsigned char tmp[TELNET_DRAIN_CHUNK];
	int total = 0, n;

	while (total < TELNET_DRAIN_MAX_BYTES && avail(ctx) > 0) {
		n = rd(ctx, tmp, sizeof(tmp));
		if (n <= 0)
			return -1;
		total += n;
	}
	return total;
}

#endif
