/* Host test of the pages stored only as gzip (GZIP list in webpages/web.cfg): the table and the
 * data come from the real page compiler (webcomp_sin.c), do_file and its helpers are cut from
 * httpd/src/httpd.c by tools/test_wifi_ui.py, which also decompresses what is written here.
 * Arguments: the data file, the output folder, the pages. */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include "http_mime.h"
/* TYPES */

#define LEA_DBG(...)	do { } while (0)
#define CHARSET		"utf-8"
#define diag_printf	printf
static time_t time_pages_created = 1000000;
static char *zweb_location;
int zweb_page_size_max = 196608;
static int auth_code, sent_code, unpacked, served;
static char sent_extra[300], sent_type[300], *body;
static int sent_len, sent_nocache, body_len;

static int httpd_auth(http_req *req) { (void)req; return auth_code; }
static char *WEB_query(http_req *req, char *k) { (void)req; (void)k; return NULL; }
static char *cgiFunc(webpage_entry *e, http_req *req) { (void)e; (void)req; return NULL; }
static int cgiFileMiss(http_req *req) { (void)req; return -1; }
static void send_err_code(http_req *req, int code) { (void)req; if (code != HTTP_REQUEST_OK) sent_code = code; }
static void send_response(http_req *req) { (void)req; }
static char *config_default_page(void) { return "index.html"; }
static void add_headers(http_req *req, int status, char *title, char *extra, char *type, long len, time_t mod, int nocache)
{
	(void)req; (void)title; (void)mod;
	sent_code = status; sent_len = len; sent_nocache = nocache;
	strcpy(sent_extra, extra ? extra : ""); strcpy(sent_type, type);
}
static int httpd_write(http_req *req, char *buf, int len) { (void)req; body = buf; body_len = len; return len; }
/* the only LZMA pages of this table are the first and the last one, 7 bytes each */
static int lzma_org_len(char *p) { assert(!memcmp(p, "LZMA-", 5)); return 7; }
static int uncompress(void *dst, unsigned int *n, char *src, unsigned long size) { assert(size == 7 && *n == 7); memcpy(dst, src, 7); unpacked++; return 0; }
static void page(http_req *req, void *data) { (void)req; served = ((char *)data)[5]; }

/* TABLE */
/* IMPLEMENTATION */

static http_req req;
static void get(const char *file, int method, time_t since)
{
	static char name[64];
	strcpy(name, file);
	memset(&req, 0, sizeof req);
	req.file = name; req.method = method; req.if_modified_since = since;
	sent_code = sent_len = body_len = unpacked = served = 0; body = NULL; sent_extra[0] = 0;
	do_file(&req);
	assert(req.file == name);
}

int main(int argc, char **argv)
{
	char path[600];
	FILE *f = fopen(argv[1], "rb");
	long n;
	int i;

	assert(f && !fseek(f, 0, SEEK_END)); n = ftell(f); rewind(f);
	zweb_location = malloc(n);
	assert(fread(zweb_location, 1, n, f) == (size_t)n); fclose(f);

	for (i = 3; i < argc; i++) {
		get(argv[i], METHOD_GET, -1);
		assert(sent_code == 200 && sent_len == body_len && body_len > 100 && !unpacked && !served);
		/* the browser keeps it but asks every time; decompressed by who receives it */
		assert(!strcmp(sent_extra, "Cache-Control: no-cache\r\nContent-Encoding: gzip") && !sent_nocache);
		assert(!strncmp(sent_type, strstr(argv[i], ".js") ? "text/javascript" : strstr(argv[i], ".css") ? "text/css" : "text/html", strstr(argv[i], ".css") ? 8 : 9));
		snprintf(path, sizeof path, "%s/%s", argv[2], argv[i]);
		f = fopen(path, "wb"); assert(f && fwrite(body, 1, body_len, f) == (size_t)body_len); fclose(f);
		/* unchanged since the last visit: no body */
		get(argv[i], METHOD_GET, time_pages_created);
		assert(sent_code == 304 && !body);
		get(argv[i], METHOD_HEAD, -1);
		assert(sent_code == HTTP_METHOD_NA && !body);
	}
	/* the default page is the gzip index.html */
	get("", METHOD_GET, -1); assert(sent_code == 200 && strstr(sent_extra, "gzip") && body_len > 100);
	/* a page that needs the password gives nothing without it; code and style have no settings in them */
	auth_code = HTTP_UNAUTHORIZED;
	get("index.html", METHOD_GET, -1); assert(sent_code == HTTP_UNAUTHORIZED && !body);
	get("index.js", METHOD_GET, -1); assert(sent_code == 200 && body);
	auth_code = 0;
	/* the other pages, before and after the gzip ones, are found at the right place and decompressed as before */
	get("first.html", METHOD_GET, -1); assert(sent_code == 200 && unpacked == 1 && served == '1' && !sent_extra[0] && sent_nocache);
	get("last.txt", METHOD_GET, -1); assert(sent_code == 200 && unpacked == 1 && served == '2');
	get("none.html", METHOD_GET, -1); assert(sent_code == HTTP_NOT_FOUND && !body);
	free(zweb_location);
	puts("PASS: pages stored only as gzip (headers, 304, password, place in the data of the other pages)");
	return 0;
}
