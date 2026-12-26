/* Host test of the request path of the web server: handle_request, request_init and the header
 * parsing of httpd/src/httpd.c, the body handling of init/httpd_config.c and cfg_page_stale of
 * cgi_api.c, cut from the sources by tools/test_wifi_ui.py and pasted at HTTP_TYPES and
 * IMPLEMENTATION. The request lives on the stack of the only worker: before request_init it is
 * filled with 0xdeadbeef, so that a field nobody sets is seen (a POST without X-Settings-Rev
 * used to read the stack as a string and stop the device). */
#include <assert.h>
#include <ctype.h>
#include <netinet/in.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <time.h>

/* HTTP_TYPES */

struct listen_sock { int is_ssl; };
struct httpmsg { unsigned int ip; int fd; struct listen_sock *ls; unsigned char lif; unsigned long ready; };
typedef unsigned long long cyg_tick_count_t;

#define LEA_DBG(...)	((void)0)
#define diag_printf(...)	((void)0)
#define MIN(a, b)	((a) < (b) ? (a) : (b))
#define cyg_current_time()	0ULL

/* the fields of request_init and handle_request still hold the fill */
static void fill(void *p, size_t n)
{
	static const unsigned char pattern[4] = { 0xef, 0xbe, 0xad, 0xde };
	size_t i;

	for (i = 0; i < n; i++)
		((unsigned char *)p)[i] = pattern[i & 3];
}

static void check_filled(const http_req *req)
{
	const unsigned char *p = (const unsigned char *)req;
	size_t i;

	for (i = 0; i + 4 <= sizeof *req; i += 4)
		if (!memcmp(p + i, "\xef\xbe\xad\xde", 4)) {
			printf("http_req: bytes %u..%u never set\n", (unsigned)i, (unsigned)i + 3);
			assert(!"a field of http_req was never set");
		}
}

/* what the client sends, in the pieces the socket gives; after them the connection is closed */
static const char *input[4];
static int inputs, next_input;
static int closed, served, refused, sent_error, stale;
static char answer[64], saw[512];
static unsigned int revision = 0x1234abcd;

static int httpd_read_by(http_req *req, char *buf, int len, cyg_tick_count_t deadline)
{
	int n;

	(void)req;
	(void)deadline;
	if (next_input >= inputs)
		return 0;
	n = strlen(input[next_input]);
	assert(n <= len);
	memcpy(buf, input[next_input++], n);
	return n;
}

static int httpd_header_wait(int fd, unsigned long start, unsigned long ready) { (void)fd; (void)start; (void)ready; return 1; }
static int httpd_req_authed;
static void httpd_out_start(int fd) { (void)fd; }
static int httpd_flush(http_req *req) { (void)req; return 0; }
static void stub_close(int fd) { assert(fd == 7); closed++; }
#define close(fd)	stub_close(fd)

static void send_error(http_req *req, int s, char *title, char *extra_header, char *text)
{
	(void)title;
	(void)extra_header;
	(void)text;
	check_filled(req);
	sent_error = s;
	snprintf(answer, sizeof answer, "%s %d", req->protocol, s);
}

static void send_err_code(http_req *req, int code) { check_filled(req); sent_error = code; }
static int httpd_post_check(http_req *req) { check_filled(req); return refused; }
static int http_post_unlocked(http_req *req) { (void)req; return 0; }
static void group_cfg_lock(void) {}
static void group_cfg_unlock(void) {}
static void process_multipart(http_req *req) { (void)req; }

static void WEB_printf(http_req *req, const char *fmt, ...)
{
	(void)req;
	(void)fmt;
}

unsigned int CFG_revision(void) { return revision; }

static int cfg_page_stale(http_req *req);

static void do_file(http_req *req)
{
	check_filled(req);
	served++;
	/* without the header the request has no revision, and nothing of an earlier one */
	stale = cfg_page_stale(req);
	snprintf(saw, sizeof saw, "%d|%s|%.*s|%s|%s|%s|%d|%s", req->method, req->file, req->query_len,
		 req->query ? req->query : "", req->authorization ? req->authorization : "-",
		 req->settings_rev ? req->settings_rev : "-", req->host ? req->host : "-", req->xhr,
		 req->origin);
	assert(!req->auth_username && !req->remoteuser && !req->soap_action && !req->cookie);
}

