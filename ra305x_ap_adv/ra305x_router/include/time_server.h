#ifndef TIME_SERVER_H
#define TIME_SERVER_H
/*
 * The time server of the settings (SYS_NTPSRV), asked before the built-in ones: a host name or
 * an IPv4 address; empty = only the built-in ones. Header only (pure logic):
 * tools/time_server_test.c builds it on the host. Needs <string.h>.
 */
#include <ipv4_strict.h>

#define TIME_SERVER_MAX 63

static inline int time_server_ok(const char *s)
{
	size_t i, len = strlen(s), label = 0;
	int name = 0;

	if (!len)
		return 1;
	if (len > TIME_SERVER_MAX)
		return 0;
	for (i = 0; i < len; i++) {
		char c = s[i];
		if (c == '.') {
			if (!label || s[i - 1] == '-')
				return 0;
			label = 0;
			continue;
		}
		if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c == '-' && label))
			name = 1;
		else if (c < '0' || c > '9')
			return 0;
		label++;
	}
	if (!label || s[len - 1] == '-')
		return 0;
	/* digits and dots only: an address, which must be a full one */
	return name || ipv4_quad_ok(s, len);
}

#endif
