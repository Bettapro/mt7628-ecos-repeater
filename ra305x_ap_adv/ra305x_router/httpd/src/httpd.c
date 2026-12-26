/****************************************************************************
 * Ralink Tech Inc.
 * Taiwan, R.O.C.
 *
 * (c) Copyright 2002, Ralink Technology, Inc.
 *
 * All rights reserved. Ralink's source code is an unpublished work and the
 * use of a copyright notice does not imply otherwise. This source code
 * contains confidential trade secret material of Ralink Tech. Any attemp
 * or participation in deciphering, decoding, reverse engineering or in any
 * way altering the source code is stricitly prohibited, unless the prior
 * written consent of Ralink Technology, Inc. is obtained.
 ***************************************************************************

    Module Name:
    httpd.c

    Abstract:

    Revision History:
    Who         When            What
    --------    ----------      ------------------------------------------
*/

//==============================================================================
//                                INCLUDE FILES
//==============================================================================
#include <unistd.h>
#include <stdlib.h>
#include <fcntl.h>
#include <ctype.h>
#include <network.h>
#include <http_proc.h>
#include <http_conf.h>
#include <string.h>
#include <errno.h>
#include <sys/ioctl.h>
#include <stdio.h>
#include <http_mime.h>
#include <http_date.h>
#include <auth_check.h>
#include <cfg_def.h>
#include <eventlog.h>
#include <health.h>
extern void group_cfg_lock(void);
extern void group_cfg_unlock(void);
int ioctl(int, unsigned long, ...);

#if 0
#define LEA_DBG(_fmt, _args...) \
	diag_printf("[ %s:%u ] " _fmt, __func__, __LINE__, ##_args)
#else 
#define LEA_DBG(_fmt, _args...)
#endif
//==============================================================================
//                                    MACROS
//==============================================================================
#ifndef MIN
#define MIN(a,b) ((a) < (b) ? (a) : (b))
#endif

//==============================================================================
//                               TYPE DEFINITIONS
//==============================================================================

//==============================================================================
//                               LOCAL VARIABLES
//==============================================================================
int	(*http_access_check)(struct sockaddr *client_address);

int HTTPD_running = 0;
int HTTPD_reconf = 0;
struct listen_sock listener[LISTEN_SOCK_MAX];

static cyg_mbox httpd_conn_mbox;
static cyg_handle_t httpd_conn_mbox_hdl;

static cyg_handle_t httpd_daemon_hdl, httpd_proc_hdl;
static char http_daemon_stack[HTTPD_DAEMON_STACKSIZE];
static char http_proc_stack[HTTPD_PROCESS_STACKSIZE];
static cyg_thread thread_obj[2];


//==============================================================================
//                          LOCAL FUNCTION PROTOTYPES
//==============================================================================
void HTTPD_daemon(cyg_addrword_t data);
void HTTPD_process(cyg_addrword_t data);
static volatile unsigned long httpd_daemon_beat;	/* last round of the accept loop */
static void handle_request(struct httpmsg *msg);
static void de_dotdot( char *file );
static void do_file( http_req *req );
//void send_error( http_req *req, int s, char* title, char* extra_header, char* text );
static void send_error_body( http_req *req, int s, char *title,
			     char *text );
static int send_error_file( http_req *req, int err_code );
//void add_headers( http_req *req, int s, char* title, char* extra_header, char* mime_type, long b, time_t mod , int nocache);
static char *get_request_line( http_req *req );
static void start_response( http_req *req);
static void add_to_response( http_req *req, char *str, int len );
//void send_response( http_req *req);
static void request_init(http_req *req );
extern void free_request(http_req *req);
int get_file_handle(char *filename);
int read_file(webpage_entry *entry);
int close_file(void *file);
static char *get_method_str( int m );
static void strdecode( char *to, char *from );
static int hexit( char c );
static int match( const char *pattern, const char *string );
static int match_one( const char *pattern, int patternlen,
		      const char *string );
static int add_to_buf( char **bufP, int *bufsizeP, int *buflenP,
			char *str, int len );
static webpage_entry *file_lookup( char *filename, int quiet );
static webpage_entry *file_gzip_twin( webpage_entry *entry );
static void send_err_code( http_req *req, int err_code );
//void process_multipart(http_req *req);


//==============================================================================
//                              EXTERNAL FUNCTIONS
//==============================================================================
extern time_t tdate_parse( char *str );
extern webpage_entry webpage_table[];
extern time_t time_pages_created;
extern unsigned long wg_ecos_unix_time(int sync);	/* UNIX time, unsigned (until 2106); 0 while unknown */
extern int zweb_location;

extern int add_to_content( http_upload_content **content, char *str,
			   int len );
extern int content_alloc( http_upload_content **content, int len );
extern int uncompress(char *dst, unsigned int *dlen, char *src, int size);
extern void process_multipart(http_req *req);


//------------------------------------------------------------------------------
// FUNCTION
//
//
// DESCRIPTION
//
//
// PARAMETERS
//
//
// RETURN
//
//
//------------------------------------------------------------------------------
int HTTPD_init( void )
{
	int i;

	if (HTTPD_running != 0)
		return -1;

	cyg_mbox_create(&httpd_conn_mbox_hdl, &httpd_conn_mbox );

	bzero(listener, sizeof(struct listen_sock)*LISTEN_SOCK_MAX);

	for (i = 0; i < LISTEN_SOCK_MAX; i++)
		listener[i].s = -1;

	cyg_thread_create(HTTPD_DAEMON_PRIORITY,
			  HTTPD_daemon ,
			  (cyg_addrword_t)0,
			  "HTTPD_daemon",
			  (void *)http_daemon_stack,
			  HTTPD_DAEMON_STACKSIZE,
			  &httpd_daemon_hdl,
			  &thread_obj[0]);
	cyg_thread_resume(httpd_daemon_hdl);

	cyg_thread_create(HTTPD_PROCESS_PRIORITY,
			  HTTPD_process ,
			  (cyg_addrword_t)0,
			  "HTTPD_proc",
			  (void *)http_proc_stack,
			  HTTPD_PROCESS_STACKSIZE,
			  &httpd_proc_hdl,
			  &thread_obj[1]);
	cyg_thread_resume(httpd_proc_hdl);

	HTTPD_running++;
	HTTPD_reconf++;
	return 0;
}

//------------------------------------------------------------------------------
// FUNCTION
//
//
// DESCRIPTION
//
//
// PARAMETERS
//
//
// RETURN
//
//
//------------------------------------------------------------------------------
int get_sock(char *ifname, unsigned short port)
{
	int s, n;
	struct sockaddr_in server_address;
	unsigned int addr;

	if (ifname == NULL)
		addr = INADDR_ANY;
	else if(read_interface(ifname, &addr, NULL, NULL) < 0)
		return -1;

	memset( &server_address, 0, sizeof(server_address) );
	server_address.sin_family = AF_INET;
	server_address.sin_len = sizeof(server_address);
	server_address.sin_addr.s_addr = addr;
	server_address.sin_port = htons(port);

	n = 1;
	s = socket( AF_INET, SOCK_STREAM, IPPROTO_TCP );

	if (s < 0)
		return -1;

	if (setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (char *) &n,
		       sizeof(n)) == -1) {
		close(s);
		return -1;
	}

	if ((bind(s, (struct sockaddr *)&server_address,
		  sizeof(server_address)) < 0) ||
	    (listen(s, SOMAXCONN ) < 0)) {
		close(s);
		return -1;
	}

	return s;
}

//------------------------------------------------------------------------------
// FUNCTION
//
//
// DESCRIPTION
//
//
// PARAMETERS
//
//
// RETURN
//
//
//------------------------------------------------------------------------------
void http_config(void)
{
	int val, rm_ip = 0;
	int lan_updated = 0, wan_updated = 0;
	int ssl_enabled;
	int i;

	ssl_enabled = 0;

	{
		/* printed only when the server first starts, not on every network restart */
		static int zweb_logged = 0;
		if (!zweb_logged) {
			diag_printf("zweb_location:%x\n", zweb_location);
			zweb_logged = 1;
		}
	}

	/* LAN: always rebind; a network restart leaves the old socket on a deleted netif */
	{
		if (listener[0].s >= 0) {
			close(listener[0].s);
			listener[0].s = -1;
		}

		listener[0].is_ssl = ssl_enabled;

		if (ssl_enabled)
			listener[0].port = DEFAULT_HTTPS_PORT;
		else
			listener[0].port = DEFAULT_HTTP_PORT;

		/* Any address: DHCP lease, rescue alias, and before the lease arrives */
		if ((listener[0].s = get_sock(NULL, listener[0].port)) < 0) {
			/* repeats until the LAN has an address: print only 1 time in 30 */
			static int lan_sock_fail_count = 0;
			if ((lan_sock_fail_count++ % 30) == 0)
				diag_printf("[HTTPD]: create LAN socket error (tentativo %d)\n", lan_sock_fail_count);
		}

		listener[0].ip = SYS_lan_ip;
		listener[0].access = 0;
		lan_updated = 1;
	}

	/* WAN*/
	if (CFG_get(CFG_SYS_RM_EN, &val) != -1 && val == 1) {
		CFG_get(CFG_SYS_RM_IP, &rm_ip);

		if (CFG_get(CFG_SYS_RM_PORT, &val) != -1) {
			for (i = 1; i <= PRIMARY_WANIP_NUM; i++) {
				if (listener[i].s >= 0) {
					close(listener[i].s);
					listener[i].s = -1;
				}

				if (primary_wan_ip_set[i - 1].up != CONNECTED)
					continue;

				listener[i].is_ssl = ssl_enabled;

				if ((listener[i].s = get_sock(primary_wan_ip_set[i - 1].ifname, val)) < 0)
					diag_printf("[HTTPD]: create WAN socket error\n");

				listener[i].ip = primary_wan_ip_set[i - 1].ip;
				listener[i].port = val;
				listener[i].access = rm_ip;
			}

			wan_updated = 1;
		}

	} else {
		for (i = 1; i <= PRIMARY_WANIP_NUM; i++)
			if (listener[i].s >= 0) {
				close(listener[i].s);
				listener[i].s = -1;
			}
	}

	user_config(lan_updated, wan_updated);
}


