/* Host test of the table of the accepted, not yet readable connections of the web server
 * (httpd/src/httpd.c): which connections reach the single worker and which are dropped,
 * and how long the worker waits for the headers of one. */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#define LS	3		/* listener socket */
#define FDS	200

typedef unsigned long long cyg_tick_count_t;
typedef unsigned long cyg_handle_t;
struct listen_sock { int s; unsigned int access; };
struct httpmsg { int fd; struct listen_sock *ls; unsigned int ip; int lif; unsigned long ready; };

static struct listen_sock listener[1] = { { LS, 0 } };
static int (*http_access_check)(struct sockaddr *client_address);
static cyg_handle_t httpd_conn_mbox_hdl;
static cyg_tick_count_t now;

/* the connections: state, and the ones still queued on the listener (in arrival order) */
static struct { unsigned int ip; int open, readable, reset, linger0, worker; } conn[FDS];
static int queue[FDS], queued, taken, next_fd;
static int mbox_room, logs, last_logged;
/* header wait: queued requests from tick queued_at, data on the socket at data_at */
static cyg_tick_count_t queued_at, data_at;

static cyg_tick_count_t cyg_current_time(void) { return now; }
static void cyg_thread_delay(int ticks) { (void)ticks; }

static void diag_printf(const char *format, ...)
{
	va_list ap;

	assert(strstr(format, "worker queue full"));
	va_start(ap, format);
	last_logged = va_arg(ap, unsigned int);
	va_end(ap);
	logs++;
}

static int cyg_mbox_tryput(cyg_handle_t h, void *item)
{
	struct httpmsg *msg = item;

	(void)h;
	if (mbox_room == 0)
		return 0;
	mbox_room--;
	assert(conn[msg->fd].open && msg->ip == conn[msg->fd].ip && msg->ls == &listener[0]);
	conn[msg->fd].worker++;
	free(msg);
	return 1;
}

static int cyg_mbox_peek(cyg_handle_t h)
{
	(void)h;
	return now >= queued_at;
}

static int fake_select(int nfd, fd_set *in, fd_set *out, fd_set *ex, struct timeval *tv)
{
	int fd, n = 0;

	(void)out; (void)ex;
	for (fd = 0; fd < nfd; fd++) {
		if (!FD_ISSET(fd, in))
			continue;
		if (fd == LS ? taken < queued : conn[fd].open && conn[fd].readable)
			n++;
		else
			FD_CLR(fd, in);
	}
	/* a wait with nothing ready: its time passes, then the data may be there */
	if (n == 0 && tv && tv->tv_usec) {
		now += tv->tv_usec / 10000;
		if (now >= data_at)
			for (fd = 0; fd < nfd; fd++)
				conn[fd].readable = conn[fd].open;
	}
	return n;
}

static int fake_accept(int s, struct sockaddr *addr, void *len)
{
	struct sockaddr_in *in = (struct sockaddr_in *)addr;

	(void)len;
	assert(s == LS && taken < queued);	/* with an empty queue the daemon would block */
	memset(in, 0, sizeof(*in));
	in->sin_addr.s_addr = htonl(conn[queue[taken]].ip);
	return queue[taken++];
}

static int fake_setsockopt(int fd, int level, int name, const void *value, unsigned int len)
{
	const struct linger *lg = value;

	assert(level == SOL_SOCKET && name == SO_LINGER && len == sizeof(*lg));
	conn[fd].linger0 = lg->l_onoff && lg->l_linger == 0;
	return 0;
}

static int fake_close(int fd)
{
	assert(conn[fd].open && !conn[fd].worker);
	conn[fd].open = 0;
	conn[fd].reset = conn[fd].linger0;
	return 0;
}

#define select		fake_select
#define accept		fake_accept
#define setsockopt	fake_setsockopt
#define close		fake_close
#define LEA_DBG(...)

/* IMPLEMENTATION */

static void reset(void)
{
	int k;

	memset(conn, 0, sizeof(conn));
	queued = taken = logs = last_logged = 0;
	next_fd = 10;
	now = 5000;
	mbox_room = FDS;
	queued_at = data_at = ~0ULL;
	httpd_drops = 0;
	httpd_drop_logged = 0;
	for (k = 0; k < HTTPD_PEND_MAX; k++)
		httpd_pend[k].fd = -1;
}

