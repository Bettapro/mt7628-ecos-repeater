/* Host test of the HTTP login limiter: auth_check and auth_failed (websrc/auth/auth_v2/auth_check.c),
 * cut from the source by tools/test_wifi_ui.py and pasted at IMPLEMENTATION. */
#include <arpa/inet.h>
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#define HTTP_UNAUTHORIZED	401
#define HTTP_FORBIDDEN		403
#define CFG_SYS_IDLET		1
#define LOG_AUTH		0
#define LOG_USER		0
#define SYS_LOG_NOTICE		0
#define LOGM_HTTPD		0
#define STR_authentication_failed	"authentication failed"
#define STR_duplicated		"duplicated"
#define STR_login		"login"
#define NSTR(a)			((int)(a))
#define SysLog(...)		((void)0)

typedef struct {
	unsigned int ip;
	char *host, *authorization, *auth_username;
	int listenif;
} http_req;

#define http_user_num_max	1
static struct userinfo_t {
	char username[32], passwd[32];
	unsigned int admin_addr;
	time_t logout_time;
	int listenif;
} userinfo[http_user_num_max] = { { "admin", "secret" } };

static time_t clock_s = 1000;
#define time(x)	(clock_s)

static int delayed, checked;
static char logged[200];

static void cyg_thread_delay(int ticks) { delayed += ticks; }
static int CFG_get(int id, void *val) { (void)id; *(int *)val = 0; return 0; }
static void logout(struct userinfo_t *user) { user->admin_addr = 0; }

static void diag_printf(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(logged, sizeof logged, fmt, ap);
	va_end(ap);
}

/* the credentials of the test are in clear: a call means that the password was looked at */
static int base64_decode(char *in, char *out, size_t size)
{
	checked++;
	snprintf(out, size, "%s", in);
	return strlen(out);
}

/* IMPLEMENTATION */

static int ask(unsigned int ip, const char *credentials)
{
	static char header[80];
	http_req req;

	memset(&req, 0, sizeof req);
	req.ip = ip;
	req.host = "192.168.1.250";
	if (credentials) {
		snprintf(header, sizeof header, "Basic %s", credentials);
		req.authorization = header;
	}
	return auth_check(&req);
}

#define RIGHT	"admin:secret"
#define WRONG	"admin:guess"
#define A	0x0a000005u	/* 10.0.0.5, host order */

static void clear(void)
{
	memset(auth_fail, 0, sizeof auth_fail);
	clock_s += 10000;
	delayed = 0;
}

static void test_refusal(void)
{
	static const int waits[] = { 60, 120, 240, 480, 900, 900, 900 };
	int i, s;

	clear();
	for (i = 0; i < 4; i++)
		assert(ask(A, WRONG) == HTTP_UNAUTHORIZED);
	assert(ask(A, NULL) == HTTP_UNAUTHORIZED);	/* four mistakes: not refused */
	assert(ask(A, WRONG) == HTTP_UNAUTHORIZED);
	s = auth_fail_slot(A, 0);
	assert(s >= 0 && auth_fail[s].fails == 5 && auth_fail[s].until == clock_s + 30);
	assert(strstr(logged, "5 wrong passwords from 10.0.0.5, refused for 30 s"));
	assert(ask(A, NULL) == HTTP_FORBIDDEN);
	assert(ask(A + 1, NULL) == HTTP_UNAUTHORIZED);	/* per address */

	/* each new mistake doubles the wait, up to 15 minutes */
	for (i = 0; i < 7; i++) {
		clock_s++;
		assert(ask(A, WRONG) == HTTP_FORBIDDEN);
		assert(auth_fail[s].until == clock_s + waits[i]);
	}

	/* one password check a second while refused */
	clock_s++;
	checked = 0;
	assert(ask(A, WRONG) == HTTP_FORBIDDEN && checked == 1);
	i = auth_fail[s].fails;
	assert(ask(A, WRONG) == HTTP_FORBIDDEN);
	assert(ask(A, RIGHT) == HTTP_FORBIDDEN);
	assert(checked == 1 && auth_fail[s].fails == i && delayed == 0);

	/* the right password during a refusal gets in and resets the count */
	clock_s++;
	assert(ask(A, RIGHT) == 0);
	assert(auth_fail[s].fails == 0 && auth_fail[s].until == 0);
	assert(ask(A, NULL) == HTTP_UNAUTHORIZED);
	assert(ask(A, WRONG) == HTTP_UNAUTHORIZED && auth_fail[s].fails == 1);

	/* a refusal that ran out does not reset the count */
	clear();
	for (i = 0; i < 5; i++)
		ask(A, WRONG);
	clock_s += 30;
	assert(ask(A, NULL) == HTTP_UNAUTHORIZED);
	assert(ask(A, WRONG) == HTTP_UNAUTHORIZED);
	assert(auth_fail[auth_fail_slot(A, 0)].until == clock_s + 60);
}

static void test_table_full(void)
{
	unsigned int ip;
	int i;

	clear();
	for (ip = 1; ip <= AUTH_FAIL_SLOTS; ip++, clock_s++)
		for (i = 0; i < 5; i++)
			assert(ask(ip, WRONG) == HTTP_UNAUTHORIZED);
	clock_s -= AUTH_FAIL_SLOTS - 1;		/* all 32 refusals still running */
	for (ip = 1; ip <= AUTH_FAIL_SLOTS; ip++)
		assert(ask(ip, NULL) == HTTP_FORBIDDEN);

	/* an address not in the table: delayed when wrong, always let in when right,
	 * and no running refusal makes room for it */
	assert(delayed == 0);
	assert(ask(A, WRONG) == HTTP_FORBIDDEN && delayed == 200);
	assert(ask(A, NULL) == HTTP_UNAUTHORIZED);
	assert(ask(A, RIGHT) == 0 && delayed == 200);
	assert(auth_fail_slot(A, 0) < 0);
	for (ip = 1; ip <= AUTH_FAIL_SLOTS; ip++)
		assert(auth_fail_slot(ip, 0) >= 0);

	/* two refusals run out: the oldest one is taken */
	clock_s = auth_fail[auth_fail_slot(2, 0)].until;
	assert(ask(A, WRONG) == HTTP_UNAUTHORIZED);
	assert(auth_fail_slot(A, 0) >= 0 && auth_fail_slot(1, 0) < 0 && auth_fail_slot(2, 0) >= 0);
}

static void test_no_password(void)
{
	http_req req;

	clear();
	userinfo[0].passwd[0] = 0;
	memset(&req, 0, sizeof req);
	req.ip = A;
	req.host = "192.168.1.250";
	assert(auth_check(&req) == 0);
	req.host = "evil.example";
	assert(auth_check(&req) == HTTP_FORBIDDEN);
	assert(auth_fail_slot(A, 0) < 0);
}

int main(void)
{
	test_refusal();
	test_table_full();
	test_no_password();
	puts("PASS: HTTP login limiter (refusal and doubling, one check a second, full table)");
	return 0;
}
