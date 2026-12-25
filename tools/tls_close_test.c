/* Host test for tls_read (crypto/tls13.c): a close by the server (end of the TCP stream, or a
 * close_notify alert) is TLS_CLOSED, apart from the errors. The records are sealed with the
 * firmware's own AEAD; the reads come from a buffer. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "tls13.c"

static uint8_t wire[256];
static size_t wire_n, wire_at;
static long at_end;	/* result of the read past the data: 0 = closed, -errno */

long x_read(int fd, void *b, size_t n)
{
	(void)fd;
	if (wire_at == wire_n)
		return at_end;
	if (n > wire_n - wire_at)
		n = wire_n - wire_at;
	memcpy(b, wire + wire_at, n);
	wire_at += n;
	return (long)n;
}

/* nothing is sent here */
long x_write(int fd, const void *b, size_t n) { (void)fd; (void)b; return (long)n; }

static tls_conn conn;

/* one record from the server, or nothing with len 0 */
static long receive(int typ, const uint8_t *d, size_t len, long end, int spoil)
{
	static const uint8_t key[32] = { 1 }, iv[12] = { 2 };
	uint8_t nn[12], out[64];
	size_t cl = len + 1 + 16;

	memset(&conn, 0, sizeof conn);
	memcpy(conn.skey, key, 32);
	memcpy(conn.siv, iv, 12);
	wire_n = wire_at = 0;
	at_end = end;
	if (len) {
		wire[0] = 23, wire[1] = 3, wire[2] = 3, wire[3] = 0, wire[4] = (uint8_t)cl;
		memcpy(wire + 5, d, len);
		wire[5 + len] = (uint8_t)typ;
		nonce(nn, conn.siv, 0);
		aead_seal(wire + 5, conn.skey, nn, wire, 5, wire + 5, len + 1);
		wire_n = 5 + cl;
		if (spoil)
			wire[wire_n - 1] ^= 1;
	}
	return tls_read(&conn, out, sizeof out);
}

int main(void)
{
	static const uint8_t data[2] = { 'h', 'i' }, notify[2] = { 1, 0 }, fatal[2] = { 2, 40 };

	assert(receive(23, data, 2, 0, 0) == 2);
	assert(receive(0, 0, 0, 0, 0) == TLS_CLOSED);			/* end of the stream */
	assert(receive(21, notify, 2, 0, 0) == TLS_CLOSED);		/* close_notify */
	assert(receive(21, fatal, 2, 0, 0) == -1);			/* an error alert */
	assert(receive(23, data, 2, 0, 1) == -1);			/* a record that does not check */
	assert(receive(0, 0, 0, -ECONNRESET, 0) == -1);
	assert(receive(0, 0, 0, -EAGAIN, 0) == TLS_AGAIN);
	puts("PASS: TLS close by the server apart from the read errors");
	return 0;
}
