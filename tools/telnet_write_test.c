/* Host test for the output path of the telnet console (cli/cmd_proc.c): telnet_write,
 * telnet_printf and telnet_close_client. tools/test_wifi_ui.py pastes the real code at
 * IMPLEMENTATION and CLOSE_CLIENT. The socket and the eCos calls are stubbed; other
 * threads are pthreads, or a hook that runs at a chosen point of the sender. */
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdio.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#include "telnet_auth.h"

#ifndef TELNET_SEND_CMD_WAITS
#define TELNET_SEND_CMD_WAITS	600
#endif

typedef unsigned long cyg_handle_t, cyg_addrword_t;
#define TELNET_WITHOUT_AUTH	0
#define TELNET_PASS_AUTH	2
#define DEFAULT_TIMEOUT_VALUE	3600
#define CLIENT_FD		5

static int fd_telnet = 4, fd_client = -1;
static int haveAuth, tn_cr, telnet_login_len, telnet_conn_fails;
static struct telnet_iac telnet_iac;
static struct timeval select_timeout;
static fd_set fd_rd;

static pthread_mutex_t sched = PTHREAD_MUTEX_INITIALIZER;
static __thread cyg_handle_t self = 1;	/* 1 = console */
static void (*on_self)(void), (*on_send)(void), (*on_delay)(void), (*on_unlock)(void);
static int sent_fd;
static int delays, sends, closes, in_send, closed_in_send;
static int accept_every = 1;	/* the client takes data once every N calls */
static char sent[256];

static void cyg_scheduler_lock(void) { pthread_mutex_lock(&sched); }
static void run_once(void (**hook)(void));
static void cyg_scheduler_unlock(void) { pthread_mutex_unlock(&sched); run_once(&on_unlock); }
static int sched_depth;		/* locks held by the caller */
static int on_int_stack;	/* the caller is a DSR: it runs over the thread named by self */
static int cyg_scheduler_read_lock(void) { return sched_depth; }
static cyg_addrword_t cyg_thread_get_stack_base(cyg_handle_t t)
{
	return on_int_stack ? 4096 : (cyg_addrword_t)__builtin_frame_address(0) - 65536;
}
static unsigned cyg_thread_get_stack_size(cyg_handle_t t) { return on_int_stack ? 8192 : 131072; }
static void run_once(void (**hook)(void))
{
	void (*h)(void) = *hook;

	*hook = NULL;
	if (h)
		h();
}
static cyg_handle_t cyg_thread_self(void) { run_once(&on_self); return self; }
static void cyg_thread_delay(int ticks) { (void)ticks; delays++; if (on_delay) on_delay(); }
static int stub_send(int fd, const void *msg, int len, int flags)
{
	(void)flags;
	sent_fd = fd;
	__sync_add_and_fetch(&in_send, 1);
	run_once(&on_send);
	__sync_sub_and_fetch(&in_send, 1);
	if (++sends % accept_every) {
		errno = EWOULDBLOCK;
		return -1;
	}
	snprintf(sent, sizeof(sent), "%.*s", len, (const char *)msg);
	return len;
}
static int stub_close(int fd)
{
	assert(fd == CLIENT_FD);
	closes++;
	closed_in_send += in_send;
	return 0;
}
#define send stub_send
#define close stub_close

/* IMPLEMENTATION */

/* CLOSE_CLIENT */

static int fails;
#define CHECK(cond, msg) do { if (!(cond)) { printf("FAIL: %s\n", msg); fails++; } } while (0)

static void open_client(int auth)
{
	fd_client = CLIENT_FD;
	haveAuth = auth;
	FD_CLR(fd_telnet, &fd_rd);	/* as after accept() */
	telnet_conn++;
	telnet_lost = 0;
	delays = sends = closes = closed_in_send = 0;
	accept_every = 1;
	sent[0] = 0;
}

/* the console runs: the session ends and the next client takes the same descriptor */
static void next_client(void)
{
	cyg_handle_t was = self;

	self = 1;
	telnet_close_client();
	open_client(TELNET_WITHOUT_AUTH);
	self = was;
}

static sem_t entered, leave;
static void block_in_send(void) { sem_post(&entered); sem_wait(&leave); }
static void release_sender(void)
{
	on_delay = NULL;
	sem_post(&leave);
	while (__sync_add_and_fetch(&in_send, 0))
		usleep(1000);
	usleep(20000);
}
static void *log_thread(void *arg)
{
	self = 2;
	telnet_printf((char *)arg, strlen(arg));
	return NULL;
}
static void close_under_sender(void) { self = 1; telnet_close_client(); self = 2; }

