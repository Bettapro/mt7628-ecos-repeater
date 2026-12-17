/* Host test for the request query table (httpd/src/http_api.c): query_init and query_set
 * never write past NUM_QUERYVAR entries, however many '&' a request has. The functions are
 * cut from the source by tools/test_wifi_ui.py and pasted at IMPLEMENTATION. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NUM_QUERYVAR 255
#define GUARD_BYTES (64 * 1024)	/* a request can carry about 10000 '&': 80 KB of table writes */

typedef struct query_var_t { char *name; char *value; } query_var;
typedef struct { char *query; int query_len; int queryinit; query_var *query_tbl; } http_req;

static char err_string[] = "";
static unsigned char *guard;
static void *test_malloc(size_t n)
{
	unsigned char *p = malloc(n + GUARD_BYTES);
	assert(p);
	guard = p + n;
	memset(guard, 0xA5, GUARD_BYTES);
	return p;
}
#define malloc test_malloc
#define diag_printf printf
static void unescape(char *s) { (void)s; }

/* IMPLEMENTATION */

static int guard_intact(void)
{
	size_t i;
	for (i = 0; i < GUARD_BYTES; i++)
		if (guard[i] != 0xA5)
			return 0;
	return 1;
}

static int count_entries(http_req *req)
{
	int n = 0;
	while (n < NUM_QUERYVAR && req->query_tbl[n].name)
		n++;
	return n;
}

static void flood(int amps)
{
	http_req req;
	char *q = (char *)calloc(1, amps + 8);
	int i;

	assert(q);
	memset(&req, 0, sizeof req);
	for (i = 0; i < amps; i++)
		q[i] = '&';
	req.query = q;
	req.query_len = amps;
	query_init(&req);	/* the table is the last test_malloc: its guard is the one checked */
	assert(guard_intact());
	assert(count_entries(&req) == NUM_QUERYVAR - 1);	/* the last slot stays empty */
	assert(req.query_tbl[NUM_QUERYVAR - 1].name == NULL);
	/* the '&' beyond the table stayed in the last entry */
	assert(strchr(req.query_tbl[NUM_QUERYVAR - 2].name, '&'));
	free(q);
}

int main(void)
{
	http_req req;
	char a[] = "A=1&B=2&C", *v;
	char empty[] = "";
	int i;

	/* an ordinary query */
	memset(&req, 0, sizeof req);
	req.query = a;
	req.query_len = (int)strlen(a);
	query_init(&req);
	assert(count_entries(&req) == 3);
	assert((v = query_getvar(&req, "B")) && !strcmp(v, "2"));
	assert((v = query_getvar(&req, "C")) && v == err_string);
	assert(guard_intact());

	/* empty query */
	memset(&req, 0, sizeof req);
	req.query = empty;
	query_init(&req);
	assert(count_entries(&req) == 0 && guard_intact());

	/* more '&' than the table holds */
	flood(300);
	flood(10000);

	/* query_set on a full table does nothing, and does not write beyond it */
	memset(&req, 0, sizeof req);
	req.query = a;
	req.query_len = (int)strlen(a);
	query_init(&req);
	for (i = 0; i < 300; i++)
		query_set(&req, "N", "V");
	assert(count_entries(&req) == NUM_QUERYVAR);
	assert(guard_intact());

	printf("PASS: query table limits\n");
	return 0;
}