/* a connection arrives on the listener */
static int arrive(unsigned int ip, int readable)
{
	int fd = next_fd++;

	assert(fd < FDS);
	conn[fd].ip = ip;
	conn[fd].open = 1;
	conn[fd].readable = readable;
	queue[queued++] = fd;
	return fd;
}

/* one round of the daemon loop, one tick long */
static void daemon_round(void)
{
	fd_set fds;
	int maxfd = LS;

	now++;
	httpd_drop_report(now);
	FD_ZERO(&fds);
	FD_SET(LS, &fds);
	httpd_pend_watch(now, &fds, &maxfd);
	if (select(maxfd + 1, &fds, NULL, NULL, NULL) > 0) {
		httpd_pend_dispatch(&fds);
		if (FD_ISSET(LS, &fds))
			httpd_accept(0);
	}
}

static void rounds(void)
{
	int i;

	for (i = 0; i < 20; i++)
		daemon_round();
	assert(taken == queued);
}

static int pending(void)
{
	int k, n = 0;

	for (k = 0; k < HTTPD_PEND_MAX; k++)
		if (httpd_pend[k].fd >= 0) {
			assert(conn[httpd_pend[k].fd].open && !conn[httpd_pend[k].fd].worker);
			n++;
		}
	return n;
}

static int count(int first, int last, int what)	/* 0: open, 1: reset, 2: at the worker */
{
	int fd, n = 0;

	for (fd = first; fd <= last; fd++)
		n += what == 0 ? conn[fd].open : what == 1 ? conn[fd].reset : conn[fd].worker;
	return n;
}

/* the worker takes, at tick 'now', a connection handed to it 'waited' ticks before and
 * waits for its next bytes: returns the ticks it waited, *got tells the outcome */
static int header_wait(int waited, int started, int *got)
{
	cyg_tick_count_t begin = now;
	int fd = next_fd++;

	conn[fd].open = 1;
	*got = httpd_header_wait(fd, (unsigned long)(now - started),
				 (unsigned long)(now - waited));
	/* given up for the queued ones: reset; otherwise left to the caller to close */
	assert(conn[fd].linger0 == (!*got && now >= queued_at));
	return (int)(now - begin);
}

static void test_header_wait(void)
{
	int got;

	/* no queue: 5 s of silence, or 10 s in all, as before */
	reset();
	assert(header_wait(0, 0, &got) == HTTPD_HEADER_SILENT_TICKS && !got);
	reset();
	assert(header_wait(900, 900, &got) == HTTPD_HEADER_TICKS - 900 && !got);
	reset();
	data_at = now + 450;
	assert(header_wait(0, 0, &got) == 450 && got);

	/* queue: given up 2 s after the hand-off, also if it appears during the wait */
	reset();
	queued_at = now;
	assert(header_wait(0, 0, &got) == HTTPD_HEADER_BUSY_TICKS && !got);
	reset();
	queued_at = now + 300;
	assert(header_wait(0, 0, &got) == 300 && !got);

	/* slow link: the rest of the headers within 2 s is accepted */
	reset();
	queued_at = now;
	data_at = now + 150;
	assert(header_wait(0, 0, &got) == 150 && got);

	/* already waited in the queue: only the grace; data already there is read */
	reset();
	queued_at = now;
	assert(header_wait(600, 0, &got) == HTTPD_HEADER_GRACE_TICKS && !got);
	reset();
	queued_at = now;
	data_at = now + 10;
	assert(header_wait(600, 0, &got) == 10 && got);

	/* tick counter wrap */
	reset();
	now = (cyg_tick_count_t)(unsigned long)-50;
	queued_at = 0;		/* queued before and after the wrap */
	assert(header_wait(0, 0, &got) == HTTPD_HEADER_BUSY_TICKS && !got);
}

