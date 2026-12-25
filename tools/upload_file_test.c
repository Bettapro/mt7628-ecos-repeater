/* Host test of WEB_upload_file (init/httpd_config.c): the data it returns lies inside the body
 * of the request. It and check_pattern are cut from the sources by tools/test_wifi_ui.py and
 * pasted at IMPLEMENTATION. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { char *buf; int len; } http_upload_content;
typedef struct { char *content_type; http_upload_content *content; char *value; } http_req;
#define diag_printf(...) ((void)0)
static char *query_getvar(http_req *req, char *name) { return req->value; }

/* IMPLEMENTATION */

int main(void)
{
	static const char body[] = "head\r\n\r\ndata\r\n--XYZ--\r\n";
	http_upload_content c;
	http_req req = { "multipart/form-data; boundary=XYZ", &c, 0 };
	char *block = malloc(2 * sizeof body), *file;
	int len = -1;

	/* the body in the middle of a block: what is around it stands for other requests' data */
	c.buf = block + sizeof body / 2;
	c.len = sizeof body - 1;
	memcpy(c.buf, body, sizeof body);
	req.value = c.buf + 8;
	file = WEB_upload_file(&req, "config", &len);
	assert(file == c.buf + 8 && len == 4);
	/* a value from the address of the request: before or after the body */
	memcpy(block, "?x", 3);
	req.value = block;
	assert(!WEB_upload_file(&req, "config", &len));
	req.value = c.buf + c.len + 1;
	assert(!WEB_upload_file(&req, "config", &len));
	/* the boundary right where the data starts: no negative length */
	req.value = c.buf + 14;
	assert(!WEB_upload_file(&req, "config", &len));
	/* no closing boundary */
	c.len = 12;
	req.value = c.buf + 8;
	assert(!WEB_upload_file(&req, "config", &len));
	free(block);
	puts("PASS: upload: the file data lies inside the request body");
	return 0;
}
