/* Host test of the HTTP login limiter and of the read-only tokens: auth_check and auth_failed
 * (websrc/auth/auth_v2/auth_check.c), cut from the source by tools/test_wifi_ui.py and pasted at
 * IMPLEMENTATION; TOKEN_API is the declarations of include/cgi_api.h, TOKEN_CGI is
 * CGI_token_apply (websrc/cgi/cgi_v2/cgi_api.c). */
#include <arpa/inet.h>
#include <assert.h>
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include "sha2.h"

#define HTTP_UNAUTHORIZED	401
#define HTTP_FORBIDDEN		403
#define CFG_SYS_IDLET		1
#define CFG_SYS_API_TOKEN	2
#define CFG_SYS_ADMPASS		3
#define CFG_STR_MAX_SZ		256
#define METHOD_GET		1
#define METHOD_POST		3
/* TOKEN_API */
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
	int listenif, method;
	char *file;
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
#define cyg_current_time()	((unsigned long long)clock_s * 100)

static int delayed, checked;
static char logged[200];

static void cyg_thread_delay(int ticks) { delayed += ticks; }
static int CFG_get(int id, void *val) { (void)id; *(int *)val = 0; return 0; }
static void logout(struct userinfo_t *user) { user->admin_addr = 0; }

/* used by crypto/sha2.c, defined in crypto/util.c */
void wipe(void *p, size_t n) { memset(p, 0, n); }

/* the stored value of the token key */
static char stored[CFG_STR_MAX_SZ];

static int CFG_get_strn(int id, char *val, int sz)
{
	snprintf(val, sz, "%s", id == CFG_SYS_API_TOKEN ? stored : userinfo[0].passwd);
	return 0;
}

static void diag_printf(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(logged, sizeof logged, fmt, ap);
	va_end(ap);
}

/* the decoder of the firmware (lib/base64.c), pasted by tools/test_wifi_ui.py */
/* BASE64 */

/* the credentials of the test are in clear: a call means that the password was looked at.
 * test_bad_header uses the real decoder */
static int real_base64;
static const char *left_over;	/* what the buffer holds when the decoder fails */
static int test_base64_decode(char *in, char *out, size_t size)
{
	checked++;
	if (left_over) {
		snprintf(out, size, "%s", left_over);
		return -1;
	}
	if (real_base64)
		return base64_decode(in, out, size);
	snprintf(out, size, "%s", in);
	return strlen(out);
}

#define base64_decode	test_base64_decode
/* IMPLEMENTATION */

struct cfg_undo { char old[CFG_STR_MAX_SZ]; };
static int save_fails, random_fails;
static unsigned char random_next;
static const char *q_action, *q_name;
static char answer[512];

static int cfg_undo_set(struct cfg_undo **undo, int id, const char *val)
{
	assert(id == CFG_SYS_API_TOKEN && strlen(val) <= 255);
	*undo = malloc(sizeof(**undo));
	strcpy((*undo)->old, stored);
	strcpy(stored, val);
	return 0;
}
static void cfg_undo_free(struct cfg_undo **undo) { free(*undo); *undo = NULL; }
static void cfg_undo_run(struct cfg_undo **undo) { strcpy(stored, (*undo)->old); cfg_undo_free(undo); }
static int cfg_commit_save(void) { return save_fails; }
static int cfg_page_stale(http_req *req) { (void)req; return 0; }

long x_getrandom(void *b, size_t n)
{
	size_t i;

	for (i = 0; i < n; i++)
		((unsigned char *)b)[i] = random_next++;
	return random_fails ? -1 : (long)n;
}

static char *WEB_query(http_req *req, const char *name)
{
	(void)req;
	return (char *)(strcmp(name, "ACTION") ? q_name : q_action);
}

static void WEB_printf(http_req *req, const char *fmt, ...)
{
	size_t n = strlen(answer);
	va_list ap;

	(void)req;
	va_start(ap, fmt);
	vsnprintf(answer + n, sizeof answer - n, fmt, ap);
	va_end(ap);
}

/* TOKEN_CGI */

