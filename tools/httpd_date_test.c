/* Host test of the HTTP Date format (httpd/include/http_date.h):
 * gcc -std=gnu99 -Wall -DHTTPD_DATE_HOST_TEST -I<router>/httpd/include httpd_date_test.c
 * Expected strings computed with Python (datetime, UTC). */
#include <stdio.h>
#include <string.h>
#include "http_date.h"

static const struct { unsigned long t; const char *s; } cases[] = {
	{0UL, "Thu, 01 Jan 1970 00:00:00 GMT"},
	{951868799UL, "Tue, 29 Feb 2000 23:59:59 GMT"},
	{1796735109UL, "Tue, 08 Dec 2026 13:05:09 GMT"},
	{2085955200UL, "Thu, 07 Feb 2036 00:00:00 GMT"},
	{2147483648UL, "Tue, 19 Jan 2038 03:14:08 GMT"},
	{4107542400UL, "Mon, 01 Mar 2100 00:00:00 GMT"},
	{4294967295UL, "Sun, 07 Feb 2106 06:28:15 GMT"},
};

int main(void)
{
	char buf[64];
	unsigned i;
	int bad = 0;

	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		int n = http_date_format(buf, sizeof(buf), cases[i].t);
		if (n != 29 || strcmp(buf, cases[i].s)) {
			printf("FAIL %lu: got \"%s\", want \"%s\"\n", cases[i].t, buf, cases[i].s);
			bad++;
		}
	}
	if (http_date_format(buf, 29, 0) != 0) { printf("FAIL: short buffer accepted\n"); bad++; }
	if (bad) return 1;
	printf("PASS: http_date_format\n");
	return 0;
}
