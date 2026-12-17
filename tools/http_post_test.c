/* Host test for the request handling of 3.6.11:
 * - http_post_unlocked (httpd/src/httpd.c): only the Wi-Fi scan and a system_apply.html with a
 *   single ACTION=diag or ACTION=trace run without the settings lock; any other POST, or one
 *   that adds a second ACTION, keeps it;
 * - process_multipart (init/httpd_config.c): a body that ends right after a boundary, or one or
 *   two bytes after it, is never read past its end.
 * The functions are cut from the sources by tools/test_wifi_ui.py and pasted at IMPLEMENTATION;
 * built with AddressSanitizer, so every body sits in a heap buffer of its exact size. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define diag_printf printf

typedef struct http_upload_content_t {
	int len;
	char *buf;
} http_upload_content;

typedef struct http_req_t {
	char *file;
	char *query;
	int query_len;
	char *content_type;
	http_upload_content *content;
} http_req;

static int fields;

static void query_set(http_req *req, char *name, char *value)
{
	(void)req;
	(void)value;
	assert(name);
	fields++;
}

/* IMPLEMENTATION */

static int unlocked(const char *file, const char *body)
{
	http_req r;
	char *q = NULL;
	int n = body ? (int)strlen(body) : 0, rc;

	memset(&r, 0, sizeof r);
	r.file = (char *)file;
	if (body) {
		q = malloc(n ? n : 1);
		memcpy(q, body, n);	/* not NUL-terminated: the length is the limit */
	}
	r.query = q;
	r.query_len = n;
	rc = http_post_unlocked(&r);
	free(q);
	return rc;
}

/* body of exactly len bytes plus the NUL the web server adds */
static int multipart(const char *body, int len)
{
	http_req r;
	http_upload_content c;

	memset(&r, 0, sizeof r);
	c.buf = malloc(len + 1);
	memcpy(c.buf, body, len);
	c.buf[len] = 0;
	c.len = len;
	r.content = &c;
	r.content_type = "multipart/form-data; boundary=XyZ";
	fields = 0;
	process_multipart(&r);
	free(c.buf);
	return fields;
}

int main(void)
{
	const char *one = "--XyZ\r\nContent-Disposition: form-data; name=\"firmware\"\r\n\r\nDATA\r\n--XyZ--\r\n";

	/* slow pages that change nothing */
	assert(unlocked("wifi_scan.html", ""));
	assert(unlocked("system_apply.html", "ACTION=diag&HOST=example.org"));
	assert(unlocked("system_apply.html", "ACTION=trace&HOST=example.org&TTL=3"));
	assert(unlocked("system_apply.html", "HOST=&ACTION=diag"));
	/* everything else keeps the lock */
	assert(!unlocked("system_apply.html", "ACTION=netoff&OFF=1"));
	assert(!unlocked("system_apply.html", "ACTION=diag&ACTION=netoff"));
	assert(!unlocked("system_apply.html", "ACTION=netoff&ACTION=diag"));
	assert(!unlocked("system_apply.html", "ACTION=diagx"));
	assert(!unlocked("system_apply.html", "XACTION=diag"));
	assert(!unlocked("system_apply.html", "HOST=ACTION=diag"));
	/* escaped field names are decoded later by query_init: they keep the lock */
	assert(!unlocked("system_apply.html", "%41CTION=telnet&ACTION=diag"));
	assert(!unlocked("system_apply.html", "ACTION=diag&%41CTION=netoff"));
	assert(!unlocked("system_apply.html", "A+CTION=diag"));
	assert(unlocked("system_apply.html", "ACTION=diag&HOST=a%2eb+c"));
	assert(!unlocked("system_apply.html", ""));
	assert(!unlocked("system_apply.html", NULL));
	assert(!unlocked("setup_apply.html", "ACTION=diag"));
	assert(!unlocked("group_apply.html", "ACTION=trace"));

	/* multipart: one field; bodies cut right after a boundary are left alone */
	assert(multipart(one, strlen(one)) == 1);
	assert(multipart("--XyZ", 5) == 0);
	assert(multipart("--XyZ\r", 6) == 0);
	assert(multipart("x\r\n--XyZ", 8) == 0);
	assert(multipart("--XyZ\r\nC", 8) == 0);
	puts("http_post_unlocked and process_multipart: ok");
	return 0;
}