//------------------------------------------------------------------------------
// FUNCTION
//		HTTPD_daemon
//
// DESCRIPTION
//		create daemon thread to listen connection
//
// PARAMETERS
//
//
// RETURN
//
//
//------------------------------------------------------------------------------
/* Connections accepted but not readable yet. HTTPD_process (the only worker) gets a
 * connection only when there is something to read (the request, or the client closing),
 * not at accept: a browser opens spare connections in advance at every refresh, and each
 * would hold the worker until the read timeout, longer than the 4 s the page gives a
 * refresh. A connection silent for HTTPD_PEND_TICKS is dropped. With the table full one
 * silent connection is dropped to make room: the oldest one of the client with the most
 * entries, so a client opening many does not push out the one another client just opened. */
#define HTTPD_PEND_MAX		16
#define HTTPD_PEND_TICKS	1000	/* 10 s */
#define HTTPD_ACCEPT_MAX	8	/* accepts per listener in one round of the daemon */
#define HTTPD_DROP_LOG_TICKS	1000	/* at most one "queue full" line in 10 s */
#define HTTPD_RETRY_TICKS	500	/* 5 s between attempts to open the missing LAN listener */

static struct httpd_pend {
	int fd;			/* -1: free slot */
	unsigned int ip;	/* client address, host order (httpmsg.ip) */
	int lif;		/* listener index */
	cyg_tick_count_t since;	/* accept time */
} httpd_pend[HTTPD_PEND_MAX];

static unsigned int httpd_drops;		/* refused by the worker queue, not logged yet */
static cyg_tick_count_t httpd_drop_logged;	/* time of the last "queue full" line, 0: none */

/* closes with a reset: the client of a connection given up here may never close its side,
 * and the socket would stay in FIN_WAIT_2 for 5 minutes (256 sockets in all) */
static void httpd_drop(int fd)
{
	struct linger lg;

	lg.l_onoff = 1;
	lg.l_linger = 0;
	setsockopt(fd, SOL_SOCKET, SO_LINGER, &lg, sizeof(lg));
	close(fd);
}

/* 1 if a read (on a listener: an accept) would not block now */
static int httpd_fd_ready(int fd)
{
	fd_set fds;
	struct timeval tv;

	FD_ZERO(&fds);
	FD_SET(fd, &fds);
	tv.tv_sec = 0;
	tv.tv_usec = 0;

	return select(fd + 1, &fds, (fd_set *)NULL, (fd_set *)NULL, &tv) > 0;
}

/* slot for a new connection: a free one, otherwise the one to give up: the oldest entry
 * among the clients with the most entries */
static int httpd_pend_slot(const struct httpd_pend *tab, int size)
{
	int i, k, count, most = 0, slot = 0;

	for (k = 0; k < size; k++) {
		if (tab[k].fd < 0)
			return k;

		count = 0;

		for (i = 0; i < size; i++)
			if (tab[i].fd >= 0 && tab[i].ip == tab[k].ip)
				count++;

		if (count > most || (count == most && tab[k].since < tab[slot].since)) {
			slot = k;
			most = count;
		}
	}

	return slot;
}

/* hands a pending connection to HTTPD_process (or drops it) and frees the slot */
static void httpd_pend_hand(struct httpd_pend *p)
{
	struct httpmsg *msg;

	msg = (struct httpmsg *)malloc(sizeof(struct httpmsg));

	if (msg == 0) {
		diag_printf("No memory of httpmsg\n");
		httpd_drop(p->fd);
		p->fd = -1;
		return;
	}

	/* Send message to listen socket */
	msg->ip = p->ip;
	msg->fd = p->fd;
	msg->ls = &listener[p->lif];
	msg->lif = p->lif;
	msg->ready = (unsigned long)cyg_current_time();

	if (!cyg_mbox_tryput(httpd_conn_mbox_hdl, (void *)msg)) {
		/* fail to put message */
		httpd_drops++;
		httpd_drop(p->fd);
		free(msg);
	}

	p->fd = -1;
}

/* puts an accepted connection in the table */
static void httpd_pend_add(int fd, unsigned int ip, int lif)
{
	struct httpd_pend *p = &httpd_pend[httpd_pend_slot(httpd_pend, HTTPD_PEND_MAX)];

	if (p->fd >= 0) {
		/* its request may have arrived since the last select: to the worker then */
		if (httpd_fd_ready(p->fd)) {
			httpd_pend_hand(p);
		}
		else {
			httpd_drop(p->fd);
			p->fd = -1;
		}
	}

	p->fd = fd;
	p->ip = ip;
	p->lif = lif;
	p->since = cyg_current_time();
}

/* drops the connections silent for too long (an unused spare connection, or a client that
 * never sends) and adds the others to the set of select */
static void httpd_pend_watch(cyg_tick_count_t now, fd_set *fds, int *maxfd)
{
	int k;

	for (k = 0; k < HTTPD_PEND_MAX; k++) {
		if (httpd_pend[k].fd < 0)
			continue;

		if (now - httpd_pend[k].since >= HTTPD_PEND_TICKS) {
			httpd_drop(httpd_pend[k].fd);
			httpd_pend[k].fd = -1;
			continue;
		}

		FD_SET(httpd_pend[k].fd, fds);

		if (httpd_pend[k].fd > *maxfd)
			*maxfd = httpd_pend[k].fd;
	}
}

/* readable connections (request data, or EOF/error: the worker closes it) to the worker,
 * in accept order */
static void httpd_pend_dispatch(fd_set *fds)
{
	int k, slot;

	for (;;) {
		slot = -1;

		for (k = 0; k < HTTPD_PEND_MAX; k++)
			if (httpd_pend[k].fd >= 0 && FD_ISSET(httpd_pend[k].fd, fds)
			    && (slot < 0 || httpd_pend[k].since < httpd_pend[slot].since))
				slot = k;

		if (slot < 0)
			break;

		httpd_pend_hand(&httpd_pend[slot]);
	}
}

/* accepts the connections queued on a listener. The listener is a blocking socket: each
 * further accept waits for select to report another connection. */
static void httpd_accept(int i)
{
	struct sockaddr_in client_address;
	int conn_fd, sz, n;

	for (n = 0; n < HTTPD_ACCEPT_MAX; n++) {
		if (n > 0 && !httpd_fd_ready(listener[i].s))
			break;

		sz = sizeof(client_address);
		conn_fd = accept( listener[i].s, (struct sockaddr *)&client_address, &sz );

		if (conn_fd  == -1) {
			/* out of sockets or files the connection stays queued and select
			 * returns at once: wait a moment instead of spinning */
			cyg_thread_delay(5);
			break;
		}

		LEA_DBG("New connection from %s:%u\n",
			inet_ntoa(((struct sockaddr_in *)&client_address)->sin_addr),
			((struct sockaddr_in *)&client_address)->sin_port);

		if (listener[i].access
		    && (listener[i].access != ((struct sockaddr_in *)
					       &client_address)->sin_addr.s_addr)) {
			httpd_drop(conn_fd);
			continue;
		}

		if (http_access_check
		    && (*http_access_check)((struct sockaddr *)&client_address) != 0) {
			httpd_drop(conn_fd);
			continue;
		}

		httpd_pend_add(conn_fd,
			       ntohl(((struct sockaddr_in *)&client_address)->sin_addr.s_addr), i);
	}
}

/* one line for the connections the worker queue refused, at most every 10 s */
static void httpd_drop_report(cyg_tick_count_t now)
{
	if (httpd_drops == 0
	    || (httpd_drop_logged != 0 && now - httpd_drop_logged < HTTPD_DROP_LOG_TICKS))
		return;

	diag_printf("[HTTPD]: worker queue full, %u connections dropped\n", httpd_drops);
	httpd_drops = 0;
	httpd_drop_logged = now;
}

/* Request line and headers, read by the only worker. Alone, a client has
 * HTTPD_HEADER_TICKS and may be silent for HTTPD_HEADER_SILENT_TICKS. With other requests
 * queued it is given up HTTPD_HEADER_BUSY_TICKS after it became readable, so a queue of
 * unfinished requests expires together and not one after the other; the worker still spends
 * HTTPD_HEADER_GRACE_TICKS on it, enough to read what arrived while it was queued. */
#define HTTPD_HEADER_TICKS		1000	/* 10 s to receive them, whatever the pace */
#define HTTPD_HEADER_SILENT_TICKS	500	/* 5 s */
#define HTTPD_HEADER_BUSY_TICKS		200	/* 2 s */
#define HTTPD_HEADER_GRACE_TICKS	20	/* 0.2 s */
#define HTTPD_HEADER_POLL_TICKS		10	/* how soon a new queued request is noticed */

/* 1 when a request still incomplete must give way to the queued ones; start: the worker
 * took it, ready: it was handed to the worker (low bits of the tick count) */
static int httpd_header_give_way(unsigned long now, unsigned long start, unsigned long ready)
{
	return now - ready >= HTTPD_HEADER_BUSY_TICKS && now - start >= HTTPD_HEADER_GRACE_TICKS
	       && cyg_mbox_peek(httpd_conn_mbox_hdl) > 0;
}

