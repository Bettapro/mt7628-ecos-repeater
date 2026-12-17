/* Host test for the URL decoding and the boundary search of httpd/src/http_api.c: unescape
 * never reads or writes past the terminating NUL (a '%' at the end of a POST body), a '%' not
 * followed by two hex digits stays as it is, and check_pattern finds a match only when it ends
 * inside the buffer. The functions are cut from the source by tools/test_wifi_ui.py and pasted
 * at IMPLEMENTATION; built with AddressSanitizer, so each input sits in a buffer of its exact
 * size. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define diag_printf printf

/* IMPLEMENTATION */

/* decoded copy of s, from a heap buffer of exactly strlen(s) + 1 bytes */
static char *decoded(const char *s)
{
	size_t n = strlen(s) + 1;
	char *b = malloc(n);
	assert(b);
	memcpy(b, s, n);
	unescape(b);
	return b;
}

static void expect(const char *in, const char *out)
{
	char *d = decoded(in);
	if (strcmp(d, out)) {
		printf("unescape(\"%s\") = \"%s\", expected \"%s\"\n", in, d, out);
		assert(0);
	}
	free(d);
}

/* the buffer of check_pattern on the heap with exactly len bytes, no NUL after it */
static long find(const char *data, int len, const char *pattern)
{
	char *b = malloc(len ? len : 1), *p;
	long at;
	assert(b);
	memcpy(b, data, len);
	/* check_pattern refuses addresses below 0x80000000 (the device's RAM): the host heap
	 * may be anywhere, so the test calls it only when the address passes */
	if ((unsigned long)b < 0x80000000UL && (unsigned long)pattern < 0x80000000UL) {
		free(b);
		return -2;
	}
	p = check_pattern(b, len, (char *)pattern);
	at = p ? (long)(p - b) : -1;
	free(b);
	return at;
}

int main(void)
{
	expect("", "");
	expect("abc", "abc");
	expect("a+b", "a b");
	expect("%41%42c", "ABc");
	expect("%2b%2B", "++");
	expect("%7e%7E", "~~");
	expect("50%", "50%");		/* '%' at the end: was a read past the NUL */
	expect("%", "%");
	expect("%4", "%4");		/* one digit only */
	expect("%zz", "%zz");		/* not hex: kept */
	expect("%%41", "%A");
	expect("a%20b+c%2", "a b c%2");
	expect("%00x", "");		/* a NUL byte ends the value, as before */

	/* check_pattern, when the heap is where the device's check accepts it */
	{
		long r = find("--xyz\r\n--BOUND", 15, "BOUND");
		if (r == -2) {
			puts("SKIP: check_pattern (host heap below 0x80000000)");
		} else {
			assert(r == 9);
			assert(find("--BOUN", 6, "BOUND") == -1);	/* match cut by the end: not found */
			assert(find("BOUNDBOUND", 10, "BOUND") == 0);
			assert(find("xBxBOxBOUND", 11, "BOUND") == 6);
			assert(find("", 0, "B") == -1);
			assert(find("abc", 3, "") == -1);
		}
	}
	printf("PASS: URL decoding and boundary search\n");
	return 0;
}