/* the close gives up on this sender and, were one accepted, the next client
 * would be on another descriptor */
static void close_and_replace(void)
{
	self = 1;
	telnet_close_client();
	CHECK(!FD_ISSET(fd_telnet, &fd_rd), "no new client while a sender holds the old descriptor");
	telnet_close_held();
	CHECK(!closes, "held descriptor not closed with the sender inside");
	fd_client = CLIENT_FD + 1;
	self = 2;
}

int main(void)
{
	pthread_t t;
	char line[] = "log line", chunk[128];
	int i;

	telnet_console = 1;
	memset(chunk, 'x', sizeof(chunk));
	sem_init(&entered, 0, 0);
	sem_init(&leave, 0, 0);

	open_client(TELNET_PASS_AUTH);
	self = 2;
	telnet_printf(line, strlen(line));
	CHECK(!strcmp(sent, line), "a log line of another thread reaches the logged in client");

	/* DSR over another thread, over the console, and a thread that locked the scheduler: send()
	 * would take the network mutex */
	sends = 0;
	sched_depth = on_int_stack = 1;
	telnet_printf(line, strlen(line));
	self = 1;
	telnet_printf(line, strlen(line));
	CHECK(sends == 0, "nothing sent from a DSR");
	on_int_stack = 0;
	self = 2;
	telnet_printf(line, strlen(line));
	CHECK(sends == 0, "nothing sent by a thread with the scheduler locked");
	/* the console commands that lock it still reach the client */
	self = 1;
	telnet_printf(line, strlen(line));
	CHECK(sends == 1 && !telnet_lost, "console output with the scheduler locked");
	sched_depth = 0;
	self = 2;
	telnet_printf(line, strlen(line));
	CHECK(sends == 2, "the next line of a thread is sent");

	/* preempted after the login check, before the write */
	sent[0] = 0;
	on_self = next_client;
	telnet_printf(line, strlen(line));
	CHECK(fd_client == CLIENT_FD && haveAuth == TELNET_WITHOUT_AUTH && !sent[0],
	      "a log line does not reach the next client, not logged in");
	CHECK(!telnet_lost, "the next client is not marked lost");
	self = 1;
	telnet_write("Login as:", 9);
	CHECK(!strcmp(sent, "Login as:"), "the console still writes the prompt before the login");

	/* the session ends while another thread is inside send() */
	open_client(TELNET_PASS_AUTH);
	on_send = block_in_send;
	on_delay = release_sender;
	pthread_create(&t, NULL, log_thread, line);
	sem_wait(&entered);
	telnet_close_client();
	if (on_delay)	/* the close did not wait */
		release_sender();
	pthread_join(t, NULL);
	CHECK(closes == 1 && !closed_in_send, "the socket is closed after the sender left send()");
	CHECK(fd_client == -1 && !telnet_lost, "client closed");

	/* a sender that never comes back does not stop the console */
	open_client(TELNET_PASS_AUTH);
	self = 2;
	on_send = close_under_sender;
	telnet_printf(line, strlen(line));
	CHECK(!closes && fd_client == -1 && delays > 0, "stuck sender: bounded wait, descriptor not reused");

	/* the late sender comes back: its own descriptor, closed once by the console */
	self = 1;
	telnet_close_held();
	open_client(TELNET_PASS_AUTH);
	self = 2;
	sent_fd = 0;
	on_unlock = close_and_replace;
	telnet_printf(line, strlen(line));
	CHECK(sent_fd == CLIENT_FD, "a late sender never writes to another descriptor");
	self = 1;
	fd_client = -1;
	telnet_close_held();
	telnet_close_held();
	CHECK(closes == 1, "held descriptor closed exactly once");
	CHECK(FD_ISSET(fd_telnet, &fd_rd), "new clients accepted again");

	/* a slow client that keeps reading gets a long output */
	self = 1;
	open_client(TELNET_PASS_AUTH);
	accept_every = 20;
	for (i = 0; i < 25; i++)
		telnet_write(chunk, sizeof(chunk));
	CHECK(!telnet_lost && sends == 25 * 20, "slow client: nothing cut");

	/* but all the writes of one command share one limit */
	for (i = 0; i < 500 && !telnet_lost; i++)
		telnet_write(chunk, sizeof(chunk));
	CHECK(telnet_lost && delays <= TELNET_SEND_CMD_WAITS, "very slow client dropped within the command limit");

	if (fails)
		return 1;
	puts("PASS: telnet output, connection change, slow client");
	return 0;
}