/* waits for more header bytes (or EOF, or an error: the read tells). 0: give up */
static int httpd_header_wait(int fd, unsigned long start, unsigned long ready)
{
	unsigned long now, since = (unsigned long)cyg_current_time();
	fd_set fds;
	struct timeval tv;

	for (;;) {
		now = (unsigned long)cyg_current_time();

		if (now - start >= HTTPD_HEADER_TICKS || now - since >= HTTPD_HEADER_SILENT_TICKS)
			return 0;

		if (httpd_header_give_way(now, start, ready)) {
			/* a reset, as in httpd_drop(): the client may never close its side */
			struct linger lg;

			lg.l_onoff = 1;
			lg.l_linger = 0;
			setsockopt(fd, SOL_SOCKET, SO_LINGER, &lg, sizeof(lg));
			return 0;
		}

		FD_ZERO(&fds);
		FD_SET(fd, &fds);
		tv.tv_sec = 0;
		tv.tv_usec = HTTPD_HEADER_POLL_TICKS * 10000;

		if (select(fd + 1, &fds, (fd_set *)NULL, (fd_set *)NULL, &tv) != 0)
			return 1;
	}
}

void HTTPD_daemon(cyg_addrword_t data)
{
	int maxfd;
	int i, n, k;
	fd_set  fds;
	struct  timeval tv;
	cyg_tick_count_t now, last_retry = 0;

	for (k = 0; k < HTTPD_PEND_MAX; k++)
		httpd_pend[k].fd = -1;

	while(1) {
		now = cyg_current_time();
		httpd_daemon_beat = (unsigned long)now;	/* HTTPD_process feeds the watchdog */
		httpd_drop_report(now);
		/* Retry every ~5 s while the LAN listener is missing (by time: the loop
		 * now also wakes up for the pending connections) */
		if (listener[0].s < 0 && now - last_retry >= HTTPD_RETRY_TICKS) {
			last_retry = now;
			HTTPD_reconf = 1;
		}

		if(HTTPD_reconf) {
			HTTPD_reconf = 0;	/* first: a request made while http_config runs stays for the next round */
			http_config();
		}

		maxfd = 0;
		FD_ZERO(&fds);

		for(i = 0; i < LISTEN_SOCK_MAX; i++) {
			if (listener[i].s >= 0)
				FD_SET(listener[i].s, &fds);

			if(listener[i].s >= maxfd)
				maxfd = listener[i].s;
		}

		httpd_pend_watch(now, &fds, &maxfd);

		/* set every round: select may leave the remaining time in it */
		tv.tv_sec = 1;
		tv.tv_usec = 0;

		n = select(maxfd + 1, &fds, (fd_set *)NULL, (fd_set *)NULL, &tv);

		if( n > 0 ) {
			/* first the readable ones: they free their slots for the new ones */
			httpd_pend_dispatch(&fds);

			for(i = 0; i < LISTEN_SOCK_MAX; i++) {
				if (listener[i].s == -1 || !FD_ISSET(listener[i].s, &fds))
					continue;

				httpd_accept(i);
			}
		}
	}
}

//------------------------------------------------------------------------------
// FUNCTION
//		HTTPD_process
//
// DESCRIPTION
//		create process thread to process request
//
// PARAMETERS
//
//
// RETURN
//
//
//------------------------------------------------------------------------------
void HTTPD_process(cyg_addrword_t data)
{
	struct httpmsg *msg;

	while(1) {
		/* watchdog: fed here, where the requests run (a request stuck in DNS, a
		 * driver call or a lock leaves the web page dead while the accept loop goes
		 * on), and only while the accept loop is alive too (beat within 60 s) */
		if ((long)((unsigned long)cyg_current_time() - httpd_daemon_beat) < 6000)
			wd_alive(WD_HTTPD);
		msg = (struct httpmsg *)cyg_mbox_timed_get(httpd_conn_mbox_hdl, cyg_current_time() + 100);
		if (msg == NULL)
			continue;
		handle_request(msg);

		free(msg);
	}

}

//------------------------------------------------------------------------------
// FUNCTION
//
//
// DESCRIPTION
//
//
// PARAMETERS
//
//
// RETURN
//
//
//------------------------------------------------------------------------------
/* as httpd_read, but never waiting past deadline (cyg_current_time ticks; 0: none) */
static int httpd_read_by(http_req *req, char *buf, int len, cyg_tick_count_t deadline)
{
	{
		int fd = req->conn_fd;
		fd_set rfd;
		struct timeval timeout;

		timeout.tv_sec = 5;     /*  no.  of seconds  */
		timeout.tv_usec = 0;    /*  no. of micro seconds  */

		if (deadline) {
			cyg_tick_count_t now = cyg_current_time();

			if (now >= deadline)
				return -1;

			if (deadline - now < 500) {
				timeout.tv_sec = (deadline - now) / 100;
				timeout.tv_usec = ((deadline - now) % 100) * 10000;
			}
		}

		FD_ZERO(&rfd);
		FD_SET(fd, &rfd);

		{
			int sr = select(fd + 1, &rfd, 0, 0, &timeout);
			if (sr <= 0) {
				/* 0: the client sent nothing for 5 s (or until the deadline):
				 * not an error, not logged */
				if (sr < 0)
					diag_printf("[HTTPD]: select error\n");
				return -1;
			}
		}

		if (FD_ISSET(fd, &rfd))
			return read( fd, buf, len);
		else
			return -1;
	}
}

int	httpd_read(http_req *req, char *buf, int len)
{
	return httpd_read_by(req, buf, len, 0);
}


//------------------------------------------------------------------------------
// FUNCTION
//
//
// DESCRIPTION
//
//
// PARAMETERS
//
//
// RETURN
//
//
//------------------------------------------------------------------------------
/* Output is collected in httpd_out.buf and sent when it is full and at the end of the
 * request: one send per 1460 bytes instead of one per WEB_printf (the Wi-Fi state alone
 * makes ~250 calls). The sends do not block, so that a client which reads very slowly
 * cannot hold the only worker: a blocking send restarts SO_SNDTIMEO at every ACK. */
#define HTTPD_OUT_BUF	1460	/* one Ethernet TCP segment */
#define HTTPD_SEND_TIMEOUT_S	10	/* no progress for this long: client out of range */
/* after this long blocked in send, a response slower than the minimum rate is dropped;
 * time the server takes to produce it does not count */
#define HTTPD_RATE_TICKS	3000	/* 30 s */
#define HTTPD_RATE_MIN		1024	/* bytes per second */
#define HTTPD_SNDLOWAT		256	/* room that lets a send go on: how fine progress is seen */

static struct {		/* one response at a time (HTTPD_process) */
	int len;		/* bytes waiting in buf */
	int dead;		/* the rest of the answer is dropped */
	unsigned long sent;	/* bytes taken by the socket */
	unsigned long blocked;	/* ticks spent waiting for it */
	char buf[HTTPD_OUT_BUF];
} httpd_out;

static void httpd_out_start(int fd)
{
	int lowat = HTTPD_SNDLOWAT;

	httpd_out.len = 0;
	httpd_out.dead = 0;
	httpd_out.sent = 0;
	httpd_out.blocked = 0;
	setsockopt(fd, SOL_SOCKET, SO_SNDLOWAT, (char *)&lowat, sizeof(lowat));
}

static void httpd_send(int fd, const char *p, int n)
{
	int on = 1, off = 0, k;
	unsigned long before, waited, stalled = 0;
	struct linger lg;
	struct timeval tv;
	fd_set fds;

	if (httpd_out.dead)
		return;

	ioctl(fd, FIONBIO, &on);
	while (n > 0) {
		k = send(fd, p, n, 0);
		if (k > 0) {
			p += k;
			n -= k;
			httpd_out.sent += k;
			stalled = 0;
		} else if (k == 0 || errno != EWOULDBLOCK) {
			httpd_out.dead = 1;
			break;
		}
		if (n <= 0)
			break;

		if (stalled >= HTTPD_SEND_TIMEOUT_S * 100 ||
		    (httpd_out.blocked >= HTTPD_RATE_TICKS &&
		     httpd_out.sent / HTTPD_RATE_MIN < httpd_out.blocked / 100)) {
			/* reset at close: what is still queued would keep the socket */
			lg.l_onoff = 1;
			lg.l_linger = 0;
			setsockopt(fd, SOL_SOCKET, SO_LINGER, &lg, sizeof(lg));
			httpd_out.dead = 1;
			break;
		}

		FD_ZERO(&fds);
		FD_SET(fd, &fds);
		tv.tv_sec = 1;
		tv.tv_usec = 0;
		before = (unsigned long)cyg_current_time();
		if (select(fd + 1, (fd_set *)NULL, &fds, (fd_set *)NULL, &tv) < 0) {
			httpd_out.dead = 1;
			break;
		}
		waited = (unsigned long)cyg_current_time() - before;
		httpd_out.blocked += waited;
		stalled += waited;
	}
	ioctl(fd, FIONBIO, &off);
}

int httpd_write(http_req *req, char *buf, int len)
{
	int n;

	if (len <= 0)
		return 0;

	if (httpd_out.dead)
		return len;

	n = HTTPD_OUT_BUF - httpd_out.len;
	if (len < n) {
		memcpy(httpd_out.buf + httpd_out.len, buf, len);
		httpd_out.len += len;
		return len;
	}
	memcpy(httpd_out.buf + httpd_out.len, buf, n);
	httpd_out.len = 0;
	httpd_send(req->conn_fd, httpd_out.buf, HTTPD_OUT_BUF);

	/* a large rest (gzip page) goes out from the caller's buffer, as the socket takes it */
	if (len - n >= HTTPD_OUT_BUF) {
		httpd_send(req->conn_fd, buf + n, len - n);
	} else {
		memcpy(httpd_out.buf, buf + n, len - n);
		httpd_out.len = len - n;
	}
	return len;
}

/* Sends what is buffered now: for a CGI that must let the answer out before slow work
 * in this thread (extern int httpd_flush(http_req *req);) */
int httpd_flush(http_req *req)
{
	int n = httpd_out.len;

	httpd_out.len = 0;
	if (n > 0)
		httpd_send(req->conn_fd, httpd_out.buf, n);
	return httpd_out.dead ? EOF : 0;
}