/* IMPLEMENTATION */

static struct listen_sock ls;

static void ask(const char *a, const char *b)
{
	struct httpmsg msg = { 0x0a000005u, 7, &ls, 1, 0 };

	input[0] = a;
	input[1] = b;
	inputs = !!a + !!b;
	next_input = 0;
	closed = served = sent_error = stale = 0;
	saw[0] = answer[0] = '\0';
	handle_request(&msg);
	assert(closed == 1);
}

int main(void)
{
	/* a save without the header (a script, curl): served, never taken as stale */
	ask("POST /system_apply.html HTTP/1.1\r\nHost: 192.168.1.250\r\nContent-Length: 13\r\n\r\nACTION=rescue", NULL);
	assert(served == 1 && !stale && !sent_error);
	assert(!strcmp(saw, "3|system_apply.html|ACTION=rescue|-|-|192.168.1.250|0|"));

	/* the header of the page: the current revision passes, another one is stale */
	ask("POST /system_apply.html HTTP/1.1\r\nHost: a\r\nX-Settings-Rev: 1234abcd\r\nX-Requested-With: x\r\n"
	    "Authorization: Basic eDp5\r\nContent-Length: 3\r\n\r\n", "a=1");
	assert(served == 1 && !stale);
	assert(!strcmp(saw, "3|system_apply.html|a=1|Basic eDp5|1234abcd|a|1|"));
	ask("POST /system_apply.html HTTP/1.1\r\nHost: a\r\nX-Settings-Rev: 00000001\r\nContent-Length: 3\r\n\r\na=1", NULL);
	assert(served == 1 && stale);
	/* and the next request has nothing of it */
	ask("GET /index.html HTTP/1.1\r\n\r\n", NULL);
	assert(served == 1 && !stale && !strcmp(saw, "1|index.html||-|-|-|0|"));

	/* a POST without a length, and one the client closes before the end of the body */
	ask("POST /system_apply.html HTTP/1.1\r\n\r\n", NULL);
	assert(served == 1 && !stale);
	ask("POST /system_apply.html HTTP/1.1\r\nContent-Length: 100\r\n\r\nACT", NULL);
	assert(!served);
	/* refused before the body */
	refused = 401;
	ask("POST /system_apply.html HTTP/1.1\r\nContent-Length: 100\r\n\r\nACT", NULL);
	assert(!served && sent_error == 401);
	refused = 0;

	/* the connection closed within the headers, or with nothing at all */
	ask("POST /system_apply.html HTTP/1.1\r\nHost: a\r\n", NULL);
	assert(!served && !sent_error);
	ask(NULL, NULL);
	assert(!served && !sent_error);

	/* malformed request lines */
	ask("\r\n\r\n", NULL);
	assert(!served && sent_error == 400);
	ask("GET\r\n\r\n", NULL);
	assert(!served && sent_error == 400);
	ask("GET /\r\n\r\n", NULL);
	assert(!served && !strcmp(answer, "HTTP/1.0 400"));
	ask("PUT / HTTP/1.1\r\n\r\n", NULL);
	assert(!served && sent_error == 501);
	ask("GET index.html HTTP/1.1\r\n\r\n", NULL);
	assert(!served && sent_error == 400);
	/* a POST from another site */
	ask("POST /system_apply.html HTTP/1.1\r\nHost: a\r\nOrigin: http://b\r\nContent-Length: 0\r\n\r\n", NULL);
	assert(!served && sent_error == 403);

	/* the saved password of a network: another site is refused before the page runs */
	ask("POST /wifi_key.html HTTP/1.1\r\nHost: a\r\nOrigin: http://b\r\nContent-Length: 0\r\n\r\n", NULL);
	assert(!served && sent_error == 403);
	ask("POST /wifi_key.html HTTP/1.1\r\nHost: a\r\nReferer: http://b/x\r\nContent-Length: 0\r\n\r\n", NULL);
	assert(!served && sent_error == 403);
	ask("POST /wifi_key.html HTTP/1.1\r\nHost: a\r\nOrigin: http://a\r\nContent-Length: 5\r\n\r\nNET=1", NULL);
	assert(served == 1 && !sent_error);

	puts("PASS: HTTP request over a filled stack (no X-Settings-Rev, closed and malformed requests, one after another)");
	return 0;
}