int main(void)
{
	int a, b, c, i, fd[HTTPD_PEND_MAX];

	/* 20 silent connections of one client, then a request of another one behind them */
	reset();
	a = arrive(0x0a000001, 0);
	for (i = 1; i < 20; i++)
		arrive(0x0a000001, 0);
	b = arrive(0x0a000002, 1);
	daemon_round();
	assert(taken == HTTPD_ACCEPT_MAX);	/* bounded work in one round */
	rounds();
	assert(conn[b].worker == 1);
	assert(pending() == HTTPD_PEND_MAX - 1 || pending() == HTTPD_PEND_MAX);
	/* no silent connection reaches the worker; the oldest ones are reset */
	assert(count(a, a + 19, 2) == 0);
	assert(count(a, a + 19, 0) == pending() && count(a, a + 19, 1) == 20 - pending());
	assert(conn[a].reset && !conn[a + 19].reset);

	/* the request comes after the connection: a flood of another client does not push it out */
	reset();
	b = arrive(0x0a000002, 0);
	for (i = 0; i < 100; i++)
		arrive(0x0a000001, 0);
	rounds();
	assert(conn[b].open && !conn[b].worker && pending() == HTTPD_PEND_MAX);
	conn[b].readable = 1;
	daemon_round();
	assert(conn[b].worker == 1 && pending() == HTTPD_PEND_MAX - 1);

	/* full table of different clients: the oldest one is reset */
	reset();
	for (i = 0; i < HTTPD_PEND_MAX; i++) {
		fd[i] = arrive(0x0a000010 + i, 0);
		daemon_round();
	}
	c = arrive(0x0a000100, 0);
	daemon_round();
	assert(conn[fd[0]].reset && !conn[fd[0]].worker && conn[c].open && pending() == HTTPD_PEND_MAX);
	assert(count(fd[1], fd[HTTPD_PEND_MAX - 1], 0) == HTTPD_PEND_MAX - 1);

	/* the oldest entry of the client with the most ones, not the oldest of all */
	reset();
	for (i = 0; i < HTTPD_PEND_MAX; i++) {
		fd[i] = arrive(i < 6 ? 0x0a000010 + i : 0x0a000001, 0);
		daemon_round();
	}
	arrive(0x0a000100, 0);
	daemon_round();
	assert(conn[fd[6]].reset && conn[fd[0]].open && conn[fd[7]].open && pending() == HTTPD_PEND_MAX);

	/* the one to give up became readable after the last select: to the worker, not reset */
	reset();
	for (i = 0; i < HTTPD_PEND_MAX; i++) {
		fd[i] = arrive(0x0a000001, 0);
		daemon_round();
	}
	conn[fd[0]].readable = 1;
	c = next_fd++;
	conn[c].ip = 0x0a000002;
	conn[c].open = 1;
	httpd_pend_add(c, conn[c].ip, 0);
	assert(conn[fd[0]].worker == 1 && conn[fd[0]].open && pending() == HTTPD_PEND_MAX);
	assert(count(fd[0], c, 1) == 0);

	/* silent connections are reset after HTTPD_PEND_TICKS and free their slots */
	reset();
	a = arrive(0x0a000001, 0);
	daemon_round();
	for (i = 1; i < HTTPD_PEND_MAX; i++)
		arrive(0x0a000001, 0);
	rounds();
	now = httpd_pend[0].since + HTTPD_PEND_TICKS - 2;
	daemon_round();
	assert(pending() == HTTPD_PEND_MAX);
	daemon_round();
	assert(conn[a].reset && pending() == HTTPD_PEND_MAX - 1);
	now += HTTPD_PEND_TICKS;
	daemon_round();
	assert(pending() == 0 && count(a, a + HTTPD_PEND_MAX - 1, 1) == HTTPD_PEND_MAX && logs == 0);

	/* worker queue full: the connections are reset, one line in 10 s with their number */
	reset();
	mbox_room = 0;
	a = arrive(0x0a000001, 1);
	daemon_round();
	daemon_round();
	daemon_round();
	assert(conn[a].reset && logs == 1 && last_logged == 1);
	for (i = 0; i < 5; i++)
		arrive(0x0a000001, 1);
	rounds();
	assert(count(a + 1, a + 5, 1) == 5 && logs == 1);
	now = httpd_drop_logged + HTTPD_DROP_LOG_TICKS - 1;
	daemon_round();
	assert(logs == 2 && last_logged == 5);
	now += 2 * HTTPD_DROP_LOG_TICKS;
	daemon_round();
	assert(logs == 2);

	/* a client refused by the listener address is reset and takes no slot */
	reset();
	listener[0].access = htonl(0x0a000001);
	a = arrive(0x0a000002, 0);
	b = arrive(0x0a000001, 0);
	rounds();
	assert(conn[a].reset && conn[b].open && pending() == 1);

	test_header_wait();

	puts("PASS: web server pending connections: silent ones never reach the worker and do not block other clients");
	return 0;
}