/* 1 if the form body names field=value exactly, as one of its fields */
static int http_form_has(const char *q, int len, const char *field)
{
	int n = strlen(field), i;

	for (i = 0; i + n <= len; i++)
		if ((i == 0 || q[i - 1] == '&') && !memcmp(q + i, field, n) && (i + n == len || q[i + n] == '&'))
			return 1;
	return 0;
}

/* POSTs that change no setting and can take seconds (Wi-Fi scan, ping and DNS, one
 * traceroute hop): run without the settings lock, so the group thread does not wait for
 * them. One ACTION only, so a second one cannot ride along without the lock. */
static int http_post_unlocked(http_req *req)
{
	const char *q = req->query;
	int len = req->query_len, i, actions = 0;

	if (!strcmp(req->file, "wifi_scan.html"))
		return 1;
	if (strcmp(req->file, "system_apply.html") || !q || len <= 0)
		return 0;
	/* a field name written with % or + escapes is decoded later (query_init): the raw
	 * scan below would not see it, so such a body keeps the lock */
	for (i = 0; i < len; i++) {
		if (i == 0 || q[i - 1] == '&') {
			int j = i;
			while (j < len && q[j] != '=' && q[j] != '&') {
				if (q[j] == '%' || q[j] == '+')
					return 0;
				j++;
			}
		}
	}
	for (i = 0; i + 7 <= len; i++)
		if ((i == 0 || q[i - 1] == '&') && !memcmp(q + i, "ACTION=", 7))
			actions++;
	return actions == 1 && (http_form_has(q, len, "ACTION=diag") || http_form_has(q, len, "ACTION=trace"));
}

/* host[:port] of a "scheme://host[:port]/..." URL compared with the Host header */
static int http_url_host_is(const char *url, const char *host)
{
	const char *p = strstr(url, "://");
	size_t n;

	if (!p)
		return 0;
	p += 3;
	n = strcspn(p, "/?#");
	return host && strlen(host) == n && !strncasecmp(p, host, n);
}

/* 1 if the request comes from a page of this device (or from a client without
 * Origin and Referer, for example curl); 0 if it comes from another site */
static int http_same_origin(http_req *req)
{
	if (req->origin && req->origin[0])
		return http_url_host_is(req->origin, req->host);
	if (req->referer && req->referer[0])
		return http_url_host_is(req->referer, req->host);
	return 1;
}


//------------------------------------------------------------------------------
// FUNCTION
//		handle_request
//
// DESCRIPTION
//		process request
//
// PARAMETERS
//
//
// RETURN
//
//
//------------------------------------------------------------------------------
//int IsUpgrade =0;

/* Used only by CFG_write_image (cfg/cfg_prof.c), the flash writer of the old streaming
 * upgrade (multipart CMD=SYS_UPG) that ran here before the authentication and before
 * do_file: removed, the UI uploads firmware to firmware_apply.html. Kept so it links. */
int FirstImageSegment = 0;
unsigned int write_flsh_cfg_fwm_off = 0;

#define HTTPD_HEADER_MAX	8192	/* request line and headers */
/* Body of a POST: 10 s plus 100 ticks per 16 KB, that is a client must keep up 16 KB/s. The
 * 1 MiB firmware image gets about 74 s on the LAN, a client sending a byte every few seconds
 * does not keep the only worker. */
#define HTTPD_BODY_TICKS_BASE	1000
#define HTTPD_BODY_BYTES_PER_TICK	160
#define HTTPD_DRAIN_TICKS	200	/* body dropped after an early error reply: at most 2 s */
/* Request body limits (Content-Length) by target, checked before reading the body */
#define HTTPD_BODY_MAX		(16*1024)
#define HTTPD_BODY_RULES_MAX	(32*1024)	/* fw_apply.html: up to 24 rules, URL-encoded */
#define HTTPD_BODY_SYSTEM_MAX	(32*1024)	/* system_apply.html: up to 96 devices, URL-encoded */
#define HTTPD_BODY_CONFIG_MAX	(40*1024)	/* config_restore.html: a file up to 32000 bytes, multipart */
/* firmware_apply.html: the largest image ramboot accepts (RB_MAX_PAYLOAD, 1 MiB, plus
 * the 64-byte uImage header: cli/ramboot.c), plus the multipart framing */
#define HTTPD_BODY_FW_MAX	(1024*1024 + 64 + 4096)

/* Authentication already passed for this request (checked before reading a POST body):
 * do_file does not repeat it. One request at a time (HTTPD_process). */
static int httpd_req_authed;

static int httpd_auth(http_req *req)
{
	if (httpd_req_authed)
		return 0;

	return auth_check(req);
}

/* The page a request names, as do_file looks it up ("" or ".../": default page) */
static char *httpd_target(http_req *req, char *idx, int size)
{
	extern char *config_default_page(void);
	int l = strlen(req->file);

	if (l == 0 || req->file[l - 1] == '/') {
		(void) snprintf(idx, size, "%s%s", req->file, config_default_page());
		return idx;
	}

	return req->file;
}

/* POST: what does not need the body is checked before reading it, so a client without
 * the password cannot make the device receive and hold a large body. The answers are
 * the ones do_file gives (400 for a NO_AUTH page, 401/403 from auth_check), then the
 * limit of the target (413). 0: the body can be read. */
static int httpd_post_check(http_req *req)
{
	char idx[255];
	char *file;
	webpage_entry *fileptr;
	int err_code, limit;

	file = httpd_target(req, idx, sizeof(idx));
	fileptr = file_lookup(file, 1);

	if (fileptr && (fileptr->flag & NO_AUTH))
		return HTTP_BAD_REQUEST;

	err_code = auth_check(req);

	if (err_code != 0)
		return err_code;

	httpd_req_authed = 1;

	if (!strcmp(file, "firmware_apply.html"))
		limit = HTTPD_BODY_FW_MAX;
	else if (!strcmp(file, "config_restore.html"))
		limit = HTTPD_BODY_CONFIG_MAX;
	else if (!strcmp(file, "fw_apply.html"))
		limit = HTTPD_BODY_RULES_MAX;
	else if (!strcmp(file, "system_apply.html"))
		limit = HTTPD_BODY_SYSTEM_MAX;
	else
		limit = HTTPD_BODY_MAX;

	if (req->content_length > limit) {
		diag_printf("[HTTPD]: %s: request body of %ld bytes refused (limit %d)\n",
			    file, req->content_length, limit);
		return HTTP_TOO_LARGE;
	}

	return 0;
}

/* 1 if an Accept-Encoding value allows gzip ("gzip" or "x-gzip", not with q=0) */
static int http_accepts_gzip(const char *v)
{
	const char *p = v, *e, *q;
	size_t n;

	while (*p) {
		p += strspn(p, " \t,");
		n = strcspn(p, " \t;,");
		e = p + strcspn(p, ",");

		if ((n == 4 && !strncasecmp(p, "gzip", 4)) ||
		    (n == 6 && !strncasecmp(p, "x-gzip", 6))) {
			for (q = p + n; q < e; q++) {
				if ((*q == 'q' || *q == 'Q') && q[1] == '=') {
					q += 2;

					if (*q == '0') {
						q += strspn(q, "0.");

						if (q >= e || *q == ' ' || *q == '\t' || *q == ';')
							return 0;	/* q=0: not acceptable */
					}

					break;
				}
			}

			return 1;
		}

		p = e;
	}

	return 0;
}

