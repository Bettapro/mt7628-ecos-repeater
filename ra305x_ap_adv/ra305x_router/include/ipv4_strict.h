#ifndef IPV4_STRICT_H
#define IPV4_STRICT_H
/*
 * Strict dotted-quad check, run before inet_aton: inet_aton reads a number with a leading zero as
 * octal, so "010.0.0.1" would become 8.0.0.1 without any error (and "09.1.1.1" is refused only by
 * luck). A settings field that takes an IPv4 address must be written a.b.c.d, four decimal numbers
 * 0-255 with no leading zero. Header only (pure logic): tools/ipv4_strict_test.c builds it on the
 * host.
 */
#include <stddef.h>

/* 1 if s[0..len) is exactly a.b.c.d: four decimal numbers of 1 to 3 digits, each 0-255, none with
 * a leading zero (a lone "0" is fine), separated by single dots, nothing else */
static inline int ipv4_quad_ok(const char *s, size_t len)
{
	size_t i = 0;
	int part;

	for (part = 0; part < 4; part++) {
		unsigned int v = 0;
		size_t start = i;

		while (i < len && s[i] >= '0' && s[i] <= '9') {
			v = v * 10 + (unsigned int)(s[i] - '0');
			if (++i - start > 3)
				return 0;
		}
		if (i == start || v > 255 || (i - start > 1 && s[start] == '0'))
			return 0;
		if (part < 3) {
			if (i >= len || s[i] != '.')
				return 0;
			i++;
		}
	}
	return i == len;
}

/* strict version of inet_aton for a NUL-terminated string (needs <string.h> and <arpa/inet.h>) */
#define ipv4_aton_strict(s, addr)	(ipv4_quad_ok((s), strlen(s)) && inet_aton((s), (addr)))

#endif