static int ask(unsigned int ip, const char *credentials)
{
	static char header[80];
	http_req req;

	memset(&req, 0, sizeof req);
	req.ip = ip;
	req.host = "192.168.1.250";
	req.method = METHOD_GET;
	req.file = "index.html";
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
	memset(auth_seen, 0, sizeof auth_seen);
	auth_level = auth_level_time = auth_seen_since = auth_gate_time = 0;
	auth_trusted = auth_trusted_fails = auth_trusted_time = 0;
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
	assert(s >= 0 && auth_fail[s].fails == 5 && auth_wait_left(s, clock_s) == 30);
	assert(strstr(logged, "5 wrong passwords from 10.0.0.5, refused for 30 s"));
	assert(ask(A, NULL) == HTTP_FORBIDDEN);
	assert(ask(A + 1, NULL) == HTTP_UNAUTHORIZED);	/* per address */

	/* each new mistake doubles the wait, up to 15 minutes */
	for (i = 0; i < 7; i++) {
		clock_s++;
		assert(ask(A, WRONG) == HTTP_FORBIDDEN);
		assert(auth_wait_left(s, clock_s) == waits[i]);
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
	assert(auth_fail_slot(A, 0) < 0);
	assert(ask(A, NULL) == HTTP_UNAUTHORIZED);
	assert(ask(A, WRONG) == HTTP_UNAUTHORIZED && auth_fail[auth_fail_slot(A, 0)].fails == 1);

	/* a refusal that ran out does not reset the count */
	clear();
	for (i = 0; i < 5; i++)
		ask(A, WRONG);
	clock_s += 30;
	assert(ask(A, NULL) == HTTP_UNAUTHORIZED);
	assert(ask(A, WRONG) == HTTP_UNAUTHORIZED);
	assert(auth_wait_left(auth_fail_slot(A, 0), clock_s) == 60);
}

static void test_table_full(void)
{
	unsigned int ip;
	int i;

	clear();
	for (ip = 1; ip <= AUTH_FAIL_SLOTS; clock_s += ip++ == 1)	/* the first one is the oldest */
		for (i = 0; i < 5; i++)
			assert(ask(ip, WRONG) == HTTP_UNAUTHORIZED);
	/* all 32 refusals still running */
	for (ip = 1; ip <= AUTH_FAIL_SLOTS; ip++)
		assert(ask(ip, NULL) == HTTP_FORBIDDEN);

	/* an address not in the table: the thread is never stopped, the right password gets
	 * in, and no running refusal makes room for it */
	assert(ask(A + 100, WRONG) == HTTP_UNAUTHORIZED);
	assert(ask(A + 100, NULL) == HTTP_UNAUTHORIZED);
	assert(ask(A + 100, RIGHT) == 0 && delayed == 0);
	assert(auth_fail_slot(A + 100, 0) < 0);
	for (ip = 1; ip <= AUTH_FAIL_SLOTS; ip++)
		assert(auth_fail_slot(ip, 0) >= 0);

	/* two refusals run out: the oldest one is taken */
	clock_s = auth_fail[auth_fail_slot(2, 0)].last + 30;
	assert(ask(A + 100, WRONG) == HTTP_UNAUTHORIZED);
	assert(auth_fail_slot(A + 100, 0) >= 0 && auth_fail_slot(1, 0) < 0 && auth_fail_slot(2, 0) >= 0);
}

/* the mistakes of one address never reset the count of another */
static void test_two_addresses(void)
{
	unsigned int ip;
	int i;

	clear();
	for (i = 0; i < 4; i++)
		assert(ask(A, WRONG) == HTTP_UNAUTHORIZED);
	assert(ask(A + 1, WRONG) == HTTP_UNAUTHORIZED);
	assert(ask(A, WRONG) == HTTP_UNAUTHORIZED);
	assert(ask(A, NULL) == HTTP_FORBIDDEN && ask(A + 1, NULL) == HTTP_UNAUTHORIZED);
	for (i = 0; i < 4; i++)
		ask(A + 1, WRONG);
	assert(ask(A + 1, NULL) == HTTP_FORBIDDEN);

	/* a login frees its own slot only */
	clock_s += 30;
	assert(ask(A, RIGHT) == 0);
	assert(auth_fail_slot(A, 0) < 0 && auth_fail[auth_fail_slot(A + 1, 0)].fails == 5);

	/* full table without refusals but one: the oldest mistake goes, never the refused one */
	clear();
	for (i = 0; i < 5; i++)
		ask(A, WRONG);
	for (ip = 1; ip < AUTH_FAIL_SLOTS; ip++) {
		ask(ip, WRONG);
		if (ip % 8 == 0)
			clock_s++;
	}
	ask(1, WRONG);		/* 1 is now more recent than 2 */
	ask(100, WRONG);
	assert(auth_fail_slot(A, 0) >= 0 && auth_fail_slot(100, 0) >= 0);
	assert(auth_fail_slot(1, 0) >= 0 && auth_fail_slot(2, 0) < 0);
}

#define ADMIN	(A + 200)

static void test_global_limit(void)
{
	unsigned int ip;
	int i, n;

	clear();
	for (i = 0; i < 5; i++)
		ask(A, WRONG);
	for (ip = 1; ip <= AUTH_BURST; ip++)
		assert(ask(300 + ip, WRONG) == HTTP_UNAUTHORIZED);
	assert(auth_level == AUTH_BURST);

	/* an address blocked before: one check every AUTH_GATE seconds for all of them */
	checked = 0;
	clock_s++;
	assert(ask(A, WRONG) == HTTP_FORBIDDEN && checked == 1);
	for (i = 0; i < AUTH_GATE - 1; i++) {
		clock_s++;
		assert(ask(A, RIGHT) == HTTP_FORBIDDEN);
	}
	assert(checked == 1 && delayed == 0);

	/* who has not been blocked gets in at once, four mistakes included */
	assert(ask(ADMIN, RIGHT) == 0);
	for (i = 0; i < 4; i++)
		assert(ask(ADMIN, WRONG) == HTTP_UNAUTHORIZED);
	assert(ask(ADMIN, RIGHT) == 0);
	assert(auth_trusted == ADMIN && auth_seen[A % sizeof auth_seen] == 6);

	clock_s++;
	assert(ask(A, RIGHT) == 0);

	/* the limit runs out */
	clear();
	for (i = 0; i < 5; i++)
		ask(A, WRONG);
	for (ip = 1; ip <= AUTH_BURST; ip++)
		ask(300 + ip, WRONG);
	clock_s += AUTH_BURST * AUTH_LEAK;
	checked = 0;
	assert(ask(A, NULL) == HTTP_UNAUTHORIZED);
	assert(ask(A, WRONG) == HTTP_UNAUTHORIZED && ask(A + 1, WRONG) == HTTP_UNAUTHORIZED);
	assert(checked == 2 && auth_level == 2);

	/* a day of guessing from a whole subnet, four a second: the checks are bounded, and
	 * the administrator still gets in */
	clear();
	checked = 0;
	for (n = 0; n < 4 * 86400; n++) {
		ask(0x0a000100u + n % 254, WRONG);
		if (n % 4 == 3)
			clock_s++;
		if (n % 40000 == 39999) {
			i = checked;
			assert(ask(0x0a000100u + 254, RIGHT) == 0);
			checked = i;
		}
	}
	assert(checked > 17000 && checked <= 86400 / AUTH_GATE + 254 * 5 * 25 + AUTH_BURST);
	printf("guesses checked in a day from 254 addresses: %d\n", checked);
}

#define TWIN	(ADMIN + 1024)	/* same count in auth_seen */

static void saturate(void)
{
	unsigned int ip;

	for (ip = 1; ip <= AUTH_BURST; ip++)
		ask(300 + ip, WRONG);
}

/* the address of the last login is not held by the limit over all addresses */
static void test_trusted_address(void)
{
	unsigned int ip;
	int i, n, admin = 0;

	/* no address before the first login */
	clear();
	for (i = 0; i < 5; i++)
		ask(TWIN, WRONG);
	saturate();
	clock_s++;
	assert(ask(TWIN, WRONG) == HTTP_FORBIDDEN);
	assert(ask(ADMIN, RIGHT) == HTTP_FORBIDDEN && auth_trusted == 0);

	/* two hours of attack from 254 addresses and from the twin, four a second each,
	 * while the administrator works */
	clear();
	assert(ask(ADMIN, RIGHT) == 0);
	checked = 0;
	for (n = 0; n < 4 * 7000; n++) {
		ask(0x0a000100u + n % 254, WRONG);
		i = checked;
		ask(TWIN, WRONG);
		admin += checked - i;		/* checks of the twin */
		if (n % 4 == 3)
			clock_s++;
		if (n % 40 == 0) {
			i = checked;
			assert(ask(ADMIN, RIGHT) == 0 && ask(ADMIN, RIGHT) == 0);
			checked = i;
		}
	}
	assert(admin > 0 && admin <= 7200 / AUTH_GATE + 2 * AUTH_BURST);
	for (i = 0; i < 4; i++)
		assert(ask(ADMIN, WRONG) == HTTP_UNAUTHORIZED);
	assert(ask(ADMIN, RIGHT) == 0);

	/* mistakes from elsewhere, the twin included, do not move it */
	assert(auth_trusted == ADMIN);
	clear();
	assert(ask(ADMIN, RIGHT) == 0);
	for (i = 0; i < 5; i++) {
		ask(A, WRONG);
		ask(TWIN, WRONG);
	}
	saturate();
	clock_s++;
	assert(ask(A, WRONG) == HTTP_FORBIDDEN);
	/* a login does not give the twin its count back */
	assert(ask(ADMIN, RIGHT) == 0);
	assert(ask(TWIN, RIGHT) == HTTP_FORBIDDEN && auth_trusted == ADMIN);
	assert(ask(ADMIN, RIGHT) == 0);
	/* a new login moves it */
	clock_s += AUTH_GATE;
	assert(ask(A, RIGHT) == 0 && auth_trusted == A);

	/* a day of guessing from that address itself, four a second: no more than from any
	 * other, with the address in the table or with no room for it */
	for (n = 0; n < 2; n++) {
		clear();
		assert(ask(ADMIN, RIGHT) == 0);
		if (n)
			for (ip = 1; ip <= AUTH_FAIL_SLOTS; ip++)
				for (i = 0; i < 5; i++)
					ask(ip, WRONG);
		checked = 0;
		for (i = 0; i < 4 * 86400; i++) {
			ask(ADMIN, WRONG);
			if (i % 4 == 3)
				clock_s++;
			if (n && i % 40 == 39)		/* the other refusals never run out */
				for (ip = 0; ip < AUTH_FAIL_SLOTS; ip++)
					auth_fail[ip].last = clock_s;
		}
		assert((auth_fail_slot(ADMIN, 0) < 0) == n);
		assert(checked > 17000 && checked <= 86400 / AUTH_GATE + 5);
		printf("guesses checked in a day from the address of the last login: %d\n", checked);
		assert(n || delayed == 0);
		/* its owner is let in within AUTH_GATE seconds */
		clock_s += AUTH_GATE;
		assert(ask(ADMIN, RIGHT) == 0);
	}
}

/* the count of seconds starts over */
static void test_wrap(void)
{
	unsigned int ip;
	int i;

	clear();
	clock_s = 0xfffffff0u;
	for (i = 0; i < 5; i++)
		ask(A, WRONG);
	for (ip = 1; ip <= AUTH_BURST; ip++)
		ask(300 + ip, WRONG);
	clock_s += 20;
	assert(ask(A, NULL) == HTTP_FORBIDDEN);
	assert(auth_wait_left(auth_fail_slot(A, 0), auth_now()) == 10);
	clock_s += 10;
	assert(ask(A, NULL) == HTTP_UNAUTHORIZED);
	clock_s += AUTH_BURST * AUTH_LEAK;
	assert(ask(A, WRONG) == HTTP_UNAUTHORIZED && auth_level == 1);
	clock_s = 1000;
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

/* a header that does not decode leaves authinfo as the stack was: after a login that is the
 * user and the password, and "admin:" decoded over it gave them back to the check */
static void test_bad_header(void)
{
	static const char *const bad[] = { "YWRtaW46!", "YWRtaW46*", "", "!", "====", "YWRtaW46YQ" };
	unsigned int i;

	clear();
	strcpy(userinfo[0].passwd, "secret");
	/* the decoder fails and the buffer holds the right credentials: not looked at */
	left_over = RIGHT;
	assert(ask(A, "x") == HTTP_UNAUTHORIZED);
	left_over = NULL;
	/* the same with the firmware's decoder, on the real stack (this part needs a build
	 * without sanitizers to see the defect) */
	real_base64 = 1;
	for (i = 0; i < sizeof bad / sizeof *bad; i++) {
		assert(ask(A, "YWRtaW46c2VjcmV0") == 0);	/* admin:secret */
		assert(ask(A + 1, bad[i]) == HTTP_UNAUTHORIZED);
	}
	assert(ask(A, "YWRtaW46c2VjcmV0") == 0);
	real_base64 = 0;
}

static int bearer(unsigned int ip, int method, const char *file, const char *token)
{
	static char header[80], path[80];
	http_req req;
	int rc;

	memset(&req, 0, sizeof req);
	req.ip = ip;
	req.host = "192.168.1.250";
	req.method = method;
	snprintf(path, sizeof path, "%s", file);
	req.file = path;
	snprintf(header, sizeof header, "Bearer %s", token);
	req.authorization = header;
	rc = auth_check(&req);
	assert(!req.auth_username);
	return rc;
}

#define GET(token)	bearer(A, METHOD_GET, "clients.html", token)

static const char *apply(const char *action, const char *name)
{
	http_req req;

	memset(&req, 0, sizeof req);
	req.method = METHOD_POST;
	q_action = action;
	q_name = name;
	answer[0] = 0;
	CGI_token_apply(&req);
	return answer;
}

/* the token of the answer that created it */
static void create(const char *name, char out[33])
{
	const char *a = apply("generate", name);

	assert(!strncmp(a, "{\"ok\":true,\"token\":\"", 20) && strlen(a) == 20 + 32 + 2);
	memcpy(out, a + 20, 32);
	out[32] = 0;
	assert(strspn(out, "0123456789abcdef") == 32 && !strstr(stored, out));
}

static void test_token_apply(void)
{
	static const char *const bad_names[] = { "", " a", "a ", "a:b", "a;b", "a\"b", "a\\b", "a<b", "abcdefghij12345678901", "\xc3\xa8" };
	char t1[33], t2[33], t3[33], t4[33], before[CFG_STR_MAX_SZ];
	struct api_token t[API_TOKEN_MAX];
	unsigned int i;
	http_req req;

	clear();
	stored[0] = 0;
	strcpy(userinfo[0].passwd, "secret");
	assert(!strcmp(apply("status", NULL), "{\"max\":3,\"tokens\":[]}"));
	for (i = 0; i < sizeof bad_names / sizeof *bad_names; i++)
		assert(strstr(apply("generate", bad_names[i]), "the name must be 1-20"));
	assert(strstr(apply("generate", NULL), "the name must be"));
	assert(strstr(apply("delete", "a"), "ACTION must be"));
	assert(strstr(apply(NULL, "a"), "ACTION must be"));
	assert(!stored[0]);

	create("Home Assistant", t1);
	assert(strstr(apply("generate", "home assistant"), "already exists"));
	create("abcdefghij1234567890", t2);
	create("x-_.9", t3);
	assert(strcmp(t1, t2) && strcmp(t2, t3) && strlen(stored) <= 255);
	strcpy(before, stored);
	assert(strstr(apply("generate", "fourth"), "already 3 tokens") && !strcmp(before, stored));
	assert(!strcmp(apply("status", NULL), "{\"max\":3,\"tokens\":[\"Home Assistant\",\"abcdefghij1234567890\",\"x-_.9\"]}"));
	assert(GET(t1) == 0 && GET(t2) == 0 && GET(t3) == 0);

	/* one revoked, the others still valid */
	assert(!strcmp(apply("revoke", "ABCDEFGHIJ1234567890"), "{\"ok\":true}"));
	assert(GET(t2) == HTTP_UNAUTHORIZED && GET(t1) == 0 && GET(t3) == 0);
	assert(strstr(apply("revoke", "abcdefghij1234567890"), "no token with this name"));
	assert(strstr(apply("revoke", NULL), "no token with this name"));

	/* a failed save keeps the stored value; no random numbers, no token */
	strcpy(before, stored);
	save_fails = 1;
	assert(strstr(apply("generate", "new"), "saving to flash failed") && !strcmp(before, stored));
	assert(strstr(apply("revoke", "x-_.9"), "saving to flash failed") && !strcmp(before, stored));
	save_fails = 0;
	random_fails = 1;
	assert(strstr(apply("generate", "new"), "not ready") && !strcmp(before, stored));
	random_fails = 0;

	userinfo[0].passwd[0] = 0;
	assert(strstr(apply("generate", "new"), "set an admin password") && !strcmp(before, stored));
	strcpy(userinfo[0].passwd, "secret");
	create("new", t4);
	assert(GET(t4) == 0 && api_token_parse(stored, t) == 3);

	memset(&req, 0, sizeof req);
	req.method = METHOD_GET;
	q_action = "status";
	answer[0] = 0;
	CGI_token_apply(&req);
	assert(!strcmp(answer, "{\"error\":\"POST required\"}"));
}

static void test_bearer(void)
{
	static const char *const paths[] = { "index.html", "group_state.html", "token_apply.html", "config_backup.html", "",
		"clients.html?x=1", "clients.html/", "Clients.html", "./clients.html", "clients.htm", "clients.html ", "xclients.html" };
	static const char *const broken[] = { "%s;", ";%s", "%s;bad", "%s;a:123", "%s;t:00000000000000000000000000000000",
		"%s;a:00000000000000000000000000000000;b:00000000000000000000000000000000;c:00000000000000000000000000000000" };
	struct api_token t[API_TOKEN_MAX];
	char token[33], wrong[33], good[CFG_STR_MAX_SZ], hash[33];
	unsigned int i;
	int s;

	clear();
	stored[0] = 0;
	strcpy(userinfo[0].passwd, "secret");
	/* SHA-256("abc"), first 128 bits */
	api_token_hash("abc", hash);
	assert(!strcmp(hash, "ba7816bf8f01cfea414140de5dae2223"));
	/* no token stored */
	assert(GET("00000000000000000000000000000000") == HTTP_UNAUTHORIZED);
	assert(GET("") == HTTP_UNAUTHORIZED);
	create("t", token);
	strcpy(good, stored);
	strcpy(wrong, token);
	wrong[31] = wrong[31] == '0' ? '1' : '0';

	clear();
	assert(GET(token) == 0 && bearer(A, METHOD_GET, "group_clients.html", token) == 0);
	assert(GET(wrong) == HTTP_UNAUTHORIZED);
	assert(GET("abc") == HTTP_UNAUTHORIZED);
	assert(bearer(A, METHOD_POST, "clients.html", token) == HTTP_FORBIDDEN);
	for (i = 0; i < sizeof paths / sizeof *paths; i++)
		assert(bearer(A, METHOD_GET, paths[i], token) == HTTP_FORBIDDEN);
	s = auth_fail_slot(A, 0);
	assert(s >= 0 && auth_fail[s].fails == 2);	/* only the wrong ones count */

	/* the right token does not reset the count nor log the admin out or in */
	userinfo[0].admin_addr = A;
	userinfo[0].logout_time = 0;
	assert(GET(token) == 0 && GET(wrong) == HTTP_UNAUTHORIZED);
	assert(auth_fail[s].fails == 3 && userinfo[0].admin_addr == A && !userinfo[0].logout_time);
	userinfo[0].admin_addr = 0;
	assert(GET(wrong) == HTTP_UNAUTHORIZED && GET(wrong) == HTTP_UNAUTHORIZED && auth_fail[s].fails == 5);
	/* refused: the right token too, and nothing extends or resets the refusal */
	assert(GET(token) == HTTP_FORBIDDEN && GET(wrong) == HTTP_FORBIDDEN);
	assert(auth_fail[s].fails == 5 && auth_wait_left(s, clock_s) == 30);
	assert(ask(A, RIGHT) == 0);
	assert(GET(token) == 0);

	/* a malformed value is no token at all */
	for (i = 0; i < sizeof broken / sizeof *broken; i++) {
		clear();
		snprintf(stored, sizeof stored, broken[i], good);
		assert(api_token_parse(stored, t) == -1);
		assert(GET(token) == HTTP_UNAUTHORIZED);
		assert(GET("00000000000000000000000000000000") == HTTP_UNAUTHORIZED);
	}
	assert(!strcmp(apply("status", NULL), "{\"max\":3,\"tokens\":[]}"));
	strcpy(stored, good);

	/* full table of refusals: a token is checked as usual */
	clear();
	for (i = 1; i <= AUTH_FAIL_SLOTS; i++)
		for (s = 0; s < 5; s++)
			ask(300 + i, WRONG);
	delayed = 0;
	assert(GET(wrong) == HTTP_UNAUTHORIZED);
	assert(GET(token) == 0 && delayed == 0);

	/* no admin password: as without a token */
	clear();
	userinfo[0].passwd[0] = 0;
	assert(GET(wrong) == 0 && bearer(A, METHOD_POST, "index.html", wrong) == 0);
	strcpy(userinfo[0].passwd, "secret");
}

int main(void)
{
	test_refusal();
	test_table_full();
	test_two_addresses();
	test_global_limit();
	test_trusted_address();
	test_wrap();
	test_no_password();
	test_bad_header();
	test_token_apply();
	test_bearer();
	puts("PASS: HTTP login limiter (refusal and doubling, one check a second, full table, two addresses, limit over all addresses, address of the last login, clock wrap)");
	puts("PASS: read-only tokens (three with a name, create and revoke, two URLs with GET, malformed value)");
	return 0;
}