static void handle_request(struct httpmsg *msg)
{
	char *method_str;
	char *line;
	char *cp;
	http_req request, *req;

	char buf[2048];//old value[1024]
	int r;
	cyg_tick_count_t deadline, body_deadline;
	unsigned long header_start;

	LEA_DBG("New http request...\n");
	/* Initialize the request variables. */
	req = &request;

	request_init(req);

	req->ip = msg->ip;
	req->conn_fd = msg->fd;
	req->listenif = msg->lif;
	req->is_ssl = msg->ls->is_ssl;
	httpd_req_authed = 0;
	httpd_out_start(req->conn_fd);
	req->cp = NULL;

	/* request line and headers: read before any check, so bounded in size and in time
	 * (HTTPD_daemon hands the connection over only when data has arrived) */
	header_start = (unsigned long)cyg_current_time();
	deadline = cyg_current_time() + HTTPD_HEADER_TICKS;

	for (;;) {
		if (req->request_len >= HTTPD_HEADER_MAX) {
			send_error( req, HTTP_HDR_TOO_LARGE, "Request Header Fields Too Large", (char *) 0,
				    "Request headers too large." );
			goto err;
		}

		if (!httpd_header_wait(req->conn_fd, header_start, msg->ready))
			goto err;

		r = httpd_read_by(req, buf, sizeof(buf), deadline);

		if (r <= 0)
			goto err;

		if (add_to_buf( &(req->request), &(req->request_size), &(req->request_len),
				buf, r) < 0)
			goto err;

		if ( strstr( req->request, "\r\n\r\n" ) != (char *) 0 ||
		     strstr( req->request, "\n\n" ) != (char *) 0 )

			break;
	}

	/* Parse the first line of the request. */
	method_str = get_request_line(req);

	if ( method_str == NULL) { //error handle for klocwork
		send_error( req, HTTP_BAD_REQUEST, "Bad Request", (char *) 0,
			    "Can't parse request." );
		goto err;
	}

	req->path = strpbrk( method_str, " \t\n\r" );

	if ( req->path == (char *) 0 ) {
		send_error( req, HTTP_BAD_REQUEST, "Bad Request", (char *) 0,
			    "Can't parse request." );
		goto err;
	}

	*(req->path)++ = '\0';
	req->path += strspn( req->path, " \t\n\r" );
	req->protocol = strpbrk( req->path, " \t\n\r" );

	if ( req->protocol == (char *) 0 ) {
		req->protocol = "HTTP/1.0";
		send_error(req, HTTP_BAD_REQUEST, "Bad Request", (char *) 0,
			   "Can't parse request." );
		goto err;
	}

	*(req->protocol)++ = '\0';
	req->query = strchr( req->path, '?' );

	if ( req->query == (char *) 0 )
		req->query = "";
	else
		*(req->query)++ = '\0';

	req->query_len = strlen(req->query);

	/* Parse the rest of the request headers. */
	while ((line = get_request_line(req)) != (char *)0) {
		if (line[0] == '\0') {
			break;
		} else if (strncasecmp(line, "Authorization:", 14) == 0) {
			cp = &line[14];
			cp += strspn(cp, " \t");
			req->authorization = cp;
		} else if (strncasecmp(line, "Content-Length:", 15) == 0) {
			cp = &line[15];
			cp += strspn(cp, " \t");
			req->content_length = atol(cp);
		} else if (strncasecmp(line, "Content-Type:", 13) == 0) {
			cp = &line[13];
			cp += strspn(cp, " \t");
			req->content_type = cp;
		} else if (strncasecmp(line, "Cookie:", 7) == 0) {
			cp = &line[7];
			cp += strspn(cp, " \t");
			req->cookie = cp;
		} else if (strncasecmp(line, "Host:", 5) == 0) {
			cp = &line[5];
			cp += strspn(cp, " \t");
			req->host = cp;
		} else if (strncasecmp(line, "If-Modified-Since:", 18) == 0) {
			cp = &line[18];
			cp += strspn(cp, " \t" );
			req->if_modified_since = tdate_parse(cp);
		} else if (strncasecmp(line, "Referer:", 8) == 0) {
			cp = &line[8];
			cp += strspn(cp, " \t");
			req->referer = cp;
		} else if (strncasecmp(line, "Origin:", 7) == 0) {
			cp = &line[7];
			cp += strspn(cp, " \t");
			req->origin = cp;
		} else if (strncasecmp(line, "X-Requested-With:", 17) == 0) {
			req->xhr = 1;
		} else if (strncasecmp(line, "X-Settings-Rev:", 15) == 0) {
			cp = &line[15];
			cp += strspn(cp, " \t");
			req->settings_rev = cp;
		} else if (strncasecmp(line, "Accept-Encoding:", 16) == 0) {
			req->accept_gzip = http_accepts_gzip(&line[16]);
		} else if (strncasecmp(line, "User-Agent:", 11) == 0) {
			cp = &line[11];
			cp += strspn(cp, " \t");
			req->useragent = cp;
		} else if (strncasecmp(line, "SOAPAction:", 11) == 0) {
			cp = &line[11];
			cp += strspn(cp, " \t");
			req->soap_action = cp;
		}
	}

	if ( strcasecmp( method_str, get_method_str( METHOD_GET ) ) == 0 )
		req->method = METHOD_GET;
	else if ( strcasecmp( method_str, get_method_str( METHOD_HEAD ) ) == 0 )
		req->method = METHOD_HEAD;
	else if ( strcasecmp( method_str, get_method_str( METHOD_POST ) ) == 0 )
		req->method = METHOD_POST;
	else {
		send_error( req, HTTP_NOT_IMPLEMENT, "Not Implemented", (char *) 0,
			    "That method is not implemented." );
		goto err;
	}

	/* CSRF: a POST whose Origin or Referer names another site is refused (Basic
	 * credentials stay in the browser, so any page could otherwise change the settings
	 * or install firmware). Without both headers (non-browser clients) it passes. */
	if (req->method == METHOD_POST && !http_same_origin(req)) {
		/* the headers come from an unauthenticated client: cut short and at most
		 * one line every 10 s, so they cannot flush the log ring */
		static time_t last_xs;
		time_t now_s = time(0);
		if (!last_xs || now_s - last_xs >= 10 || now_s < last_xs) {
			last_xs = now_s ? now_s : 1;
			diag_printf("[HTTPD]: cross-site POST refused (Origin \"%.48s\", Referer \"%.48s\")\n",
				req->origin ? req->origin : "", req->referer ? req->referer : "");
		}
		send_error(req, HTTP_FORBIDDEN, "Forbidden", (char *) 0, "Cross-site request refused.");
		goto drain;
	}

	strdecode( req->path, req->path );

	if ( req->path[0] != '/' ) {
		send_error( req, HTTP_BAD_REQUEST, "Bad Request", (char *) 0,
			    "Bad filename." );
		goto err;
	}

	req->file = &(req->path[1]);
	//if ( request.file[0] == '\0' )
	//	request.file = "./";
	de_dotdot( req->file );

	if ( req->file[0] == '/' ||
	     ( req->file[0] == '.' && req->file[1] == '.' &&
	       ( req->file[2] == '\0' || req->file[2] == '/' ) ) ) {
		send_error( req, HTTP_BAD_REQUEST, "Bad Request", (char *) 0,
			    "Illegal filename." );
		goto err;
	}

#if 0

	if ( vhost )
		file = virtual_file( file );

#endif
	/* add check file or directory in here */

	/* process POST */
	if (req->method == METHOD_POST) {
		int c, err_code;
		long total_len = req->content_length;

		/* authentication and size limit before the body */
		err_code = httpd_post_check(req);

		if (err_code != 0) {
			send_err_code(req, err_code);
			goto drain;
		}

		/* body bytes that arrived with the headers */
		c = req->request_len - req->request_idx;

		if (total_len >= 0 && c > total_len)
			c = total_len;

		/* the whole body in one block (Content-Length): no realloc while it arrives */
		if (total_len > 0 && content_alloc(&(req->content), total_len) < 0) {
			diag_printf("[HTTPD]: no memory for a request body of %ld bytes\n", total_len);
			send_err_code(req, HTTP_ERROR);
			goto drain;
		}

		if (c > 0 && (add_to_content(&(req->content),
					     &(req->request[req->request_idx]), c) < 0)) {
			diag_printf("%s:%d goto err\n", __FUNCTION__, __LINE__);
			goto err;
		}

		body_deadline = cyg_current_time() + HTTPD_BODY_TICKS_BASE + total_len / HTTPD_BODY_BYTES_PER_TICK;

		while (c < total_len) {
			r = httpd_read_by(req, buf, MIN(sizeof(buf), total_len - c), body_deadline);

			if (r <= 0) {
				diag_printf("process METHOD_POST error	! r =%d\n", r);
				goto err;
			}

			if (add_to_content(&(req->content), buf, r) < 0)
				goto err;

			c += r;
		}

		if (req->content && req->content_type
		    && (strstr(req->content_type, "multipart/form-data") != NULL)) {
			process_multipart(req);
		} else {

			//req->query = req->content;
			//req->query_len = req->content_len;
			if (req->content) {
				req->query = req->content->buf;
				req->query_len = req->content->len;
			} else {
				req->query = 0;
				req->query_len = 0;
			}
		}
	}

	/* a POST changes settings: never at the same time as the group thread applies or saves
	 * them (init/group.c) */
	if (req->method == METHOD_POST && !http_post_unlocked(req)) {
		group_cfg_lock();
		do_file(req);
		group_cfg_unlock();
	} else
		do_file(req);
	goto err;

drain:
	/* early error reply, body not read: what the client is still sending is read and
	 * dropped for a moment (never stored), so the close does not reset the connection
	 * before the client has read the reply */
	httpd_flush(req);
	{
		long left = req->content_length - (req->request_len - req->request_idx);
		cyg_tick_count_t until = cyg_current_time() + HTTPD_DRAIN_TICKS;

		while (left > 0 && (r = httpd_read_by(req, buf, MIN(sizeof(buf), left), until)) > 0)
			left -= r;
	}

err:

	free_request(req);
	httpd_flush(req);
	close(req->conn_fd);
}

//------------------------------------------------------------------------------
// FUNCTION
//
//
// DESCRIPTION
//
//
// PARAMETERS
//
//
// RETURN
//
//
//------------------------------------------------------------------------------
static void request_init(http_req *req)
{
	/* the request lives on the HTTPD_process stack, over what earlier calls left there:
	 * every field starts as zero, so none can be forgotten */
	memset(req, 0, sizeof(*req));

	req->remoteuser = (char *) 0;
	req->method = -1;
	req->path = (char *) 0;
	req->file = (char *) 0;
	req->query = "";
	req->query_len = 0;
	req->query_tbl = NULL;
	req->queryinit = 0;
	req->protocol = "HTTP/1.0";
	req->status = 0;
	req->bytes = -1;
	req->req_hostname = (char *) 0;

	req->authorization = (char *) 0;
	req->content_type = (char *) 0;
	req->content_length = -1;
	req->cookie = (char *) 0;
	req->host = (char *) 0;
	req->if_modified_since = (time_t) - 1;
	req->referer = "";
	req->useragent = "";
	req->origin = "";
	req->xhr = 0;
	req->settings_rev = NULL;
	req->accept_gzip = 0;

	req->content = NULL;
	//req->content_size = 0;
	//req->content_len = 0;

	req->request = NULL;
	req->request_size = 0;
	req->request_len = 0;
	req->request_idx = 0;

	req->response = NULL;
	req->response_size = 0;
	req->response_len = 0;
	req->result = 0;

	req->soap_action = NULL;
}


//------------------------------------------------------------------------------
// FUNCTION
//
//
// DESCRIPTION
//
//
// PARAMETERS
//
//
// RETURN
//
//
//------------------------------------------------------------------------------
static void de_dotdot( char *file )
{
	char *cp;
	char *cp2;
	int l;

	/* Elide any xxx/../ sequences. */
	while ( ( cp = strstr( file, "/../" ) ) != (char *) 0 ) {
		for ( cp2 = cp - 1; cp2 >= file && *cp2 != '/'; --cp2 )
			continue;

		if ( cp2 < file )
			break;

		(void) strcpy( cp2, cp + 3 );
	}

	/* Also elide any xxx/.. at the end. */
	while ( ( l = strlen( file ) ) > 3 &&
		strcmp( ( cp = file + l - 3 ), "/.." ) == 0 ) {
		for ( cp2 = cp - 1; cp2 >= file && *cp2 != '/'; --cp2 )
			continue;

		if ( cp2 < file )
			break;

		*cp2 = '\0';
	}
}

