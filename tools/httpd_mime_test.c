/* Host test of the Content-Type code of the web server (httpd/include/http_mime.h):
 * gcc -std=gnu99 -Wall -I<router>/httpd/include httpd_mime_test.c */
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include "http_mime.h"

static int bad;
#define CHECK(cond, msg) do { if (!(cond)) { printf("FAIL: %s\n", msg); bad++; } } while (0)

/* Content-Type as httpd.c builds it for a file name and a charset */
static const char *ct(char *out, int n, const char *file, const char *charset)
{
	char name[64];

	strcpy(name, file);
	mime_fix(out, n, get_mime_type(name), charset, file);
	return out;
}

int main(void)
{
	static const char *const json[] = {
		"device_state.html", "wifi_state.html", "group_state.html", "clients.html",
		"fw_rules.html", "port_fwd.html", "routes.html", "wifi_scan.html", "wifi_key.html",
	};
	char out[64], small[16], name[8];
	unsigned i;

	/* the table, by extension; a name shorter than the extension must not read before it */
	CHECK(!strcmp(get_mime_type(strcpy(name, "a.js")), "text/javascript"), ".js");
	CHECK(!strcmp(get_mime_type(strcpy(name, "A.CSS")), "text/css"), ".css, upper case");
	CHECK(!strcmp(get_mime_type(strcpy(name, "a.png")), "image/png"), ".png");
	CHECK(!strcmp(get_mime_type(strcpy(name, "a.ico")), "image/x-icon"), ".ico");
	CHECK(!strcmp(get_mime_type(strcpy(name, "a.svg")), "image/svg+xml"), ".svg");
	CHECK(!strcmp(get_mime_type(strcpy(name, "a.json")), "application/json"), ".json");
	CHECK(!strcmp(get_mime_type(strcpy(name, "a.txt")), "text/plain; charset=%s"), ".txt");
	CHECK(!strcmp(get_mime_type(strcpy(name, "a.html")), "text/html; charset=%s"), ".html");
	CHECK(!strcmp(get_mime_type(strcpy(name, "a.xyz")), "text/plain; charset=%s"), "unknown extension");
	CHECK(!strcmp(get_mime_type(strcpy(name, "")), "text/plain; charset=%s"), "empty name");
	CHECK(!strcmp(get_mime_type(strcpy(name, "js")), "text/plain; charset=%s"), "name shorter than \".js\" (no extension)");
	CHECK(!strcmp(get_mime_type(strcpy(name, "x")), "text/plain; charset=%s"), "one character name, shorter than every extension");
	CHECK(!strcmp(get_mime_type(strcpy(name, ".js")), "text/javascript"), "name equal to the extension");
	CHECK(!strcmp(get_mime_type(strcpy(name, "htm")), "text/plain; charset=%s"), "\"htm\" is shorter than \".htm\"");

	/* charset: non-empty is inserted, empty drops the whole "; charset=" part */
	CHECK(!strcmp(ct(out, sizeof out, "index.html", "utf-8"), "text/html; charset=utf-8"), "html with a charset");
	CHECK(!strcmp(ct(out, sizeof out, "index.html", ""), "text/html"), "html with an empty charset");
	CHECK(!strcmp(ct(out, sizeof out, "a.txt", "utf-8"), "text/plain; charset=utf-8"), "txt with a charset");
	CHECK(!strcmp(ct(out, sizeof out, "a.txt", ""), "text/plain"), "txt with an empty charset");
	CHECK(!strcmp(ct(out, sizeof out, "a.xyz", ""), "text/plain"), "unknown extension, empty charset");
	CHECK(!strcmp(ct(out, sizeof out, "a.js", ""), "text/javascript"), ".js has no charset to drop");
	CHECK(!strcmp(ct(out, sizeof out, "a.js", "utf-8"), "text/javascript"), ".js ignores the charset");
	CHECK(!strcmp(ct(out, sizeof out, "a.css", "utf-8"), "text/css"), ".css");
	CHECK(!strcmp(ct(out, sizeof out, "a.png", ""), "image/png"), ".png");
	CHECK(!strcmp(ct(out, sizeof out, "a.ico", ""), "image/x-icon"), ".ico");
	CHECK(!strcmp(ct(out, sizeof out, "a.svg", ""), "image/svg+xml"), ".svg");
	CHECK(!strcmp(ct(out, sizeof out, "a.json", "utf-8"), "application/json"), ".json");

	/* a short output buffer is cut and terminated, never overrun */
	memset(small, 'Z', sizeof small);
	ct(small, 8, "index.html", "");
	CHECK(!strcmp(small, "text/ht") && small[8] == 'Z', "empty charset in a short buffer is cut at n-1");
	memset(small, 'Z', sizeof small);
	ct(small, 8, "a.txt", "utf-8");
	CHECK(small[7] == '\0' && small[8] == 'Z', "charset in a short buffer is terminated");

	/* JSON pages: all the CGIs are ".html" but answer application/json, whatever the charset */
	for (i = 0; i < sizeof(json) / sizeof(*json); i++) {
		CHECK(is_json_page(json[i]), json[i]);
		CHECK(!strcmp(ct(out, sizeof out, json[i], "utf-8"), "application/json"), json[i]);
		CHECK(!strcmp(ct(out, sizeof out, json[i], ""), "application/json"), json[i]);
	}
	CHECK(!is_json_page("index.html") && !is_json_page("log.html") && !is_json_page("device_state") && !is_json_page("xdevice_state.html") && !is_json_page(""), "pages that are not JSON");
	CHECK(!strcmp(ct(out, sizeof out, "index.html", "utf-8"), "text/html; charset=utf-8"), "a page that is not JSON keeps its table type");

	if (bad) { printf("%d httpd mime checks FAILED\n", bad); return 1; }
	printf("PASS: httpd mime\n");
	return 0;
}
