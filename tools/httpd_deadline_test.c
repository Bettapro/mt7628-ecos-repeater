/* Host test of the output of the web server (httpd/src/httpd.c): a client that reads too
 * slowly is reset instead of holding the single worker; the time the server takes to
 * produce the answer does not count against the client. */
#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <sys/socket.h>

#define SNDBUF	16384
#define TOTAL	(200*1024)

typedef unsigned long long cyg_tick_count_t;
typedef struct { int conn_fd; } http_req;

/* the socket: its send buffer is emptied by the client at 'rate' bytes per second */
static unsigned long now;
static unsigned long queued, credit, rate, waited;
static int lowat, nbio, linger0, fail_errno;
static char wire[TOTAL], page[TOTAL];
static int wired;

static cyg_tick_count_t cyg_current_time(void) { return now; }

static void pass(unsigned long ticks)
{
	unsigned long n;

	now += ticks;
	credit += rate * ticks;
	n = credit / 100;
	credit %= 100;
	queued -= n < queued ? n : queued;
}

static int fake_send(int fd, const void *p, int n, int flags)
{
	int space = SNDBUF - (int)queued;

	(void)fd; (void)flags;
	assert(nbio && n > 0);		/* a blocking send would not come back */
	if (fail_errno) {
		errno = fail_errno;
		return -1;
	}
	if (space < n && space < lowat) {
		errno = EWOULDBLOCK;
		return -1;
	}
	if (n > space)
		n = space;
	assert(wired + n <= TOTAL);
	memcpy(wire + wired, p, n);
	wired += n;
	queued += n;
	return n;
}

static int fake_select(int nfd, fd_set *in, fd_set *out, fd_set *ex, struct timeval *tv)
{
	unsigned long t, max = tv->tv_sec * 100 + tv->tv_usec / 10000;

	(void)nfd; (void)ex;
	assert(!in && out && max > 0);
	for (t = 0; t < max && SNDBUF - (int)queued < lowat; t++) {
		pass(1);
		waited++;
	}
	assert(waited < 100000);
	return SNDBUF - (int)queued >= lowat;
}

static int fake_setsockopt(int fd, int level, int name, const void *value, unsigned int len)
{
	(void)fd;
	assert(level == SOL_SOCKET);
	if (name == SO_SNDLOWAT)
		lowat = *(const int *)value;
	else {
		const struct linger *lg = value;

		assert(name == SO_LINGER && len == sizeof(*lg));
		linger0 = lg->l_onoff && lg->l_linger == 0;
	}
	return 0;
}

static int fake_ioctl(int fd, unsigned long what, int *value)
{
	(void)fd;
	assert(what == FIONBIO);
	nbio = *value;
	return 0;
}

#define select		fake_select
#define send		fake_send
#define setsockopt	fake_setsockopt
#define ioctl		fake_ioctl

/* IMPLEMENTATION */

static http_req req = { 7 };

/* a new connection, on the worker that served the previous one */
static void start(unsigned long bytes_per_second)
{
	queued = credit = waited = 0;
	lowat = 2048;
	nbio = linger0 = fail_errno = wired = 0;
	rate = bytes_per_second;
	httpd_out_start(req.conn_fd);
}

/* the answer in writes of 'piece' bytes, the server busy 'think' ticks before each */
static void answer(int size, int piece, unsigned long think)
{
	int i, n;

	for (i = 0; i < size; i += n) {
		n = size - i < piece ? size - i : piece;
		pass(think);
		assert(httpd_write(&req, page + i, n) == n);
		assert(!nbio);
	}
	httpd_flush(&req);
	assert(!nbio);
}

static void served(int size)
{
	assert(!httpd_out.dead && !linger0 && httpd_flush(&req) == 0);
	assert(wired == size && !memcmp(wire, page, size));
}

/* reset after about 'seconds' blocked in send (the send buffer filled at the start
 * counts as sent: the limit may come a little later) */
static void reset_after(unsigned long seconds)
{
	assert(httpd_out.dead && linger0 && httpd_flush(&req) == EOF);
	assert(waited >= seconds * 100 && waited < (seconds + 4) * 100);
}

int main(void)
{
	int i, round;

	for (i = 0; i < TOTAL; i++)
		page[i] = (char)(i * 31 + (i >> 11));

	/* the second round runs across the wrap of the tick count */
	for (round = 0; round < 2; round++) {
		unsigned long base = round ? ULONG_MAX - 500 : 1000;

		/* slow reader of a page sent in one call, and of one built in small writes */
		now = base; start(100); answer(27000, 27000, 0); reset_after(30);
		now = base; start(500); answer(60000, 200, 0); reset_after(30);
		/* above the minimum rate: served however long it takes (about 3 minutes) */
		now = base; start(1100); answer(TOTAL, TOTAL, 0);
		served(TOTAL);
		assert(waited > 15000);
		now = base; start(2000); answer(60000, 333, 0); served(60000);
		/* reads nothing: the limit of a send without progress */
		now = base; start(0); answer(40000, 40000, 0); reset_after(10);
		/* slow server, 10 minutes for the answer: a healthy client is kept */
		now = base; start(100000); answer(60000, 1000, 1000); served(60000);
		now = base; start(1100); answer(60000, 20000, 20000); served(60000);
	}

	/* the next connection starts from zero */
	start(100); answer(40000, 40000, 0); reset_after(30);
	start(2000); answer(3000, 1460, 0); served(3000);
	start(2000); answer(1460, 1460, 0); served(1460);

	/* the client is gone: the rest is dropped, without a reset of its own */
	start(2000); fail_errno = EPIPE; answer(5000, 500, 0);
	assert(httpd_out.dead && !linger0 && wired == 0);

	printf("PASS httpd_deadline\n");
	return 0;
}