//------------------------------------------------------------------------------
// FUNCTION
//
//
// DESCRIPTION
//
//
// PARAMETERS
//
//
// RETURN
//
//
//------------------------------------------------------------------------------
static void do_file(http_req *req)
{
	char idx[255];
	char fixed_type[255];
	char extra[100];
	char *type;
	webpage_entry *fileptr, *gz;
	int last_mod = time_pages_created;
	char *new_file = NULL;
	int	err_code = HTTP_REQUEST_OK;
	char *cmd;
	char *old_file = NULL;

	LEA_DBG("%s %s\n",
		req->method == METHOD_POST ? "POST" : (req->method == METHOD_GET ? "GET" :
		(req->method == METHOD_HEAD ? "HEAD" : "UNKOWN")), req->file);

	/* if no page was specified, redirect to default page */
	if (httpd_target(req, idx, sizeof(idx)) == idx) {
		old_file = req->file;
		req->file = idx;
	}

	if(req->if_modified_since != -1) {
		/* we don't hope browser get pages from cache */
		last_mod = (req->if_modified_since < time_pages_created) ?
			   time_pages_created : req->if_modified_since + 1;
	}

	/* Get handle */
	fileptr = file_lookup(req->file, 0);

	if (fileptr) {
		switch (req->method) {
			case METHOD_GET:
				if (!(fileptr->flag & NO_AUTH)) {
					err_code = httpd_auth(req);

					if (err_code != 0)
						goto err_out;
				}

				cmd = WEB_query(req, "CMD");

				/* CSRF: CMD changes the settings and is accepted only with POST (which has
				 * the Origin/Referer check). A GET can come from an <img> on any site with the
				 * cached Basic credentials and without both headers; the page never uses it. */
				if (cmd) {
					diag_printf("[HTTPD]: CMD with GET refused (%s)\n", req->file);
					err_code = HTTP_METHOD_NA;
					goto err_out;
				}

				break;

			case METHOD_POST:
				if (fileptr->flag & NO_AUTH) {
					err_code = HTTP_BAD_REQUEST;
					goto err_out;
				}

				/* normally already passed in handle_request, before the body */
				err_code = httpd_auth(req);

				if(err_code != 0)
					goto err_out;

				new_file = cgiFunc(fileptr, req);

				if (new_file) {
					fileptr = get_file_handle(new_file);

					if (!fileptr) {
						err_code = HTTP_ERROR;
						goto err_out;
					}
				}

				break;

			default:
				err_code = HTTP_METHOD_NA;
				goto err_out;
		}

#if 0

		// Now read the file
		if (!read_file(fileptr)) {
			// Read file fail
			close_file(fileptr);
			err_code = HTTP_ERROR;
			goto err_out;
		}

#endif
		// Send file out
		type = get_mime_type(req->file );
		mime_fix(fixed_type, sizeof(fixed_type), type, CHARSET, req->file);
		/* the log and the settings file are text written by others (headers of
		 * unauthenticated requests, names of clients): never interpreted as HTML */
		if (!strcmp(req->file, "log.html") || !strcmp(req->file, "config_backup.html"))
			snprintf(fixed_type, sizeof(fixed_type), "text/plain; charset=utf-8");

		/* GZIP (web.cfg): a gzip copy of the page is stored right after it; the
		 * answer depends on Accept-Encoding, so every answer for it says so (Vary) */
		gz = file_gzip_twin(fileptr);
		/* snprintf here is diag_snprintf, which writes the terminating NUL only after a
		 * character: with nothing to write (no CACHE, no gzip copy) extra would keep stack
		 * garbage and go out as a bogus header line */
		extra[0] = '\0';
		snprintf(extra, sizeof(extra), "%s%s%s",
			 (fileptr->flag & CACHE) ? "Cache-Control: no-cache" : "",
			 ((fileptr->flag & CACHE) && gz) ? "\r\n" : "",
			 gz ? "Vary: Accept-Encoding" : "");

		/* a saved Wi-Fi password in the answer: the browser must not store it */
		if (!strcmp(req->file, "wifi_key.html"))
			strcpy(extra, "Cache-Control: no-store");
		/* client lists, also read by programs: never cached */
		if (!strcmp(req->file, "group_clients.html"))
			strcpy(extra, "Cache-Control: no-store");
		/* the same for a new token */
		if (!strcmp(req->file, "token_apply.html"))
			strcpy(extra, "Cache-Control: no-store");

#if 1

		/* CACHE (web.cfg): the browser keeps the page but asks every time
		 * ("Cache-Control: no-cache" = revalidate before each use). Last-Modified is the build
		 * time of the pages; If-Modified-Since equal to it gets 304 without reading the page.
		 * Equal, not "at least": after installing or testing in RAM an older build the copy
		 * of a newer one must not be kept. */
		if (fileptr->flag & CACHE) {
//			diag_printf("http: cache %x, %x\n", req->if_modified_since, time_pages_created);
			last_mod = time_pages_created;
			if ((req->if_modified_since != (time_t) - 1)
			    && (req->if_modified_since == time_pages_created) ) {
				add_headers(req, 304, "Not Modified", extra, fixed_type, -1,
					    time_pages_created, 0);
				send_response(req);
				close_file(fileptr);

				if (old_file !=
				    NULL)//if old_file !=NULL, req->file is a local variable address
					req->file = old_file;//klocwork fix warning,

				return;
			}
		}

#endif

		/* the gzip copy goes out as it is stored: no malloc of the whole page and no
		 * LZMA (index.js alone is ~105 KB decompressed). Clients without gzip get the
		 * LZMA copy as before. */
		if (gz && zweb_location && req->accept_gzip && req->method == METHOD_GET) {
			char gzextra[140];

			snprintf(gzextra, sizeof(gzextra), "%s%sContent-Encoding: gzip",
				 extra, extra[0] ? "\r\n" : "");
			add_headers( req, HTTP_REQUEST_OK, "Ok", gzextra, fixed_type, gz->size,
				     last_mod, !(fileptr->flag & CACHE));
			send_response(req);
			httpd_write(req, (char *)(zweb_location + gz->offset), gz->size);

			if (old_file != NULL)
				req->file = old_file;

			return;
		}

		// Now read the file
		if (!read_file(fileptr)) {
			// Read file fail
			close_file(fileptr);
			err_code = HTTP_ERROR;
			goto err_out;
		}

		{
			cmd = WEB_query(req, "CMD");
			/* Wireless SiteSurvey result will be returned manually */
			if (!(cmd && !strcmp(cmd, "WIRELESS_SITESURVEY"))) {
				add_headers( req, HTTP_REQUEST_OK, "Ok",
					     extra[0] ? extra : (char *) 0,
					     fixed_type, -1, last_mod, !(fileptr->flag & CACHE));
				send_response(req);
				(*fileptr->fileFunc)(req, fileptr->param);	
			}
		}
		close_file(fileptr);
		
		return;
	} else {
		err_code = httpd_auth(req);

		if (err_code != 0)
			goto err_out;

		/* if webpage location has been changed, we hope it can do reboot at least */
		//if(!strcmp(req->file, CMD_PAGE))
		/*if(!strncmp(req->file, CMD_PAGE, 3))
		{
				add_headers( req, HTTP_REQUEST_OK, "Ok", (char*) 0, fixed_type, -1, last_mod, 1);
			send_response(req);
			CGI_do_cmd(req);
				WEB_printf(req, RESTART_MSG_PAGE);
			}
		else*/
		/* the legacy CMD_PAGE (CGI_do_cmd: any setting, no checks) is gone: cgiFileMiss
		 * answers -1 for it as for any unknown page */
		if (cgiFileMiss(req) != 0)
			err_code = HTTP_NOT_FOUND;
	}

err_out:

	send_err_code(req, err_code);

	if (old_file !=
	    NULL)//if old_file !=NULL, req->file is a local variable address
		req->file = old_file;//klocwork fix warning,

	return;
}

/* The error reply for err_code (HTTP_REQUEST_OK or unknown: nothing): do_file, and
 * handle_request when a POST is refused before its body is read */
static void send_err_code(http_req *req, int err_code)
{
	char header[255];
	extern char *basic_realm;

	switch (err_code) {
		case HTTP_UNAUTHORIZED:
			/* requests from the page (automatic refresh): no WWW-Authenticate,
			 * so the browser does not open its login dialog on every refresh; the page
			 * stops and asks to reload, and only then the login prompt appears */
			if (req->xhr) {
				send_error(req, HTTP_UNAUTHORIZED, "Unauthorized", (char *) 0, "Authorization required.");
				break;
			}
			snprintf(header, sizeof(header), "WWW-Authenticate: Basic realm=\"%s\"",
				 basic_realm);
			send_error(req, HTTP_UNAUTHORIZED, "Unauthorized", header,
				   "Authorization required." );
			break;

		case HTTP_TOO_LARGE:
			send_error( req, HTTP_TOO_LARGE, "Payload Too Large", (char *) 0,
				    "Request body too large." );
			break;

		case HTTP_FORBIDDEN:
			send_error( req, HTTP_FORBIDDEN, "Forbidden", (char *) 0, "Forbidden." );
			break;

		case HTTP_BAD_REQUEST:
			send_error(req, HTTP_BAD_REQUEST, "Bad Request", (char *) 0,
				   "Bad request.");
			break;

		case HTTP_NOT_FOUND:
			send_error( req, HTTP_NOT_FOUND, "Not Found", (char *) 0,
				    "File not found.");
			break;

		case HTTP_METHOD_NA:
			send_error( req, HTTP_METHOD_NA, "Not Support", (char *) 0,
				    "Method not supported.");
			break;

		case HTTP_ERROR:
			send_error( req, HTTP_ERROR, "Server Error", (char *) 0,
				    "Internal server error.");
			break;

		case HTTP_HDR_TOO_LARGE:
			send_error( req, HTTP_HDR_TOO_LARGE, "Request Header Fields Too Large", (char *) 0,
				    "Request headers too large." );
			break;

		default:
			break;
	}
}

//------------------------------------------------------------------------------
// FUNCTION
//
//
// DESCRIPTION
//
//
// PARAMETERS
//
//
// RETURN
//
//
//------------------------------------------------------------------------------
int get_file_handle(char *filename)
{
	return (int)file_lookup(filename, 0);
}

/* the entry of a page (its offset in the web data set), or NULL; quiet: no "not found"
 * line (lookup made before the body of a POST, do_file looks it up again) */
static webpage_entry *file_lookup(char *filename, int quiet)
{
	webpage_entry *entry;
	char *p;
	int offset;

	offset = 0;
	entry = &webpage_table[0];

	while (entry->path) {
		p = entry->path;

		while (*p == '/' || *p == '\\')
			p++;

		if (strcmp(filename, p) == 0)
			break;

		offset += entry->size;
		entry++;
	}

	if (entry->path) {
		if (zweb_location == 0 && (entry->flag & WEBP_LOCKED) == 0)
			return 0;

		entry->offset = offset;
		return entry;
	}

	if (!quiet && strcmp(filename, "favicon.ico") !=
	    0) { //favicon.ico icons, that get displayed in the address bar of every browser.
		/* the name comes from a client that may not be signed in (up to about 8 KB):
		 * cut short and at most one line every 10 s, so it cannot flush the log ring */
		static time_t last_nf;
		time_t now_s = time(0);
		if (!last_nf || now_s - last_nf >= 10 || now_s < last_nf) {
			last_nf = now_s ? now_s : 1;
			diag_printf("[http]: file \"%.64s\" not found\n", filename);
		}
	}

	return 0;
}

/* the WEBP_GZIP copy webcomp stores right after entry (GZIP list in web.cfg), with
 * its offset set, or NULL. entry comes from file_lookup (its offset is set). */
static webpage_entry *file_gzip_twin(webpage_entry *entry)
{
	webpage_entry *next = entry + 1;

	if ((entry->flag & WEBP_GZIP) || next->path == 0 || !(next->flag & WEBP_GZIP) ||
	    strcmp(next->path, entry->path) != 0)
		return 0;

	next->offset = entry->offset + entry->size;
	return next;
}

//------------------------------------------------------------------------------
// FUNCTION
//
//
// DESCRIPTION
//
//
// PARAMETERS
//
//
// RETURN
//
//
//------------------------------------------------------------------------------
int read_file(webpage_entry *entry)
{
	if (entry->path) {
		if (entry->flag & WEBP_COMPRESS) {
			int datalen;
			void *dataptr = NULL;
			extern	int zweb_page_size_max;

			if ((entry->flag & WEBP_LOCKED) ||
			    entry->param != NULL) {
				return (int)entry;
			}

			if (zweb_location == 0)
				return 0;

			//datalen = gzip_org_len(zweb_location+entry->offset, entry->size);
			datalen = lzma_org_len(zweb_location + entry->offset);

			//diag_printf("**length:[%d]**\n",datalen);
			//datalen = zweb_page_size_max;
			if(datalen ==
			    0) { //means this file just has c file, not have html data,such as:profile.bin,syslog.bin
				return (int)entry; //so we just return.not do anything.
			}

			if( datalen > zweb_page_size_max) {
				diag_printf("%s, file size exceed %d\n", entry->path, zweb_page_size_max);
				goto perr;
			}

			dataptr = malloc(datalen);

			if (dataptr) {
				int try_counter = 0;
				int error = 0;
				unsigned int outlen;
try_again:
				try_counter++;
				/* in: room in dataptr; out: bytes decoded. Set on every try (uncompress
				 * changes it), and the page must come out whole */
				outlen = datalen;
				error = uncompress(dataptr, &outlen, (char *)(zweb_location + entry->offset),
						   entry->size);

				//if (decompress(dataptr, &datalen, zweb_location+entry->offset, entry->size) < 0)
				if ((error != 0 && error != 6) || outlen != datalen) {
					diag_printf("\nunzip %s, offset=%d, size=%d, datalen=%d/%d, error![%d]\n",
						    entry->path,
						    entry->offset,
						    entry->size,
						    outlen, datalen, error);

					if(try_counter < 2)
						goto try_again;

					free(dataptr);
					goto perr;
				}
			} else {
				diag_printf("%d, No memory for zip\n", entry->offset);
				goto perr;
			}

			entry->param = dataptr;
		} else	// no compression
			entry->param = (void *)(zweb_location + entry->offset);

		return (int)entry;
	}

perr:
	return 0;
}

int query_webfile_len(webpage_entry *entry)
{
	if (entry->path) {
		if (entry->flag & WEBP_COMPRESS) {
			//return gzip_org_len(zweb_location+entry->offset, entry->size);
			return lzma_org_len(zweb_location + entry->offset);
		} else
			return entry->size;
	}

	return -1;
}

int copy_webfile(webpage_entry *entry, char *dst, int len)
{
	int flen;

	if ((dst == NULL) || (len == 0))
		return 0;

	if (read_file(entry) == 0)
		return 0;

	flen = query_webfile_len(entry);

	if (len <= flen)
		flen = len;

	memcpy(dst, entry->param, flen);
	return flen;
}

//------------------------------------------------------------------------------
// FUNCTION
//
//
// DESCRIPTION
//
//
// PARAMETERS
//
//
// RETURN
//
//
//------------------------------------------------------------------------------
int close_file(void *file)
{
	webpage_entry *entry = (webpage_entry *)file;

	if (entry &&
	    (entry->flag & WEBP_COMPRESS) &&
	    (entry->flag & WEBP_LOCKED) == 0) {
		if (entry->param) {
			free(entry->param);
			entry->param = 0;
		}
	}

	return 0;
}

//------------------------------------------------------------------------------
// FUNCTION
//
//
// DESCRIPTION
//
//
// PARAMETERS
//
//
// RETURN
//
//
//------------------------------------------------------------------------------
void	lock_web_file(char *filename)
{
	webpage_entry *entry;

	entry = (webpage_entry *)get_file_handle(filename);

	if (!entry)
		return;

	if ((entry->flag & WEBP_LOCKED) == 0) {
		int TeRs = read_file(entry);
		entry->flag |= WEBP_LOCKED;
	}
}

void	unlock_web_file(char *filename)
{
	webpage_entry *entry = (webpage_entry *)get_file_handle(filename);

	if (entry) {
		entry->flag &= ~WEBP_LOCKED;
		close_file(entry);
	}
}

//------------------------------------------------------------------------------
// FUNCTION
//
//
// DESCRIPTION
//
//
// PARAMETERS
//
//
// RETURN
//
//
//------------------------------------------------------------------------------
void HTTPD_update(void)
{
	HTTPD_reconf = 1;
}

//------------------------------------------------------------------------------
// FUNCTION
//
//
// DESCRIPTION
//
//
// PARAMETERS
//
//
// RETURN
//
//
//------------------------------------------------------------------------------
#if 0
static char *virtual_file( char *file )
{

	char *cp;
	static char vfile[10000];

	/* Use the request's hostname, or fall back on the IP address. */
	if ( host != (char *) 0 )
		req_hostname = host;
	else {
		usockaddr usa;
		int sz = sizeof(usa);

		if ( getsockname( conn_fd, &usa.sa, &sz ) < 0 )
			req_hostname = "UNKNOWN_HOST";
		else
			req_hostname = ntoa( &usa );
	}

	/* Pound it to lower case. */
	for ( cp = req_hostname; *cp != '\0'; ++cp )
		if ( isupper( *cp ) )
			*cp = tolower( *cp );

	(void) snprintf( vfile, sizeof(vfile), "%s/%s", req_hostname, file );
	return vfile;
}
#endif /* 0 */

//------------------------------------------------------------------------------
// FUNCTION
//
//
// DESCRIPTION
//
//
// PARAMETERS
//
//
// RETURN
//
//
//------------------------------------------------------------------------------
void send_error( http_req *req, int s, char *title, char *extra_header,
		 char *text )
{
	add_headers( req, s, title, extra_header, "text/html", -1, -1, 1);

	send_error_body( req, s, title, text );

}

//------------------------------------------------------------------------------
// FUNCTION
//
//
// DESCRIPTION
//
//
// PARAMETERS
//
//
// RETURN
//
//
//------------------------------------------------------------------------------
static void send_error_body( http_req *req, int s, char *title,
			     char *text )
{
	char buf[500];
	int buflen;

	/* Try server-wide custom error page. */
	if ( send_error_file(req, s) )
		return;

	/* Send built-in error page. */
	buflen = snprintf(
			 buf, sizeof(buf),
			 "<HTML><HEAD><TITLE>%d %s</TITLE></HEAD>\n<BODY BGCOLOR=\"#cc9999\"><H4>%d %s</H4>\n",
			 s, title, s, title );
	add_to_response( req, buf, buflen );
	buflen = snprintf( buf, sizeof(buf), "%s\n", text );
	add_to_response( req, buf, buflen );

	if ( match( "**MSIE**", req->useragent ) ) {
		int n;
		buflen = snprintf( buf, sizeof(buf), "<!--\n" );
		add_to_response( req, buf, buflen );

		for ( n = 0; n < 6; ++n ) {
			buflen = snprintf( buf, sizeof(buf),
					   "Padding so that MSIE deigns to show this error instead of its own canned one.\n" );
			add_to_response( req, buf, buflen );
		}

		buflen = snprintf( buf, sizeof(buf), "-->\n" );
		add_to_response( req, buf, buflen );
	}

	buflen = snprintf( buf, sizeof(buf), "</BODY></HTML>\n");
	add_to_response( req, buf, buflen );
	send_response(req);
}

//------------------------------------------------------------------------------
// FUNCTION
//
//
// DESCRIPTION
//
//
// PARAMETERS
//
//
// RETURN
//
//
//------------------------------------------------------------------------------
static int send_error_file( http_req *req, int err_code )
{
	char *filename = NULL;
	webpage_entry *fileptr;
	struct err_page *errpg;

	for(errpg = &error_files[0]; errpg->filename; errpg++) {
		if(errpg->code == err_code) {
			filename = errpg->filename;
			break;
		}
	}

	if ( !filename || !(fileptr = (webpage_entry *)get_file_handle(filename)) )
		return 0;

	if(read_file(fileptr))
		return 0;

	send_response(req); /* send head first */
	fileptr->fileFunc(req, fileptr->param);
	close_file(fileptr);

	return 1;
}

//------------------------------------------------------------------------------
// FUNCTION
//
//
// DESCRIPTION
//
//
// PARAMETERS
//
//
// RETURN
//
//
//------------------------------------------------------------------------------
void add_headers( http_req *req, int s, char *title, char *extra_header,
		  char *mime_type, long b, time_t mod, int nocache )
{
	unsigned long now;
	char timebuf[100];
	char buf[1000];
	int buflen;

	req->status = s;
	req->bytes = b;
	start_response(req);
	buflen = snprintf( buf, sizeof(buf), "%s %d %s\r\n", req->protocol,
			   req->status, title );
	add_to_response( req, buf, buflen );
	buflen = snprintf( buf, sizeof(buf), "Server: %s\r\n", SERVER_NAME );
	add_to_response( req, buf, buflen );
	/* the real clock (SNTP, same as the schedules and WireGuard): time() and the legacy
	 * ntp_time() do not get it. Without a known time no Date is sent (RFC 7231 allows it)
	 * rather than a 1970 one. */
	now = wg_ecos_unix_time(0);
	if ( now != 0 && http_date_format( timebuf, sizeof(timebuf), now ) ) {
		buflen = snprintf( buf, sizeof(buf), "Date: %s\r\n", timebuf );
		add_to_response( req, buf, buflen );
	}

	if ( extra_header != (char *) 0 ) {
		buflen = snprintf( buf, sizeof(buf), "%s\r\n", extra_header );
		add_to_response( req, buf, buflen );
	}

	/* the declared type only (no sniffing of text as HTML), and no page of the
	 * device inside another site's frame (clickjacking) */
	buflen = snprintf( buf, sizeof(buf), "X-Content-Type-Options: nosniff\r\nX-Frame-Options: DENY\r\n" );
	add_to_response( req, buf, buflen );

	if(nocache) {
		buflen = snprintf( buf, sizeof(buf),
				   "Pragma: no-cache\r\nCache-Control: no-cache\r\n");
		add_to_response( req, buf, buflen );
	}

	if ( mime_type != (char *) 0 ) {
		buflen = snprintf( buf, sizeof(buf), "Content-Type: %s\r\n", mime_type );
		add_to_response( req, buf, buflen );
	}

	if ( req->bytes >= 0 ) {
		buflen = snprintf( buf, sizeof(buf), "Content-Length: %ld\r\n",
				   req->bytes );
		add_to_response( req, buf, buflen );
	}

	if ( mod != (time_t) - 1 && http_date_format( timebuf, sizeof(timebuf), (unsigned long) mod ) ) {
		buflen = snprintf( buf, sizeof(buf), "Last-Modified: %s\r\n", timebuf );
		add_to_response( req, buf, buflen );
	}

	buflen = snprintf( buf, sizeof(buf), "Connection: close\r\n\r\n" );
	add_to_response( req, buf, buflen );
}

//------------------------------------------------------------------------------
// FUNCTION
//
//
// DESCRIPTION
//
//
// PARAMETERS
//
//
// RETURN
//
//
//------------------------------------------------------------------------------
static char *get_request_line( http_req *req )
{
	int i;
	char c;

	for ( i = req->request_idx; req->request_idx < req->request_len;
	      ++req->request_idx ) {
		c = req->request[req->request_idx];

		if ( c == '\n' || c == '\r' ) {
			req->request[req->request_idx] = '\0';
			++req->request_idx;

			if ( c == '\r' && req->request_idx < req->request_len &&
			     req->request[req->request_idx] == '\n' ) {
				req->request[req->request_idx] = '\0';
				++(req->request_idx);
			}

			return &(req->request[i]);
		}
	}

	return (char *) 0;
}

//------------------------------------------------------------------------------
// FUNCTION
//
//
// DESCRIPTION
//
//
// PARAMETERS
//
//
// RETURN
//
//
//------------------------------------------------------------------------------
static void start_response( http_req *req)
{
	req->response_len = 0;
}

//------------------------------------------------------------------------------
// FUNCTION
//
//
// DESCRIPTION
//
//
// PARAMETERS
//
//
// RETURN
//
//
//------------------------------------------------------------------------------
static void add_to_response( http_req *req, char *str, int len )
{
	add_to_buf( &(req->response), &(req->response_size), &(req->response_len),
		    str, len );
}

//------------------------------------------------------------------------------
// FUNCTION
//
//
// DESCRIPTION
//
//
// PARAMETERS
//
//
// RETURN
//
//
//------------------------------------------------------------------------------
void send_response(http_req *req)
{
	httpd_write(req, req->response, req->response_len);
}

//------------------------------------------------------------------------------
// FUNCTION
//
//
// DESCRIPTION
//
//
// PARAMETERS
//
//
// RETURN
//
//
//------------------------------------------------------------------------------
/* 0, or -1 without memory: then nothing is added and the buffer stays as it was
 * (still owned by the request, freed by free_request) */
static int add_to_buf( char **bufP, int *bufsizeP, int *buflenP,
			char *str, int len )
{
	char *nbuf;
	int nsize;

	if ( *bufP == 0 ) {
		/* also after a failed malloc, whose size may be too small for len */
		if(*bufsizeP <= len)
			*bufsizeP = len + 2000;

		nbuf = (char *) malloc( *bufsizeP );

		if ( nbuf == (char *) 0 ) {
			printf("add_to_buf: out of memory\n");
			return -1;
		}

		*bufP = nbuf;
		*buflenP = 0;
	} else if ( *buflenP + len >= *bufsizeP ) {
		nsize = *buflenP + len + 2000;
		nbuf = (char *) realloc( (void *) *bufP, nsize );

		if ( nbuf == (char *) 0 ) {
			printf("add_to_buf: out of memory\n");
			return -1;
		}

		*bufP = nbuf;
		*bufsizeP = nsize;
	}

	(void) memcpy( &((*bufP)[*buflenP]), str, len );
	*buflenP += len;
	(*bufP)[*buflenP] = '\0';
	return 0;
}

//------------------------------------------------------------------------------
// FUNCTION
//
//
// DESCRIPTION
//
//
// PARAMETERS
//
//
// RETURN
//
//
//------------------------------------------------------------------------------
static char *get_method_str( int m )
{
	switch ( m ) {
		case METHOD_GET:
			return "GET";

		case METHOD_HEAD:
			return "HEAD";

		case METHOD_POST:
			return "POST";

		default:
			return (char *) 0;
	}
}

//------------------------------------------------------------------------------
// FUNCTION
//
//
// DESCRIPTION
//		Copies and decodes a string.  It's ok for from and to to be the same string.
//
// PARAMETERS
//
//
// RETURN
//
//
//------------------------------------------------------------------------------
static void strdecode( char *to, char *from )
{
	for ( ; *from != '\0'; ++to, ++from ) {
		if ( from[0] == '%' && isxdigit( from[1] ) && isxdigit( from[2] ) ) {
			*to = hexit( from[1] ) * 16 + hexit( from[2] );
			from += 2;
		} else
			*to = *from;
	}

	*to = '\0';
}

//------------------------------------------------------------------------------
// FUNCTION
//
//
// DESCRIPTION
//
//
// PARAMETERS
//
//
// RETURN
//
//
//------------------------------------------------------------------------------
static int hexit( char c )
{
	if ( c >= '0' && c <= '9' )
		return c - '0';

	if ( c >= 'a' && c <= 'f' )
		return c - 'a' + 10;

	if ( c >= 'A' && c <= 'F' )
		return c - 'A' + 10;

	return 0;           /* shouldn't happen, we're guarded by isxdigit() */
}

//------------------------------------------------------------------------------
// FUNCTION
//
//
// DESCRIPTION
//		Simple shell-style filename matcher.  Only does ? * and **, and multiple
//	patterns separated by |.  Returns 1 or 0.
//
// PARAMETERS
//
//
// RETURN
//
//
//------------------------------------------------------------------------------
int match( const char *pattern, const char *string )
{
	const char * or;

	for (;;) {
		or = strchr( pattern, '|' );

		if ( or == (char *) 0 )
			return match_one( pattern, strlen( pattern ), string );

		if ( match_one( pattern, or - pattern, string ) )
			return 1;

		pattern = or + 1;
	}
}


//------------------------------------------------------------------------------
// FUNCTION
//
//
// DESCRIPTION
//
//
// PARAMETERS
//
//
// RETURN
//
//
//------------------------------------------------------------------------------
static int match_one( const char *pattern, int patternlen,
		      const char *string )
{
	const char *p;

	for ( p = pattern; p - pattern < patternlen; ++p, ++string ) {
		if ( *p == '?' && *string != '\0' )
			continue;

		if ( *p == '*' ) {
			int i, pl;
			++p;

			if ( *p == '*' ) {
				/* Double-wildcard matches anything. */
				++p;
				i = strlen( string );
			} else
				/* Single-wildcard matches anything but slash. */
				i = strcspn( string, "/" );

			pl = patternlen - ( p - pattern );

			for ( ; i >= 0; --i )
				if ( match_one( p, pl, &(string[i]) ) )
					return 1;

			return 0;
		}

		if ( *p != *string )
			return 0;
	}

	if ( *string == '\0' )
		return 1;

	return 0;
}


